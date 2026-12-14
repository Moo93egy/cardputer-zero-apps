// SPDX-License-Identifier: MIT
// KDBX 3.1 / 4.x reader and writer. Format reference: KeePass 2 source (KdbxFile*.cs) and
// KeePassXC (Kdbx3Reader/Writer, Kdbx4Reader/Writer, KeePass2.h).
#include "kdbx.h"

#include "crypto.h"
#include "state.h"

#include <pugixml.hpp>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

#if defined(__GLIBC__)
#include <malloc.h>
#elif defined(__APPLE__)
#include <malloc/malloc.h>
#endif

namespace kdbx {

namespace {
void* pugi_alloc(std::size_t size) { return std::malloc(size); }
void pugi_free(void* p) {
    if (!p) return;
#if defined(__GLIBC__)
    secure_wipe(p, malloc_usable_size(p));
#elif defined(__APPLE__)
    secure_wipe(p, malloc_size(p));
#endif
    std::free(p);
}
}  // namespace

void install_wiping_xml_allocator() {
    static std::once_flag once;
    std::call_once(once, [] { pugi::set_memory_management_functions(pugi_alloc, pugi_free); });
}

SaveState::~SaveState() {
    wipe_vector(transformed_key);
    for (auto& b : binaries) wipe_vector(b.data);
}

namespace {

using crypto::Hash256;

constexpr uint32_t kSig1 = 0x9AA2D903;
constexpr uint32_t kSig2Kdbx = 0xB54BFB67;
constexpr uint32_t kSig2Kdbx2Beta = 0xB54BFB66;
constexpr uint32_t kSig2Kdb1 = 0xB54BFB65;

// Largest file and decompressed XML we accept, to avoid running a small device out of memory.
constexpr std::size_t kMaxFile = 128u << 20;
constexpr std::size_t kMaxXml = 256u << 20;

const uint8_t kCipherAes256[16] = {0x31, 0xc1, 0xf2, 0xe6, 0xbf, 0x71, 0x43, 0x50,
                                   0xbe, 0x58, 0x05, 0x21, 0x6a, 0xfc, 0x5a, 0xff};
const uint8_t kCipherChaCha20[16] = {0xd6, 0x03, 0x8a, 0x2b, 0x8b, 0x6f, 0x4c, 0xb5,
                                     0xa5, 0x24, 0x33, 0x9a, 0x31, 0xdb, 0xb5, 0x9a};
const uint8_t kCipherTwofish[16] = {0xad, 0x68, 0xf2, 0x9f, 0x57, 0x6f, 0x4b, 0xb9,
                                    0xa3, 0x6a, 0xd4, 0x7a, 0xf9, 0x65, 0x34, 0x6c};
const uint8_t kKdfAes[16] = {0xc9, 0xd9, 0xf3, 0x9a, 0x62, 0x8a, 0x44, 0x60,
                             0xbf, 0x74, 0x0d, 0x08, 0xc1, 0x8a, 0x4f, 0xea};
const uint8_t kKdfAesKdbx4[16] = {0x7c, 0x02, 0xbb, 0x82, 0x79, 0xa7, 0x4a, 0xc0,
                                  0x92, 0x7d, 0x11, 0x4a, 0x00, 0x64, 0x82, 0x38};
const uint8_t kKdfArgon2d[16] = {0xef, 0x63, 0x6d, 0xdf, 0x8c, 0x29, 0x44, 0x4b,
                                 0x91, 0xf7, 0xa9, 0xa4, 0x03, 0xe3, 0x0a, 0x0c};
const uint8_t kKdfArgon2id[16] = {0x9e, 0x29, 0x8b, 0x19, 0x56, 0xdb, 0x47, 0x73,
                                  0xb2, 0x3d, 0xfc, 0x3e, 0xc6, 0xf0, 0xa1, 0xe6};
const uint8_t kSalsaNonce[8] = {0xE8, 0x30, 0x09, 0x4B, 0x97, 0x20, 0x5D, 0x2A};

enum class Cipher { Unknown, Aes256, ChaCha20, Twofish };
enum class Kdf { Unknown, Aes, Argon2d, Argon2id };

struct Variant {
    uint8_t type = 0;
    Bytes data;
};

struct Header {
    uint32_t major = 0, minor = 0;
    Cipher cipher = Cipher::Unknown;
    uint32_t compression = 0;
    Bytes master_seed;
    Bytes iv;
    // KDBX 3
    Bytes transform_seed;
    uint64_t transform_rounds = 0;
    SecureBytes protected_stream_key;
    Bytes stream_start_bytes;
    uint32_t inner_stream_id = 0;
    // KDBX 4
    std::map<std::string, Variant> kdf_params;
    Bytes kdf_raw;     // field 11 as stored
    Bytes custom_raw;  // field 12 (public custom data)
    Bytes cipher_uuid;
    std::size_t end = 0;  // offset of the first byte after the header
    ~Header() { wipe_vector(protected_stream_key); }
};

Result fail(Status s, std::string msg = {}) {
    if (msg.empty()) msg = describe(s);
    return Result{s, std::move(msg)};
}

class Reader {
public:
    Reader(const uint8_t* data, std::size_t size, std::size_t pos = 0) : d_(data), n_(size), pos_(pos) {}
    bool has(std::size_t k) const { return pos_ <= n_ && n_ - pos_ >= k; }
    bool bytes(std::size_t k, const uint8_t*& out) {
        if (!has(k)) return false;
        out = d_ + pos_;
        pos_ += k;
        return true;
    }
    template <typename T>
    bool le(T& out) {
        const uint8_t* p;
        if (!bytes(sizeof(T), p)) return false;
        uint64_t v = 0;
        for (std::size_t i = 0; i < sizeof(T); ++i) v |= uint64_t(p[i]) << (8 * i);
        out = static_cast<T>(v);
        return true;
    }
    std::size_t pos() const { return pos_; }
    std::size_t remaining() const { return pos_ <= n_ ? n_ - pos_ : 0; }

private:
    const uint8_t* d_;
    std::size_t n_;
    std::size_t pos_;
};

void put_u64(uint8_t out[8], uint64_t v) {
    for (int i = 0; i < 8; ++i) out[i] = uint8_t(v >> (8 * i));
}
void put_u32(uint8_t out[4], uint32_t v) {
    for (int i = 0; i < 4; ++i) out[i] = uint8_t(v >> (8 * i));
}

uint64_t variant_u64(const Variant& v) {
    uint64_t r = 0;
    for (std::size_t i = 0; i < v.data.size() && i < 8; ++i) r |= uint64_t(v.data[i]) << (8 * i);
    return r;
}

bool parse_variant_dictionary(const uint8_t* data, std::size_t size, std::map<std::string, Variant>& out) {
    Reader r(data, size);
    uint16_t version = 0;
    if (!r.le(version) || (version & 0xFF00) != 0x0100) return false;
    while (true) {
        uint8_t type = 0;
        if (!r.le(type)) return false;
        if (type == 0) return true;
        int32_t klen = 0, vlen = 0;
        const uint8_t *k, *v;
        if (!r.le(klen) || klen < 0 || !r.bytes(static_cast<std::size_t>(klen), k)) return false;
        if (!r.le(vlen) || vlen < 0 || !r.bytes(static_cast<std::size_t>(vlen), v)) return false;
        Variant var;
        var.type = type;
        var.data.assign(v, v + vlen);
        out[std::string(reinterpret_cast<const char*>(k), static_cast<std::size_t>(klen))] = std::move(var);
    }
}

Cipher cipher_of(const uint8_t* uuid) {
    if (!std::memcmp(uuid, kCipherAes256, 16)) return Cipher::Aes256;
    if (!std::memcmp(uuid, kCipherChaCha20, 16)) return Cipher::ChaCha20;
    if (!std::memcmp(uuid, kCipherTwofish, 16)) return Cipher::Twofish;
    return Cipher::Unknown;
}

const char* cipher_name(Cipher c) {
    switch (c) {
        case Cipher::Aes256: return "AES-256";
        case Cipher::ChaCha20: return "ChaCha20";
        case Cipher::Twofish: return "Twofish";
        default: return "unknown";
    }
}

Kdf kdf_of(const Header& h) {
    if (h.major < 4) return Kdf::Aes;
    auto it = h.kdf_params.find("$UUID");
    if (it == h.kdf_params.end() || it->second.data.size() != 16) return Kdf::Unknown;
    const uint8_t* u = it->second.data.data();
    if (!std::memcmp(u, kKdfAes, 16) || !std::memcmp(u, kKdfAesKdbx4, 16)) return Kdf::Aes;
    if (!std::memcmp(u, kKdfArgon2d, 16)) return Kdf::Argon2d;
    if (!std::memcmp(u, kKdfArgon2id, 16)) return Kdf::Argon2id;
    return Kdf::Unknown;
}

const char* kdf_name(Kdf k) {
    switch (k) {
        case Kdf::Aes: return "AES-KDF";
        case Kdf::Argon2d: return "Argon2d";
        case Kdf::Argon2id: return "Argon2id";
        default: return "unknown";
    }
}

Result parse_header(const Bytes& file, Header& h) {
    if (file.size() < 12) return fail(Status::NotKdbx);
    Reader r(file.data(), file.size());
    uint32_t sig1 = 0, sig2 = 0, version = 0;
    r.le(sig1);
    r.le(sig2);
    r.le(version);
    if (sig1 != kSig1) return fail(Status::NotKdbx);
    if (sig2 == kSig2Kdb1) return fail(Status::Kdb1);
    if (sig2 == kSig2Kdbx2Beta) return fail(Status::UnsupportedVersion);
    if (sig2 != kSig2Kdbx) return fail(Status::NotKdbx);
    h.major = version >> 16;
    h.minor = version & 0xFFFF;
    if (h.major != 3 && h.major != 4) return fail(Status::UnsupportedVersion);

    while (true) {
        uint8_t id = 0;
        uint32_t size = 0;
        if (!r.le(id)) return fail(Status::Corrupt, "header is truncated");
        if (h.major >= 4) {
            if (!r.le(size)) return fail(Status::Corrupt, "header is truncated");
        } else {
            uint16_t s16 = 0;
            if (!r.le(s16)) return fail(Status::Corrupt, "header is truncated");
            size = s16;
        }
        const uint8_t* d;
        if (!r.bytes(size, d)) return fail(Status::Corrupt, "header is truncated");
        switch (id) {
            case 0: h.end = r.pos(); goto done;
            case 2:
                if (size != 16) return fail(Status::Corrupt, "bad cipher id");
                h.cipher = cipher_of(d);
                h.cipher_uuid.assign(d, d + 16);
                break;
            case 3:
                if (size != 4) return fail(Status::Corrupt, "bad compression flag");
                h.compression = uint32_t(d[0]) | uint32_t(d[1]) << 8 | uint32_t(d[2]) << 16 | uint32_t(d[3]) << 24;
                break;
            case 4: h.master_seed.assign(d, d + size); break;
            case 5: h.transform_seed.assign(d, d + size); break;
            case 6:
                if (size != 8) return fail(Status::Corrupt, "bad transform rounds");
                for (int i = 0; i < 8; ++i) h.transform_rounds |= uint64_t(d[i]) << (8 * i);
                break;
            case 7: h.iv.assign(d, d + size); break;
            case 8: h.protected_stream_key.assign(d, d + size); break;
            case 9: h.stream_start_bytes.assign(d, d + size); break;
            case 10:
                if (size != 4) return fail(Status::Corrupt, "bad inner stream id");
                h.inner_stream_id = uint32_t(d[0]) | uint32_t(d[1]) << 8 | uint32_t(d[2]) << 16 | uint32_t(d[3]) << 24;
                break;
            case 11:
                if (!parse_variant_dictionary(d, size, h.kdf_params))
                    return fail(Status::Corrupt, "bad key derivation parameters");
                h.kdf_raw.assign(d, d + size);
                break;
            case 12: h.custom_raw.assign(d, d + size); break;
            default: break;  // comment: ignored
        }
    }
done:
    if (h.master_seed.size() != 32) return fail(Status::Corrupt, "bad master seed");
    if (h.compression > 1) return fail(Status::Corrupt, "unknown compression");
    if (h.cipher == Cipher::Unknown || h.cipher == Cipher::Twofish)
        return fail(Status::UnsupportedCipher,
                    std::string("this database uses the ") + cipher_name(h.cipher) +
                        " cipher; only AES-256 and ChaCha20 are supported");
    const std::size_t want_iv = h.cipher == Cipher::ChaCha20 ? 12 : 16;
    if (h.iv.size() != want_iv) return fail(Status::Corrupt, "bad encryption IV");
    if (h.major < 4) {
        if (h.transform_seed.size() != 32) return fail(Status::Corrupt, "bad transform seed");
        if (h.stream_start_bytes.size() != 32) return fail(Status::Corrupt, "bad stream start bytes");
    }
    if (kdf_of(h) == Kdf::Unknown) return fail(Status::UnsupportedKdf);
    return {};
}

// ---- composite key and KDF -------------------------------------------------------------

Result composite_key(const Credentials& c, bool with_password, Hash256& out) {
    SecureBytes parts;
    if (with_password) {
        Hash256 p = crypto::sha256(c.password.data(), c.password.size());
        parts.insert(parts.end(), p.begin(), p.end());
        secure_wipe(p.data(), p.size());
    }
    if (!c.key_file.empty()) {
        SecureBytes k;
        Result r = key_file_component(c.key_file, k);
        if (!r.ok()) return r;
        parts.insert(parts.end(), k.begin(), k.end());
    }
    if (parts.empty()) return fail(Status::WrongKey, "enter a password or choose a key file");
    out = crypto::sha256(parts.data(), parts.size());
    return {};
}

Result transform_key(const Header& h, const Hash256& composite, Hash256& out) {
    const Kdf kdf = kdf_of(h);
    if (kdf == Kdf::Aes) {
        Bytes seed;
        uint64_t rounds = 0;
        if (h.major < 4) {
            seed = h.transform_seed;
            rounds = h.transform_rounds;
        } else {
            auto s = h.kdf_params.find("S");
            auto rr = h.kdf_params.find("R");
            if (s == h.kdf_params.end() || rr == h.kdf_params.end()) return fail(Status::Corrupt, "missing AES-KDF parameters");
            seed = s->second.data;
            rounds = variant_u64(rr->second);
        }
        if (seed.size() != 32) return fail(Status::Corrupt, "bad AES-KDF seed");
        if (!crypto::aes_kdf(composite, seed.data(), rounds, out)) return fail(Status::KdfFailed, "AES-KDF failed");
        return {};
    }
    auto get = [&](const char* k) -> const Variant* {
        auto it = h.kdf_params.find(k);
        return it == h.kdf_params.end() ? nullptr : &it->second;
    };
    const Variant *salt = get("S"), *par = get("P"), *mem = get("M"), *it = get("I"), *ver = get("V");
    if (!salt || !par || !mem || !it || !ver) return fail(Status::Corrupt, "missing Argon2 parameters");
    Bytes secret = get("K") ? get("K")->data : Bytes{};
    Bytes assoc = get("A") ? get("A")->data : Bytes{};
    const uint64_t memory = variant_u64(*mem);
    std::string err = crypto::argon2(kdf == Kdf::Argon2d ? crypto::Argon2Type::D : crypto::Argon2Type::ID,
                                     static_cast<uint32_t>(variant_u64(*ver)), composite, salt->data,
                                     static_cast<uint32_t>(variant_u64(*par)), memory / 1024, variant_u64(*it),
                                     secret, assoc, out);
    if (!err.empty()) return fail(Status::KdfFailed, err);
    return {};
}

// ---- payload ---------------------------------------------------------------------------

Result gunzip(const SecureBytes& in, SecureBytes& out) {
    z_stream zs{};
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) return fail(Status::Corrupt, "zlib init failed");
    out.clear();
    out.reserve(in.size() * 4 + 1024);
    zs.next_in = const_cast<Bytef*>(in.data());
    zs.avail_in = static_cast<uInt>(in.size());
    uint8_t chunk[16384];
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) break;
        out.insert(out.end(), chunk, chunk + (sizeof(chunk) - zs.avail_out));
        if (out.size() > kMaxXml) {
            rc = Z_MEM_ERROR;
            break;
        }
        if (rc == Z_OK && zs.avail_in == 0 && zs.avail_out != 0) break;  // truncated input
    }
    inflateEnd(&zs);
    secure_wipe(chunk, sizeof(chunk));
    if (rc != Z_STREAM_END) return fail(Status::Corrupt, "could not decompress the database");
    return {};
}

Result decrypt_payload(const Header& h, const Hash256& cipher_key, const uint8_t* data, std::size_t size,
                       SecureBytes& out) {
    if (h.cipher == Cipher::Aes256) {
        if (!crypto::aes256_cbc_decrypt(cipher_key.data(), h.iv.data(), data, size, out))
            return fail(Status::WrongKey);
        return {};
    }
    out.assign(data, data + size);
    auto stream = crypto::make_chacha20(cipher_key.data(), h.iv.data());
    if (!stream->apply(out.data(), out.size())) return fail(Status::Corrupt, "ChaCha20 failed");
    return {};
}

std::unique_ptr<crypto::KeyStream> inner_stream(uint32_t id, const SecureBytes& key, Result& r) {
    if (id == 2) {
        Hash256 k = crypto::sha256(key.data(), key.size());
        auto s = crypto::make_salsa20(k.data(), kSalsaNonce);
        secure_wipe(k.data(), k.size());
        return s;
    }
    if (id == 3) {
        crypto::Hash512 k = crypto::sha512({{key.data(), key.size()}});
        auto s = crypto::make_chacha20(k.data(), k.data() + 32);
        secure_wipe(k.data(), k.size());
        return s;
    }
    if (id != 0) r = fail(Status::UnsupportedCipher, "unsupported protected-field cipher");
    return nullptr;
}

// ---- XML -------------------------------------------------------------------------------

bool is_true(const char* s) { return s && (std::strcmp(s, "True") == 0 || std::strcmp(s, "true") == 0 || std::strcmp(s, "1") == 0); }

// Decrypts every Protected="True" value in document order, replacing it with its plain text.
bool unprotect(pugi::xml_node node, crypto::KeyStream* stream) {
    for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
        if (child.type() != pugi::node_element) continue;
        if (is_true(child.attribute("Protected").value())) {
            SecureBytes raw;
            if (!crypto::base64_decode(child.child_value(), raw)) return false;
            if (stream && !raw.empty() && !stream->apply(raw.data(), raw.size())) return false;
            std::string plain(raw.begin(), raw.end());
            set_text(child, plain);
            wipe_string(plain);
            child.remove_attribute("Protected");
            child.append_attribute("WasProtected") = "True";
        }
        if (!unprotect(child, stream)) return false;
    }
    return true;
}

std::string uuid_hex(const char* b64) {
    SecureBytes raw;
    if (!crypto::base64_decode(b64 ? b64 : "", raw) || raw.size() != 16) return {};
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (uint8_t b : raw) {
        s.push_back(hex[b >> 4]);
        s.push_back(hex[b & 15]);
    }
    return s;
}

std::time_t parse_time(const char* text) {
    if (!text || !*text) return 0;
    if (std::strchr(text, '-')) {  // ISO 8601, KDBX 3
        std::tm tm{};
        if (std::sscanf(text, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
                        &tm.tm_sec) < 3)
            return 0;
        tm.tm_year -= 1900;
        tm.tm_mon -= 1;
        return timegm(&tm);
    }
    SecureBytes raw;  // KDBX 4: base64 of int64 seconds since 0001-01-01
    if (!crypto::base64_decode(text, raw) || raw.size() != 8) return 0;
    int64_t secs = 0;
    for (int i = 0; i < 8; ++i) secs |= int64_t(raw[i]) << (8 * i);
    return static_cast<std::time_t>(secs - 62135596800LL);
}

void split_tags(const char* text, std::vector<std::string>& out) {
    std::string cur;
    for (const char* p = text; p && *p; ++p) {
        if (*p == ';' || *p == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else if (!(cur.empty() && *p == ' ')) {
            cur.push_back(*p);
        }
    }
    if (!cur.empty()) out.push_back(cur);
}

void read_entry(pugi::xml_node node, Entry& e) {
    e.uuid = uuid_hex(node.child_value("UUID"));
    e.icon = node.child("IconID").text().as_int();
    split_tags(node.child_value("Tags"), e.tags);
    pugi::xml_node times = node.child("Times");
    e.modified = parse_time(times.child_value("LastModificationTime"));
    e.expires = is_true(times.child_value("Expires"));
    e.expiry = parse_time(times.child_value("ExpiryTime"));
    for (pugi::xml_node s : node.children("String")) {
        std::string key = s.child_value("Key");
        pugi::xml_node value = s.child("Value");
        std::string v = value.child_value();
        if (key == "Title") e.title = std::move(v);
        else if (key == "UserName") e.username = std::move(v);
        else if (key == "Password") e.password = std::move(v);
        else if (key == "URL") e.url = std::move(v);
        else if (key == "Notes") e.notes = std::move(v);
        else e.custom.push_back(Field{std::move(key), std::move(v), is_true(value.attribute("WasProtected").value())});
    }
    for (pugi::xml_node b : node.children("Binary")) e.attachments.emplace_back(b.child_value("Key"));
}

void read_group(pugi::xml_node node, Group& g, const std::string& recycle_uuid) {
    g.uuid = uuid_hex(node.child_value("UUID"));
    g.name = node.child_value("Name");
    g.notes = node.child_value("Notes");
    g.icon = node.child("IconID").text().as_int();
    g.is_recycle_bin = !recycle_uuid.empty() && g.uuid == recycle_uuid;
    for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
        if (std::strcmp(child.name(), "Group") == 0) {
            auto sub = std::make_unique<Group>();
            sub->parent = &g;
            read_group(child, *sub, recycle_uuid);
            g.groups.push_back(std::move(sub));
        } else if (std::strcmp(child.name(), "Entry") == 0) {
            auto e = std::make_unique<Entry>();
            e->parent = &g;
            read_entry(child, *e);  // History is skipped: only current versions are shown
            g.entries.push_back(std::move(e));
        }
    }
}

// Whitespace-only values (a password of " ") must survive a load and save.
constexpr unsigned kParseFlags = pugi::parse_default | pugi::parse_ws_pcdata_single;

Result load_xml(const SecureBytes& xml, crypto::KeyStream* stream, const Hash256* header_hash, pugi::xml_document& doc) {
    install_wiping_xml_allocator();
    pugi::xml_parse_result pr = doc.load_buffer(xml.data(), xml.size(), kParseFlags, pugi::encoding_utf8);
    if (!pr) return fail(Status::Corrupt, std::string("XML error: ") + pr.description());
    pugi::xml_node file = doc.child("KeePassFile");
    if (!file) return fail(Status::Corrupt, "not a KeePass XML document");
    if (!unprotect(file, stream)) return fail(Status::Corrupt, "bad protected value");
    if (header_hash) {
        const char* stored = file.child("Meta").child_value("HeaderHash");
        if (*stored) {
            SecureBytes raw;
            if (!crypto::base64_decode(stored, raw) || raw.size() != 32 ||
                !crypto::equal(raw.data(), header_hash->data(), 32))
                return fail(Status::Corrupt, "header hash mismatch (file was modified)");
        }
    }
    return {};
}

Result build_tree(const pugi::xml_document& doc, Database& db) {
    pugi::xml_node file = doc.child("KeePassFile");
    pugi::xml_node meta = file.child("Meta");
    db.name = meta.child_value("DatabaseName");
    db.generator = meta.child_value("Generator");
    std::string recycle;
    if (!meta.child("RecycleBinEnabled") || is_true(meta.child_value("RecycleBinEnabled")))
        recycle = uuid_hex(meta.child_value("RecycleBinUUID"));
    pugi::xml_node root = file.child("Root").child("Group");
    if (!root) return fail(Status::Corrupt, "database has no root group");
    db.root = std::make_unique<Group>();
    read_group(root, *db.root, recycle);
    if (db.name.empty()) db.name = db.root->name;
    return {};
}

void wipe_group(Group& g);

Result read_kdbx4(const Bytes& file, const Header& h, const Hash256& transformed, SecureBytes& xml,
                  std::unique_ptr<crypto::KeyStream>& stream, std::vector<SaveState::Binary>& binaries) {
    Reader r(file.data(), file.size(), h.end);
    const uint8_t *stored_hash, *stored_hmac;
    if (!r.bytes(32, stored_hash) || !r.bytes(32, stored_hmac)) return fail(Status::Corrupt, "file is truncated");
    Hash256 hh = crypto::sha256(file.data(), h.end);
    if (!crypto::equal(hh.data(), stored_hash, 32)) return fail(Status::Corrupt, "header checksum mismatch");

    const uint8_t one = 1;
    crypto::Hash512 hmac_base = crypto::sha512(
        {{h.master_seed.data(), 32}, {transformed.data(), 32}, {&one, 1}});
    auto block_key = [&](uint64_t index) {
        uint8_t idx[8];
        put_u64(idx, index);
        return crypto::sha512({{idx, 8}, {hmac_base.data(), 64}});
    };
    crypto::Hash512 hk = block_key(UINT64_MAX);
    Hash256 header_mac = crypto::hmac_sha256(hk.data(), hk.size(), {{file.data(), h.end}});
    secure_wipe(hk.data(), hk.size());
    if (!crypto::equal(header_mac.data(), stored_hmac, 32)) {
        secure_wipe(hmac_base.data(), hmac_base.size());
        return fail(Status::WrongKey);
    }

    SecureBytes cipher;
    cipher.reserve(r.remaining());
    for (uint64_t index = 0;; ++index) {
        const uint8_t* mac;
        int32_t size = 0;
        const uint8_t* data;
        if (!r.bytes(32, mac) || !r.le(size) || size < 0 || !r.bytes(static_cast<std::size_t>(size), data)) {
            secure_wipe(hmac_base.data(), hmac_base.size());
            return fail(Status::Corrupt, "file is truncated");
        }
        uint8_t idx[8], sz[4];
        put_u64(idx, index);
        put_u32(sz, static_cast<uint32_t>(size));
        crypto::Hash512 key = block_key(index);
        Hash256 m = crypto::hmac_sha256(key.data(), key.size(), {{idx, 8}, {sz, 4}, {data, static_cast<std::size_t>(size)}});
        secure_wipe(key.data(), key.size());
        if (!crypto::equal(m.data(), mac, 32)) {
            secure_wipe(hmac_base.data(), hmac_base.size());
            return fail(Status::Corrupt, "block checksum mismatch (file is damaged)");
        }
        if (size == 0) break;
        cipher.insert(cipher.end(), data, data + size);
    }
    secure_wipe(hmac_base.data(), hmac_base.size());

    Hash256 cipher_key = crypto::sha256({{h.master_seed.data(), 32}, {transformed.data(), 32}});
    SecureBytes plain;
    Result res = decrypt_payload(h, cipher_key, cipher.data(), cipher.size(), plain);
    secure_wipe(cipher_key.data(), cipher_key.size());
    wipe_vector(cipher);
    if (!res.ok()) return res.status == Status::WrongKey ? fail(Status::Corrupt, "could not decrypt the payload") : res;

    SecureBytes inner;
    if (h.compression == 1) {
        res = gunzip(plain, inner);
        if (!res.ok()) return res;
    } else {
        inner.swap(plain);
    }

    // Inner header: stream id, stream key, binaries.
    Reader ir(inner.data(), inner.size());
    uint32_t stream_id = 0;
    SecureBytes stream_key;
    while (true) {
        uint8_t id = 0;
        int32_t size = 0;
        const uint8_t* d;
        if (!ir.le(id) || !ir.le(size) || size < 0 || !ir.bytes(static_cast<std::size_t>(size), d))
            return fail(Status::Corrupt, "inner header is truncated");
        if (id == 0) break;
        if (id == 1 && size == 4) stream_id = uint32_t(d[0]) | uint32_t(d[1]) << 8 | uint32_t(d[2]) << 16 | uint32_t(d[3]) << 24;
        if (id == 2) stream_key.assign(d, d + size);
        if (id == 3 && size >= 1) {
            SaveState::Binary b;
            b.flags = d[0];
            b.data.assign(d + 1, d + size);
            binaries.push_back(std::move(b));
        }
    }
    Result sr;
    stream = inner_stream(stream_id, stream_key, sr);
    if (!sr.ok()) return sr;
    xml.assign(inner.begin() + static_cast<std::ptrdiff_t>(ir.pos()), inner.end());
    return {};
}

Result read_kdbx3(const Bytes& file, const Header& h, const Hash256& transformed, SecureBytes& xml,
                  std::unique_ptr<crypto::KeyStream>& stream, std::vector<SaveState::Binary>&) {
    Hash256 key = crypto::sha256({{h.master_seed.data(), 32}, {transformed.data(), 32}});
    SecureBytes plain;
    Result res = decrypt_payload(h, key, file.data() + h.end, file.size() - h.end, plain);
    secure_wipe(key.data(), key.size());
    if (!res.ok()) return res;
    if (plain.size() < 32 || !crypto::equal(plain.data(), h.stream_start_bytes.data(), 32)) return fail(Status::WrongKey);

    SecureBytes joined;
    Reader r(plain.data(), plain.size(), 32);
    for (uint32_t expected = 0;; ++expected) {
        uint32_t index = 0;
        int32_t size = 0;
        const uint8_t *hash, *data;
        if (!r.le(index) || !r.bytes(32, hash) || !r.le(size) || size < 0 ||
            !r.bytes(static_cast<std::size_t>(size), data))
            return fail(Status::Corrupt, "file is truncated");
        if (index != expected) return fail(Status::Corrupt, "blocks out of order");
        if (size == 0) break;
        Hash256 hh = crypto::sha256(data, static_cast<std::size_t>(size));
        if (!crypto::equal(hh.data(), hash, 32)) return fail(Status::Corrupt, "block checksum mismatch (file is damaged)");
        joined.insert(joined.end(), data, data + size);
    }
    wipe_vector(plain);
    if (h.compression == 1) {
        res = gunzip(joined, xml);
        if (!res.ok()) return res;
    } else {
        xml.swap(joined);
    }
    Result sr;
    stream = inner_stream(h.inner_stream_id, h.protected_stream_key, sr);
    return sr;
}

Result open_transformed(const Bytes& file, const Header& h, const Hash256& transformed, Database& db);

Result open_with(const Bytes& file, const Header& h, const Credentials& c, bool with_password, Database& db) {
    Hash256 composite{}, transformed{};
    Result r = composite_key(c, with_password, composite);
    if (!r.ok()) return r;
    r = transform_key(h, composite, transformed);
    secure_wipe(composite.data(), composite.size());
    if (!r.ok()) return r;

    r = open_transformed(file, h, transformed, db);
    secure_wipe(transformed.data(), transformed.size());
    return r;
}

Result open_transformed(const Bytes& file, const Header& h, const Hash256& transformed, Database& db) {
    auto st = std::make_unique<SaveState>();
    SecureBytes xml;
    std::unique_ptr<crypto::KeyStream> stream;
    Result r = h.major >= 4 ? read_kdbx4(file, h, transformed, xml, stream, st->binaries)
                            : read_kdbx3(file, h, transformed, xml, stream, st->binaries);
    if (!r.ok()) return r;

    Hash256 header_hash = crypto::sha256(file.data(), h.end);
    r = load_xml(xml, stream.get(), h.major < 4 ? &header_hash : nullptr, st->doc);
    wipe_vector(xml);
    if (r.ok()) r = build_tree(st->doc, db);
    if (!r.ok()) {
        db.wipe();
        return r;
    }
    st->major = h.major;
    st->minor = h.minor;
    std::memcpy(st->cipher_uuid, h.cipher_uuid.data(), 16);
    st->compression = h.compression;
    st->kdf_params = h.kdf_raw;
    st->public_custom_data = h.custom_raw;
    st->transform_seed = h.transform_seed;
    st->transform_rounds = h.transform_rounds;
    st->transformed_key.assign(transformed.begin(), transformed.end());
    db.state = std::move(st);
    db.version_major = h.major;
    db.version_minor = h.minor;
    db.cipher = cipher_name(h.cipher);
    db.kdf = kdf_name(kdf_of(h));
    return {};
}

void wipe_group(Group& g) {
    wipe_string(g.name);
    wipe_string(g.notes);
    for (auto& e : g.entries) {
        wipe_string(e->title);
        wipe_string(e->username);
        wipe_string(e->password);
        wipe_string(e->url);
        wipe_string(e->notes);
        for (auto& f : e->custom) {
            wipe_string(f.key);
            wipe_string(f.value);
        }
        for (auto& a : e->attachments) wipe_string(a);
        for (auto& t : e->tags) wipe_string(t);
    }
    for (auto& sub : g.groups) wipe_group(*sub);
}

std::size_t count_entries(const Group& g) {
    std::size_t n = g.entries.size();
    for (const auto& sub : g.groups) n += count_entries(*sub);
    return n;
}

const Entry* find_in(const Group& g, const std::string& uuid) {
    for (const auto& e : g.entries)
        if (e->uuid == uuid) return e.get();
    for (const auto& sub : g.groups)
        if (const Entry* e = find_in(*sub, uuid)) return e;
    return nullptr;
}


// ---- writing ---------------------------------------------------------------------------

constexpr std::size_t kBlockSize = 1u << 20;

template <typename V>
void append_le(V& out, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

template <typename V>
void append(V& out, const uint8_t* d, std::size_t n) {
    out.insert(out.end(), d, d + n);
}

bool serialize_variant_dictionary(const std::map<std::string, Variant>& vars, Bytes& out) {
    out.clear();
    append_le(out, 0x0100, 2);
    for (const auto& kv : vars) {
        out.push_back(kv.second.type);
        append_le(out, kv.first.size(), 4);
        append(out, reinterpret_cast<const uint8_t*>(kv.first.data()), kv.first.size());
        append_le(out, kv.second.data.size(), 4);
        append(out, kv.second.data.data(), kv.second.data.size());
    }
    out.push_back(0);
    return true;
}

Result gzip(const SecureBytes& in, SecureBytes& out) {
    z_stream zs{};
    if (deflateInit2(&zs, 6, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return fail(Status::Io, "zlib init failed");
    out.clear();
    out.reserve(in.size() / 2 + 1024);
    zs.next_in = const_cast<Bytef*>(in.data());
    zs.avail_in = static_cast<uInt>(in.size());
    uint8_t chunk[16384];
    int rc = Z_OK;
    while (rc == Z_OK) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        rc = deflate(&zs, Z_FINISH);
        out.insert(out.end(), chunk, chunk + (sizeof(chunk) - zs.avail_out));
    }
    deflateEnd(&zs);
    secure_wipe(chunk, sizeof(chunk));
    if (rc != Z_STREAM_END) return fail(Status::Io, "could not compress the database");
    return {};
}

Result encrypt_payload(Cipher cipher, const Hash256& key, const Bytes& iv, const SecureBytes& plain, SecureBytes& out) {
    if (cipher == Cipher::Aes256) {
        if (!crypto::aes256_cbc_encrypt(key.data(), iv.data(), plain.data(), plain.size(), out))
            return fail(Status::Io, "AES encryption failed");
        return {};
    }
    out.assign(plain.begin(), plain.end());
    auto stream = crypto::make_chacha20(key.data(), iv.data());
    if (!stream->apply(out.data(), out.size())) return fail(Status::Io, "ChaCha20 failed");
    return {};
}

// Encrypts every WasProtected="True" value in document order (the reverse of unprotect()).
bool protect(pugi::xml_node node, crypto::KeyStream* stream) {
    for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
        if (child.type() != pugi::node_element) continue;
        if (pugi::xml_attribute a = child.attribute("WasProtected")) {
            const bool was = is_true(a.value());
            child.remove_attribute(a);
            if (was) {
                const char* text = child.child_value();
                SecureBytes raw(reinterpret_cast<const uint8_t*>(text),
                                reinterpret_cast<const uint8_t*>(text) + std::strlen(text));
                if (stream && !raw.empty() && !stream->apply(raw.data(), raw.size())) return false;
                std::string b64 = crypto::base64_encode(raw.data(), raw.size());
                set_text(child, b64);
                child.append_attribute("Protected") = "True";
            }
        }
        if (!protect(child, stream)) return false;
    }
    return true;
}

struct SecureWriter : pugi::xml_writer {
    SecureBytes& out;
    explicit SecureWriter(SecureBytes& o) : out(o) {}
    void write(const void* data, std::size_t size) override {
        append(out, static_cast<const uint8_t*>(data), size);
    }
};

void write_xml(const pugi::xml_document& doc, SecureBytes& out) {
    static const char decl[] = "<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"yes\"?>\n";
    out.clear();
    append(out, reinterpret_cast<const uint8_t*>(decl), sizeof(decl) - 1);
    SecureWriter w(out);
    doc.save(w, "", pugi::format_raw | pugi::format_no_declaration, pugi::encoding_utf8);
}

// The document as it will be written: protected values encrypted with `stream`, header hash set
// (KDBX 3) or removed (KDBX 4), generator updated.
Result render_xml(const SaveState& st, crypto::KeyStream* stream, const Hash256* header_hash, SecureBytes& out) {
    pugi::xml_document copy;
    copy.reset(st.doc);
    pugi::xml_node file = copy.child("KeePassFile");
    pugi::xml_node meta = file.child("Meta");
    if (!file || !meta) return fail(Status::Corrupt, "document has no Meta element");
    if (pugi::xml_node gen = meta.child("Generator")) gen.text().set("KeeZero");
    if (header_hash) {
        pugi::xml_node hh = meta.child("HeaderHash");
        if (!hh) hh = meta.insert_child_after("HeaderHash", meta.child("Generator"));
        std::string b64 = crypto::base64_encode(header_hash->data(), header_hash->size());
        hh.text().set(b64.c_str());
    } else {
        meta.remove_child("HeaderHash");
    }
    if (!protect(file, stream)) return fail(Status::Io, "could not encrypt protected values");
    write_xml(copy, out);
    return {};
}

// The plain document (protected values readable) for comparing before and after a save.
void canonical_xml(const pugi::xml_document& doc, SecureBytes& out) {
    pugi::xml_document copy;
    copy.reset(doc);
    pugi::xml_node meta = copy.child("KeePassFile").child("Meta");
    meta.remove_child("HeaderHash");
    if (pugi::xml_node gen = meta.child("Generator")) gen.text().set("KeeZero");
    write_xml(copy, out);
}

void header_field4(Bytes& out, uint8_t id, const uint8_t* d, std::size_t n) {
    out.push_back(id);
    append_le(out, n, 4);
    append(out, d, n);
}
void header_field3(Bytes& out, uint8_t id, const uint8_t* d, std::size_t n) {
    out.push_back(id);
    append_le(out, n, 2);
    append(out, d, n);
}

Result write_kdbx4(const SaveState& st, Bytes& out) {
    const Cipher cipher = cipher_of(st.cipher_uuid);
    Bytes seed(32), iv(cipher == Cipher::ChaCha20 ? 12 : 16);
    SecureBytes stream_key(64);
    if (!crypto::random_bytes(seed.data(), seed.size()) || !crypto::random_bytes(iv.data(), iv.size()) ||
        !crypto::random_bytes(stream_key.data(), stream_key.size()))
        return fail(Status::Io, "random number generator failed");
    if (st.transformed_key.size() != 32) return fail(Status::Io, "no master key");

    out.clear();
    append_le(out, kSig1, 4);
    append_le(out, kSig2Kdbx, 4);
    append_le(out, (st.major << 16) | st.minor, 4);
    uint8_t buf[8];
    header_field4(out, 2, st.cipher_uuid, 16);
    put_u32(buf, st.compression);
    header_field4(out, 3, buf, 4);
    header_field4(out, 4, seed.data(), seed.size());
    header_field4(out, 7, iv.data(), iv.size());
    header_field4(out, 11, st.kdf_params.data(), st.kdf_params.size());
    if (!st.public_custom_data.empty())
        header_field4(out, 12, st.public_custom_data.data(), st.public_custom_data.size());
    const uint8_t end[4] = {'\r', '\n', '\r', '\n'};
    header_field4(out, 0, end, 4);
    const std::size_t header_end = out.size();

    Hash256 transformed{};
    std::memcpy(transformed.data(), st.transformed_key.data(), 32);
    const uint8_t one = 1;
    crypto::Hash512 hmac_base = crypto::sha512({{seed.data(), 32}, {transformed.data(), 32}, {&one, 1}});
    auto block_key = [&](uint64_t index) {
        uint8_t idx[8];
        put_u64(idx, index);
        return crypto::sha512({{idx, 8}, {hmac_base.data(), 64}});
    };
    Hash256 hh = crypto::sha256(out.data(), header_end);
    append(out, hh.data(), 32);
    crypto::Hash512 hk = block_key(UINT64_MAX);
    Hash256 header_mac = crypto::hmac_sha256(hk.data(), hk.size(), {{out.data(), header_end}});
    secure_wipe(hk.data(), hk.size());
    append(out, header_mac.data(), 32);

    // Inner header + XML.
    SecureBytes plain;
    auto inner_field = [&](uint8_t id, const uint8_t* d, std::size_t n, const uint8_t* prefix = nullptr) {
        plain.push_back(id);
        append_le(plain, n + (prefix ? 1 : 0), 4);
        if (prefix) plain.push_back(*prefix);
        append(plain, d, n);
    };
    put_u32(buf, 3);  // ChaCha20
    inner_field(1, buf, 4);
    inner_field(2, stream_key.data(), stream_key.size());
    for (const auto& b : st.binaries) inner_field(3, b.data.data(), b.data.size(), &b.flags);
    inner_field(0, nullptr, 0);
    Result r;
    auto stream = inner_stream(3, stream_key, r);
    if (!r.ok()) return r;
    SecureBytes xml;
    r = render_xml(st, stream.get(), nullptr, xml);
    if (!r.ok()) return r;
    plain.insert(plain.end(), xml.begin(), xml.end());
    wipe_vector(xml);
    if (st.compression == 1) {
        SecureBytes z;
        r = gzip(plain, z);
        if (!r.ok()) return r;
        plain.swap(z);
    }
    Hash256 cipher_key = crypto::sha256({{seed.data(), 32}, {transformed.data(), 32}});
    SecureBytes encrypted;
    r = encrypt_payload(cipher, cipher_key, iv, plain, encrypted);
    secure_wipe(cipher_key.data(), cipher_key.size());
    secure_wipe(transformed.data(), transformed.size());
    wipe_vector(plain);
    if (!r.ok()) {
        secure_wipe(hmac_base.data(), hmac_base.size());
        return r;
    }

    std::size_t pos = 0;
    for (uint64_t index = 0;; ++index) {
        const std::size_t n = std::min(kBlockSize, encrypted.size() - pos);
        uint8_t idx[8], sz[4];
        put_u64(idx, index);
        put_u32(sz, static_cast<uint32_t>(n));
        crypto::Hash512 key = block_key(index);
        Hash256 m = crypto::hmac_sha256(key.data(), key.size(), {{idx, 8}, {sz, 4}, {encrypted.data() + pos, n}});
        secure_wipe(key.data(), key.size());
        append(out, m.data(), 32);
        append(out, sz, 4);
        append(out, encrypted.data() + pos, n);
        pos += n;
        if (n == 0) break;
    }
    secure_wipe(hmac_base.data(), hmac_base.size());
    return {};
}

Result write_kdbx3(const SaveState& st, Bytes& out) {
    const Cipher cipher = cipher_of(st.cipher_uuid);
    Bytes seed(32), iv(cipher == Cipher::ChaCha20 ? 12 : 16), start(32);
    SecureBytes stream_key(32);
    if (!crypto::random_bytes(seed.data(), seed.size()) || !crypto::random_bytes(iv.data(), iv.size()) ||
        !crypto::random_bytes(start.data(), start.size()) ||
        !crypto::random_bytes(stream_key.data(), stream_key.size()))
        return fail(Status::Io, "random number generator failed");
    if (st.transformed_key.size() != 32 || st.transform_seed.size() != 32) return fail(Status::Io, "no master key");

    out.clear();
    append_le(out, kSig1, 4);
    append_le(out, kSig2Kdbx, 4);
    append_le(out, (st.major << 16) | st.minor, 4);
    uint8_t buf[8];
    header_field3(out, 2, st.cipher_uuid, 16);
    put_u32(buf, st.compression);
    header_field3(out, 3, buf, 4);
    header_field3(out, 4, seed.data(), seed.size());
    header_field3(out, 5, st.transform_seed.data(), 32);
    put_u64(buf, st.transform_rounds);
    header_field3(out, 6, buf, 8);
    header_field3(out, 7, iv.data(), iv.size());
    header_field3(out, 8, stream_key.data(), stream_key.size());
    header_field3(out, 9, start.data(), start.size());
    put_u32(buf, 2);  // Salsa20
    header_field3(out, 10, buf, 4);
    const uint8_t end[4] = {'\r', '\n', '\r', '\n'};
    header_field3(out, 0, end, 4);
    const Hash256 header_hash = crypto::sha256(out.data(), out.size());

    Result r;
    auto stream = inner_stream(2, stream_key, r);
    if (!r.ok()) return r;
    SecureBytes data;
    r = render_xml(st, stream.get(), &header_hash, data);
    if (!r.ok()) return r;
    if (st.compression == 1) {
        SecureBytes z;
        r = gzip(data, z);
        if (!r.ok()) return r;
        data.swap(z);
    }
    SecureBytes plain;
    append(plain, start.data(), start.size());
    std::size_t pos = 0;
    for (uint32_t index = 0;; ++index) {
        const std::size_t n = std::min(kBlockSize, data.size() - pos);
        append_le(plain, index, 4);
        if (n == 0) {
            const uint8_t zero[32] = {};
            append(plain, zero, 32);
        } else {
            Hash256 h = crypto::sha256(data.data() + pos, n);
            append(plain, h.data(), 32);
        }
        append_le(plain, n, 4);
        append(plain, data.data() + pos, n);
        pos += n;
        if (n == 0) break;
    }
    wipe_vector(data);
    Hash256 key = crypto::sha256({{seed.data(), 32}, {st.transformed_key.data(), 32}});
    SecureBytes encrypted;
    r = encrypt_payload(cipher, key, iv, plain, encrypted);
    secure_wipe(key.data(), key.size());
    wipe_vector(plain);
    if (!r.ok()) return r;
    append(out, encrypted.data(), encrypted.size());
    return {};
}

bool same_binaries(const std::vector<SaveState::Binary>& a, const std::vector<SaveState::Binary>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].flags != b[i].flags || a[i].data != b[i].data) return false;
    return true;
}

// Parses a KDBX 4 variant dictionary into the header's map (for derive_key()).
Result header_for_key(const NewKey& key, Header& h) {
    h.major = key.major;
    if (key.major >= 4) {
        if (!parse_variant_dictionary(key.kdf_params.data(), key.kdf_params.size(), h.kdf_params))
            return fail(Status::Corrupt, "bad key derivation parameters");
        if (kdf_of(h) == Kdf::Unknown) return fail(Status::UnsupportedKdf);
    } else {
        h.transform_seed = key.transform_seed;
        h.transform_rounds = key.transform_rounds;
    }
    return {};
}

Variant make_variant(uint8_t type, const uint8_t* d, std::size_t n) {
    Variant v;
    v.type = type;
    v.data.assign(d, d + n);
    return v;
}
Variant u64_variant(uint64_t v) {
    uint8_t b[8];
    put_u64(b, v);
    return make_variant(0x05, b, 8);
}
Variant u32_variant(uint32_t v) {
    uint8_t b[4];
    put_u32(b, v);
    return make_variant(0x04, b, 4);
}

const char* kNewDatabaseXml =
    "<KeePassFile><Meta><Generator>KeeZero</Generator><DatabaseName/><DatabaseNameChanged/>"
    "<DatabaseDescription/><DatabaseDescriptionChanged/><DefaultUserName/><DefaultUserNameChanged/>"
    "<MaintenanceHistoryDays>365</MaintenanceHistoryDays><Color/><MasterKeyChanged/>"
    "<MasterKeyChangeRec>-1</MasterKeyChangeRec><MasterKeyChangeForce>-1</MasterKeyChangeForce>"
    "<MemoryProtection><ProtectTitle>False</ProtectTitle><ProtectUserName>False</ProtectUserName>"
    "<ProtectPassword>True</ProtectPassword><ProtectURL>False</ProtectURL><ProtectNotes>False</ProtectNotes>"
    "</MemoryProtection><CustomIcons/><RecycleBinEnabled>True</RecycleBinEnabled>"
    "<RecycleBinUUID>AAAAAAAAAAAAAAAAAAAAAA==</RecycleBinUUID><RecycleBinChanged/>"
    "<EntryTemplatesGroup>AAAAAAAAAAAAAAAAAAAAAA==</EntryTemplatesGroup><EntryTemplatesGroupChanged/>"
    "<LastSelectedGroup>AAAAAAAAAAAAAAAAAAAAAA==</LastSelectedGroup>"
    "<LastTopVisibleGroup>AAAAAAAAAAAAAAAAAAAAAA==</LastTopVisibleGroup>"
    "<HistoryMaxItems>10</HistoryMaxItems><HistoryMaxSize>6291456</HistoryMaxSize><SettingsChanged/>"
    "<CustomData/></Meta><Root><Group><UUID/><Name/><Notes/><IconID>48</IconID><Times/>"
    "<IsExpanded>True</IsExpanded><DefaultAutoTypeSequence/><EnableAutoType>null</EnableAutoType>"
    "<EnableSearching>null</EnableSearching><LastTopVisibleEntry>AAAAAAAAAAAAAAAAAAAAAA==</LastTopVisibleEntry>"
    "</Group><DeletedObjects/></Root></KeePassFile>";

}  // namespace

const Field* Entry::find(const std::string& key) const {
    for (const auto& f : custom)
        if (f.key == key) return &f;
    return nullptr;
}

Database::Database() = default;
Database::~Database() { wipe(); }

void Database::wipe() {
    if (root) wipe_group(*root);
    root.reset();
    wipe_string(name);
    state.reset();
}

std::string uuid_hex_of(const char* b64) { return uuid_hex(b64); }

Result rebuild_tree(Database& db) {
    if (!db.state) return fail(Status::Corrupt, "database is not open");
    if (db.root) wipe_group(*db.root);
    db.root.reset();
    wipe_string(db.name);
    return build_tree(db.state->doc, db);
}

std::size_t Database::entry_count() const { return root ? count_entries(*root) : 0; }

const Entry* Database::find_entry(const std::string& uuid_hex_value) const {
    return root ? find_in(*root, uuid_hex_value) : nullptr;
}

std::string Database::resolve(const std::string& value, int depth) const {
    if (depth > 5 || value.find("{REF:") == std::string::npos) return value;
    std::string out;
    std::size_t pos = 0;
    while (true) {
        const std::size_t start = value.find("{REF:", pos);
        if (start == std::string::npos) break;
        const std::size_t end = value.find('}', start);
        if (end == std::string::npos) break;
        out.append(value, pos, start - pos);
        // {REF:F@I:UUID}
        const std::string ref = value.substr(start + 5, end - start - 5);
        std::string replacement = value.substr(start, end - start + 1);
        if (ref.size() == 2 + 2 + 32 && ref[1] == '@' && (ref[2] == 'I' || ref[2] == 'i') && ref[3] == ':') {
            std::string id = ref.substr(4);
            std::transform(id.begin(), id.end(), id.begin(), [](unsigned char ch) { return std::tolower(ch); });
            if (const Entry* e = find_entry(id)) {
                switch (std::toupper(static_cast<unsigned char>(ref[0]))) {
                    case 'T': replacement = resolve(e->title, depth + 1); break;
                    case 'U': replacement = resolve(e->username, depth + 1); break;
                    case 'P': replacement = resolve(e->password, depth + 1); break;
                    case 'A': replacement = resolve(e->url, depth + 1); break;
                    case 'N': replacement = resolve(e->notes, depth + 1); break;
                    default: break;
                }
            }
        }
        out += replacement;
        pos = end + 1;
    }
    out.append(value, pos, std::string::npos);
    return out;
}

Result read_header_info(const Bytes& file, HeaderInfo& info) {
    Header h;
    Result r = parse_header(file, h);
    info.version_major = h.major;
    info.version_minor = h.minor;
    info.cipher = cipher_name(h.cipher);
    if (!r.ok() && r.status != Status::UnsupportedKdf) return r;
    const Kdf k = kdf_of(h);
    info.kdf = kdf_name(k);
    if (k == Kdf::Aes) {
        info.kdf_rounds = h.transform_rounds;
        auto it = h.kdf_params.find("R");
        if (it != h.kdf_params.end()) info.kdf_rounds = variant_u64(it->second);
    } else {
        auto m = h.kdf_params.find("M"), i = h.kdf_params.find("I"), p = h.kdf_params.find("P");
        if (m != h.kdf_params.end()) info.kdf_memory_kib = variant_u64(m->second) / 1024;
        if (i != h.kdf_params.end()) info.kdf_iterations = variant_u64(i->second);
        if (p != h.kdf_params.end()) info.kdf_parallelism = static_cast<uint32_t>(variant_u64(p->second));
    }
    return r;
}

Result key_file_component(const SecureBytes& contents, SecureBytes& out) {
    out.clear();
    if (contents.empty()) return fail(Status::InvalidKeyFile, "the key file is empty");

    // XML key file (KeePass 2.x: version 1.0 base64, version 2.0 hex with checksum).
    const std::string_view head(reinterpret_cast<const char*>(contents.data()), std::min<std::size_t>(contents.size(), 512));
    if (head.find("<KeyFile") != std::string_view::npos) {
        install_wiping_xml_allocator();
        pugi::xml_document doc;
        if (doc.load_buffer(contents.data(), contents.size())) {
            pugi::xml_node kf = doc.child("KeyFile");
            const std::string version = kf.child("Meta").child_value("Version");
            pugi::xml_node data = kf.child("Key").child("Data");
            if (kf && data) {
                SecureBytes key;
                if (version.rfind("2.", 0) == 0) {
                    if (!crypto::hex_decode(data.child_value(), key) || key.size() != 32)
                        return fail(Status::InvalidKeyFile, "the key file data is invalid");
                    const char* hash = data.attribute("Hash").value();
                    if (*hash) {
                        SecureBytes want;
                        Hash256 got = crypto::sha256(key.data(), key.size());
                        if (!crypto::hex_decode(hash, want) || want.size() != 4 || !crypto::equal(want.data(), got.data(), 4))
                            return fail(Status::InvalidKeyFile, "the key file checksum is wrong");
                    }
                } else if (version.rfind("1.", 0) == 0) {
                    if (!crypto::base64_decode(data.child_value(), key) || key.size() != 32)
                        return fail(Status::InvalidKeyFile, "the key file data is invalid");
                } else {
                    return fail(Status::InvalidKeyFile, "unsupported key file version");
                }
                out = std::move(key);
                return {};
            }
        }
    }
    if (contents.size() == 32) {
        out.assign(contents.begin(), contents.end());
        return {};
    }
    if (contents.size() == 64) {
        SecureBytes key;
        const std::string_view s(reinterpret_cast<const char*>(contents.data()), 64);
        if (crypto::hex_decode(s, key) && key.size() == 32) {
            out = std::move(key);
            return {};
        }
    }
    Hash256 h = crypto::sha256(contents.data(), contents.size());
    out.assign(h.begin(), h.end());
    secure_wipe(h.data(), h.size());
    return {};
}

Result open(const Bytes& file, const Credentials& credentials, Database& db) {
    db.wipe();
    if (file.size() > kMaxFile) return fail(Status::Io, "the database file is too large");
    Header h;
    Result r = parse_header(file, h);
    if (!r.ok()) return r;
    const bool try_both = credentials.password.empty() && !credentials.key_file.empty();
    const bool with_password = credentials.use_password || credentials.key_file.empty();
    r = open_with(file, h, credentials, try_both ? false : with_password, db);
    if (try_both && r.status == Status::WrongKey) {
        db.wipe();
        r = open_with(file, h, credentials, true, db);
    }
    return r;
}

const char* describe(Status s) {
    switch (s) {
        case Status::Ok: return "OK";
        case Status::Io: return "could not read the file";
        case Status::NotKdbx: return "not a KeePass database";
        case Status::Kdb1: return "KeePass 1.x (.kdb) files are not supported";
        case Status::UnsupportedVersion: return "unsupported KDBX version";
        case Status::UnsupportedCipher: return "unsupported cipher";
        case Status::UnsupportedKdf: return "unsupported key derivation function";
        case Status::InvalidKeyFile: return "invalid key file";
        case Status::WrongKey: return "wrong password or key file";
        case Status::Corrupt: return "the database is damaged";
        case Status::KdfFailed: return "key derivation failed";
    }
    return "error";
}

}  // namespace kdbx

namespace kdbx {

std::string time_text(uint32_t major, std::time_t t) {
    if (major >= 4) {
        const int64_t secs = static_cast<int64_t>(t) + 62135596800LL;
        uint8_t b[8];
        put_u64(b, static_cast<uint64_t>(secs));
        return crypto::base64_encode(b, 8);
    }
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::string uuid_b64(const std::string& hex) {
    SecureBytes raw;
    if (!crypto::hex_decode(hex, raw) || raw.size() != 16) return {};
    return crypto::base64_encode(raw.data(), raw.size());
}

std::string new_uuid_b64() {
    uint8_t raw[16];
    crypto::random_bytes(raw, 16);
    raw[6] = static_cast<uint8_t>((raw[6] & 0x0F) | 0x40);  // RFC 4122 version 4, as KeePass does
    raw[8] = static_cast<uint8_t>((raw[8] & 0x3F) | 0x80);
    return crypto::base64_encode(raw, 16);
}

void set_text(pugi::xml_node node, const std::string& text) {
    for (pugi::xml_node c = node.first_child(); c;) {
        pugi::xml_node next = c.next_sibling();
        if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata) node.remove_child(c);
        c = next;
    }
    if (!text.empty()) node.append_child(pugi::node_pcdata).set_value(text.c_str());
}

pugi::xml_node set_child(pugi::xml_node parent, const char* name, const std::string& text) {
    pugi::xml_node n = parent.child(name);
    if (!n) n = parent.append_child(name);
    set_text(n, text);
    return n;
}

void set_times(pugi::xml_node times, uint32_t major, std::time_t now) {
    const std::string t = time_text(major, now);
    set_child(times, "CreationTime", t);
    set_child(times, "LastModificationTime", t);
    set_child(times, "LastAccessTime", t);
    set_child(times, "ExpiryTime", t);
    set_child(times, "Expires", "False");
    set_child(times, "UsageCount", "0");
    set_child(times, "LocationChanged", t);
}

Result save(const Database& db, Bytes& out) {
    if (!db.state) return fail(Status::Io, "the database is not open");
    const SaveState& st = *db.state;
    Result r = st.major >= 4 ? write_kdbx4(st, out) : write_kdbx3(st, out);
    if (!r.ok()) return r;

    // Read the result back with the same key and compare.
    auto bad = [&](const std::string& why) {
        wipe_vector(out);
        return fail(Status::Io, "save check failed (" + why + "); the file was not written");
    };
    Header h;
    r = parse_header(out, h);
    if (!r.ok()) return bad(r.message);
    Hash256 t{};
    std::memcpy(t.data(), st.transformed_key.data(), 32);
    Database check;
    r = open_transformed(out, h, t, check);
    secure_wipe(t.data(), t.size());
    if (!r.ok()) return bad(r.message);
    SecureBytes a, b;
    canonical_xml(st.doc, a);
    canonical_xml(check.state->doc, b);
    if (a != b) {
        return bad("content differs");
    }
    if (!same_binaries(st.binaries, check.state->binaries)) return bad("attachments differ");
    return {};
}

Result key_template(const Database& db, NewKey& out) {
    if (!db.state) return fail(Status::Io, "the database is not open");
    const SaveState& st = *db.state;
    out = NewKey{};
    out.major = st.major;
    if (st.major >= 4) {
        std::map<std::string, Variant> vars;
        if (!parse_variant_dictionary(st.kdf_params.data(), st.kdf_params.size(), vars))
            return fail(Status::Corrupt, "bad key derivation parameters");
        auto it = vars.find("S");
        const std::size_t n = it != vars.end() && !it->second.data.empty() ? it->second.data.size() : 32;
        Bytes salt(n);
        if (!crypto::random_bytes(salt.data(), n)) return fail(Status::Io, "random number generator failed");
        vars["S"] = make_variant(0x42, salt.data(), n);
        serialize_variant_dictionary(vars, out.kdf_params);
    } else {
        out.transform_seed.resize(32);
        if (!crypto::random_bytes(out.transform_seed.data(), 32)) return fail(Status::Io, "random number generator failed");
        out.transform_rounds = st.transform_rounds;
    }
    return {};
}

Result default_key_template(NewKey& out, uint64_t memory_kib, uint32_t parallelism, uint64_t iterations) {
    out = NewKey{};
    out.major = 4;
    std::map<std::string, Variant> vars;
    vars["$UUID"] = make_variant(0x42, kKdfArgon2id, 16);
    Bytes salt(32);
    if (!crypto::random_bytes(salt.data(), 32)) return fail(Status::Io, "random number generator failed");
    vars["S"] = make_variant(0x42, salt.data(), 32);
    vars["P"] = u32_variant(parallelism);
    vars["M"] = u64_variant(memory_kib * 1024);
    vars["I"] = u64_variant(iterations);
    vars["V"] = u32_variant(0x13);
    serialize_variant_dictionary(vars, out.kdf_params);
    return {};
}

Result derive_key(NewKey& key, const Credentials& c) {
    Header h;
    Result r = header_for_key(key, h);
    if (!r.ok()) return r;
    Hash256 composite{}, transformed{};
    r = composite_key(c, c.use_password || c.key_file.empty(), composite);
    if (!r.ok()) return r;
    r = transform_key(h, composite, transformed);
    secure_wipe(composite.data(), composite.size());
    if (!r.ok()) return r;
    key.transformed.assign(transformed.begin(), transformed.end());
    secure_wipe(transformed.data(), transformed.size());
    return {};
}

Result apply_key(Database& db, NewKey& key) {
    if (!db.state) return fail(Status::Io, "the database is not open");
    SaveState& st = *db.state;
    if (key.transformed.size() != 32) return fail(Status::Io, "the new key has not been derived");
    if (key.major != st.major) return fail(Status::UnsupportedVersion, "key format does not match the database");
    if (st.major >= 4) st.kdf_params = key.kdf_params;
    else st.transform_seed = key.transform_seed;
    st.transformed_key.assign(key.transformed.begin(), key.transformed.end());
    wipe_vector(key.transformed);
    pugi::xml_node meta = st.doc.child("KeePassFile").child("Meta");
    set_child(meta, "MasterKeyChanged", time_text(st.major, std::time(nullptr)));
    return {};
}

Result create(Database& db, const std::string& name, NewKey& key) {
    if (key.major < 4 || key.transformed.size() != 32) return fail(Status::Io, "the new key has not been derived");
    install_wiping_xml_allocator();
    db.wipe();
    auto st = std::make_unique<SaveState>();
    if (!st->doc.load_string(kNewDatabaseXml, kParseFlags)) return fail(Status::Corrupt, "template error");
    const std::time_t now = std::time(nullptr);
    const std::string t = time_text(4, now);
    pugi::xml_node meta = st->doc.child("KeePassFile").child("Meta");
    set_text(meta.child("DatabaseName"), name);
    for (const char* n : {"DatabaseNameChanged", "DatabaseDescriptionChanged", "DefaultUserNameChanged",
                          "MasterKeyChanged", "RecycleBinChanged", "EntryTemplatesGroupChanged", "SettingsChanged"})
        meta.child(n).text().set(t.c_str());
    pugi::xml_node root = st->doc.child("KeePassFile").child("Root").child("Group");
    const std::string id = new_uuid_b64();
    root.child("UUID").text().set(id.c_str());
    set_text(root.child("Name"), name);
    set_times(root.child("Times"), 4, now);
    st->major = 4;
    st->minor = 0;
    std::memcpy(st->cipher_uuid, kCipherAes256, 16);
    st->compression = 1;
    st->kdf_params = key.kdf_params;
    st->transformed_key.assign(key.transformed.begin(), key.transformed.end());
    wipe_vector(key.transformed);
    db.state = std::move(st);
    Result r = rebuild_tree(db);
    if (!r.ok()) return r;
    db.version_major = 4;
    db.version_minor = 0;
    db.cipher = "AES-256";
    db.kdf = "Argon2id";
    db.generator = "KeeZero";
    return {};
}

uint64_t argon2_iterations_for(uint64_t memory_kib, uint32_t parallelism, unsigned target_ms) {
    Hash256 pw{}, out{};
    Bytes salt(32, 7);
    const auto start = std::chrono::steady_clock::now();
    const std::string err = crypto::argon2(crypto::Argon2Type::ID, 0x13, pw, salt, parallelism, memory_kib, 1, {}, {}, out);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    if (!err.empty() || ms <= 0) return 2;
    const uint64_t it = static_cast<uint64_t>(target_ms) / static_cast<uint64_t>(ms);
    return std::clamp<uint64_t>(it, 2, 1000);
}

}  // namespace kdbx
