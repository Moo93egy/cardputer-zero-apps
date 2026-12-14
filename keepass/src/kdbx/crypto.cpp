// SPDX-License-Identifier: MIT
#include "crypto.h"

#include <argon2.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <cstring>
#include <thread>

namespace kdbx {

void secure_wipe(void* data, std::size_t size) {
    if (data && size) OPENSSL_cleanse(data, size);
}

namespace crypto {
namespace {

struct MdCtx {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    ~MdCtx() { EVP_MD_CTX_free(ctx); }
};

struct CipherCtx {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    ~CipherCtx() { EVP_CIPHER_CTX_free(ctx); }
};

template <std::size_t N>
std::array<uint8_t, N> digest(const EVP_MD* md, std::initializer_list<std::pair<const void*, std::size_t>> parts) {
    std::array<uint8_t, N> out{};
    MdCtx c;
    unsigned int len = 0;
    if (!c.ctx || EVP_DigestInit_ex(c.ctx, md, nullptr) != 1) return out;
    for (const auto& p : parts) EVP_DigestUpdate(c.ctx, p.first, p.second);
    EVP_DigestFinal_ex(c.ctx, out.data(), &len);
    return out;
}

const EVP_MD* md_for(HmacAlgo algo) {
    switch (algo) {
        case HmacAlgo::Sha1: return EVP_sha1();
        case HmacAlgo::Sha256: return EVP_sha256();
        case HmacAlgo::Sha512: return EVP_sha512();
    }
    return EVP_sha1();
}

class EvpStream : public KeyStream {
public:
    EvpStream(const uint8_t key[32], const uint8_t nonce[12]) {
        uint8_t iv[16] = {0, 0, 0, 0};  // 32-bit little-endian block counter = 0, then the nonce
        std::memcpy(iv + 4, nonce, 12);
        ok_ = ctx_.ctx && EVP_EncryptInit_ex(ctx_.ctx, EVP_chacha20(), nullptr, key, iv) == 1;
    }
    bool apply(uint8_t* data, std::size_t size) override {
        if (!ok_) return false;
        while (size > 0) {
            const int chunk = static_cast<int>(size > (1u << 20) ? (1u << 20) : size);
            int outl = 0;
            if (EVP_EncryptUpdate(ctx_.ctx, data, &outl, data, chunk) != 1 || outl != chunk) return false;
            data += chunk;
            size -= static_cast<std::size_t>(chunk);
        }
        return true;
    }

private:
    CipherCtx ctx_;
    bool ok_ = false;
};

inline uint32_t rotl(uint32_t v, int c) { return (v << c) | (v >> (32 - c)); }
inline uint32_t load32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

class Salsa20 : public KeyStream {
public:
    Salsa20(const uint8_t key[32], const uint8_t nonce[8]) {
        static const uint32_t sigma[4] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
        state_[0] = sigma[0];
        for (int i = 0; i < 4; ++i) state_[1 + i] = load32(key + 4 * i);
        state_[5] = sigma[1];
        state_[6] = load32(nonce);
        state_[7] = load32(nonce + 4);
        state_[8] = 0;
        state_[9] = 0;
        state_[10] = sigma[2];
        for (int i = 0; i < 4; ++i) state_[11 + i] = load32(key + 16 + 4 * i);
        state_[15] = sigma[3];
    }
    ~Salsa20() override {
        secure_wipe(state_, sizeof(state_));
        secure_wipe(block_, sizeof(block_));
    }
    bool apply(uint8_t* data, std::size_t size) override {
        for (std::size_t i = 0; i < size; ++i) {
            if (pos_ == 64) next_block();
            data[i] ^= block_[pos_++];
        }
        return true;
    }

private:
    void next_block() {
        uint32_t x[16];
        std::memcpy(x, state_, sizeof(x));
        for (int i = 0; i < 10; ++i) {
            x[4] ^= rotl(x[0] + x[12], 7);   x[8] ^= rotl(x[4] + x[0], 9);
            x[12] ^= rotl(x[8] + x[4], 13);  x[0] ^= rotl(x[12] + x[8], 18);
            x[9] ^= rotl(x[5] + x[1], 7);    x[13] ^= rotl(x[9] + x[5], 9);
            x[1] ^= rotl(x[13] + x[9], 13);  x[5] ^= rotl(x[1] + x[13], 18);
            x[14] ^= rotl(x[10] + x[6], 7);  x[2] ^= rotl(x[14] + x[10], 9);
            x[6] ^= rotl(x[2] + x[14], 13);  x[10] ^= rotl(x[6] + x[2], 18);
            x[3] ^= rotl(x[15] + x[11], 7);  x[7] ^= rotl(x[3] + x[15], 9);
            x[11] ^= rotl(x[7] + x[3], 13);  x[15] ^= rotl(x[11] + x[7], 18);
            x[1] ^= rotl(x[0] + x[3], 7);    x[2] ^= rotl(x[1] + x[0], 9);
            x[3] ^= rotl(x[2] + x[1], 13);   x[0] ^= rotl(x[3] + x[2], 18);
            x[6] ^= rotl(x[5] + x[4], 7);    x[7] ^= rotl(x[6] + x[5], 9);
            x[4] ^= rotl(x[7] + x[6], 13);   x[5] ^= rotl(x[4] + x[7], 18);
            x[11] ^= rotl(x[10] + x[9], 7);  x[8] ^= rotl(x[11] + x[10], 9);
            x[9] ^= rotl(x[8] + x[11], 13);  x[10] ^= rotl(x[9] + x[8], 18);
            x[12] ^= rotl(x[15] + x[14], 7); x[13] ^= rotl(x[12] + x[15], 9);
            x[14] ^= rotl(x[13] + x[12], 13); x[15] ^= rotl(x[14] + x[13], 18);
        }
        for (int i = 0; i < 16; ++i) {
            const uint32_t v = x[i] + state_[i];
            block_[4 * i] = uint8_t(v);
            block_[4 * i + 1] = uint8_t(v >> 8);
            block_[4 * i + 2] = uint8_t(v >> 16);
            block_[4 * i + 3] = uint8_t(v >> 24);
        }
        secure_wipe(x, sizeof(x));
        if (++state_[8] == 0) ++state_[9];
        pos_ = 0;
    }

    uint32_t state_[16];
    uint8_t block_[64] = {};
    std::size_t pos_ = 64;
};

int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool is_space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

}  // namespace

Hash256 sha256(const void* data, std::size_t size) { return digest<32>(EVP_sha256(), {{data, size}}); }
Hash256 sha256(std::initializer_list<std::pair<const void*, std::size_t>> parts) {
    return digest<32>(EVP_sha256(), parts);
}
Hash512 sha512(std::initializer_list<std::pair<const void*, std::size_t>> parts) {
    return digest<64>(EVP_sha512(), parts);
}

Hash256 hmac_sha256(const uint8_t* key, std::size_t key_size,
                    std::initializer_list<std::pair<const void*, std::size_t>> parts) {
    Hash256 out{};
    EVP_MAC* mac = EVP_MAC_fetch(nullptr, "HMAC", nullptr);
    EVP_MAC_CTX* ctx = mac ? EVP_MAC_CTX_new(mac) : nullptr;
    if (ctx) {
        char digest_name[] = "SHA256";
        OSSL_PARAM params[] = {OSSL_PARAM_construct_utf8_string("digest", digest_name, 0), OSSL_PARAM_construct_end()};
        std::size_t len = 0;
        if (EVP_MAC_init(ctx, key, key_size, params) == 1) {
            for (const auto& p : parts) EVP_MAC_update(ctx, static_cast<const unsigned char*>(p.first), p.second);
            EVP_MAC_final(ctx, out.data(), &len, out.size());
        }
    }
    EVP_MAC_CTX_free(ctx);
    EVP_MAC_free(mac);
    return out;
}

Bytes hmac(HmacAlgo algo, const uint8_t* key, std::size_t key_size, const uint8_t* data, std::size_t size) {
    Bytes out(EVP_MAX_MD_SIZE);
    unsigned int len = 0;
    if (!HMAC(md_for(algo), key, static_cast<int>(key_size), data, size, out.data(), &len)) return {};
    out.resize(len);
    return out;
}

bool equal(const uint8_t* a, const uint8_t* b, std::size_t size) { return CRYPTO_memcmp(a, b, size) == 0; }

bool aes_kdf(const Hash256& key, const uint8_t seed[32], uint64_t rounds, Hash256& out) {
    CipherCtx c;
    if (!c.ctx || EVP_EncryptInit_ex(c.ctx, EVP_aes_256_ecb(), nullptr, seed, nullptr) != 1) return false;
    EVP_CIPHER_CTX_set_padding(c.ctx, 0);
    uint8_t buf[32];
    std::memcpy(buf, key.data(), 32);
    for (uint64_t i = 0; i < rounds; ++i) {
        int outl = 0;
        if (EVP_EncryptUpdate(c.ctx, buf, &outl, buf, 32) != 1 || outl != 32) {
            secure_wipe(buf, sizeof(buf));
            return false;
        }
    }
    out = sha256(buf, sizeof(buf));
    secure_wipe(buf, sizeof(buf));
    return true;
}

std::string argon2(Argon2Type type, uint32_t version, const Hash256& password, const Bytes& salt,
                   uint32_t parallelism, uint64_t memory_kib, uint64_t iterations, const Bytes& secret,
                   const Bytes& assoc, Hash256& out) {
    if (version != ARGON2_VERSION_10 && version != ARGON2_VERSION_13) return "unsupported Argon2 version";
    if (iterations == 0 || iterations > 0xFFFFFFFFu) return "invalid Argon2 iterations";
    if (memory_kib > 0xFFFFFFFFu) return "Argon2 memory setting is too large";
    if (parallelism == 0 || parallelism > 0xFFFFFFu) return "invalid Argon2 parallelism";

    // Work on a copy so the library can never touch the caller's key.
    Hash256 pwd = password;
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 1;
    argon2_context ctx{};
    ctx.out = out.data();
    ctx.outlen = static_cast<uint32_t>(out.size());
    ctx.pwd = pwd.data();
    ctx.pwdlen = static_cast<uint32_t>(pwd.size());
    ctx.salt = const_cast<uint8_t*>(salt.data());
    ctx.saltlen = static_cast<uint32_t>(salt.size());
    ctx.ad = assoc.empty() ? nullptr : const_cast<uint8_t*>(assoc.data());
    ctx.adlen = static_cast<uint32_t>(assoc.size());
    ctx.t_cost = static_cast<uint32_t>(iterations);
    ctx.m_cost = static_cast<uint32_t>(memory_kib);
    ctx.lanes = parallelism;
    ctx.threads = parallelism < hw ? parallelism : hw;
    ctx.version = version;
    ctx.flags = ARGON2_FLAG_CLEAR_PASSWORD | ARGON2_FLAG_CLEAR_SECRET;
    // The secret is cleared by the library, so pass a copy.
    Bytes secret_copy = secret;
    ctx.secret = secret_copy.empty() ? nullptr : secret_copy.data();
    ctx.secretlen = static_cast<uint32_t>(secret_copy.size());

    const int rc = argon2_ctx(&ctx, type == Argon2Type::D ? Argon2_d : Argon2_id);
    secure_wipe(pwd.data(), pwd.size());
    wipe_vector(secret_copy);
    if (rc != ARGON2_OK) {
        if (rc == ARGON2_MEMORY_ALLOCATION_ERROR)
            return "not enough memory for the key derivation (" + std::to_string(memory_kib / 1024) + " MiB)";
        return std::string("Argon2 failed: ") + argon2_error_message(rc);
    }
    return {};
}

bool aes256_cbc_decrypt(const uint8_t key[32], const uint8_t iv[16], const uint8_t* in, std::size_t size,
                        SecureBytes& out) {
    if (size == 0 || size % 16 != 0) return false;
    CipherCtx c;
    if (!c.ctx || EVP_DecryptInit_ex(c.ctx, EVP_aes_256_cbc(), nullptr, key, iv) != 1) return false;
    out.assign(size + 16, 0);
    std::size_t written = 0;
    std::size_t consumed = 0;
    while (consumed < size) {
        const int chunk = static_cast<int>(size - consumed > (1u << 20) ? (1u << 20) : size - consumed);
        int outl = 0;
        if (EVP_DecryptUpdate(c.ctx, out.data() + written, &outl, in + consumed, chunk) != 1) return false;
        written += static_cast<std::size_t>(outl);
        consumed += static_cast<std::size_t>(chunk);
    }
    int finl = 0;
    if (EVP_DecryptFinal_ex(c.ctx, out.data() + written, &finl) != 1) return false;
    written += static_cast<std::size_t>(finl);
    out.resize(written);
    return true;
}

bool aes256_cbc_encrypt(const uint8_t key[32], const uint8_t iv[16], const uint8_t* in, std::size_t size,
                        SecureBytes& out) {
    CipherCtx c;
    if (!c.ctx || EVP_EncryptInit_ex(c.ctx, EVP_aes_256_cbc(), nullptr, key, iv) != 1) return false;
    out.assign(size + 32, 0);
    std::size_t written = 0;
    std::size_t consumed = 0;
    while (consumed < size) {
        const int chunk = static_cast<int>(size - consumed > (1u << 20) ? (1u << 20) : size - consumed);
        int outl = 0;
        if (EVP_EncryptUpdate(c.ctx, out.data() + written, &outl, in + consumed, chunk) != 1) return false;
        written += static_cast<std::size_t>(outl);
        consumed += static_cast<std::size_t>(chunk);
    }
    int finl = 0;
    if (EVP_EncryptFinal_ex(c.ctx, out.data() + written, &finl) != 1) return false;
    written += static_cast<std::size_t>(finl);
    out.resize(written);
    return true;
}

bool random_bytes(uint8_t* out, std::size_t size) {
    while (size > 0) {
        const int chunk = static_cast<int>(size > (1u << 20) ? (1u << 20) : size);
        if (RAND_bytes(out, chunk) != 1) return false;
        out += chunk;
        size -= static_cast<std::size_t>(chunk);
    }
    return true;
}

std::unique_ptr<KeyStream> make_chacha20(const uint8_t key[32], const uint8_t nonce[12]) {
    return std::make_unique<EvpStream>(key, nonce);
}

std::unique_ptr<KeyStream> make_salsa20(const uint8_t key[32], const uint8_t nonce[8]) {
    return std::make_unique<Salsa20>(key, nonce);
}

bool base64_decode(std::string_view in, SecureBytes& out) {
    out.clear();
    out.reserve(in.size() * 3 / 4 + 3);
    uint32_t acc = 0;
    int bits = 0;
    bool padding = false;
    for (char c : in) {
        if (is_space(c)) continue;
        if (c == '=') {
            padding = true;
            continue;
        }
        if (padding) return false;
        const int v = b64_value(c);
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    acc = 0;
    return true;
}

std::string base64_encode(const uint8_t* data, std::size_t size) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < size; i += 3) {
        const uint32_t v = uint32_t(data[i]) << 16 | uint32_t(data[i + 1]) << 8 | data[i + 2];
        out += t[v >> 18];
        out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63];
        out += t[v & 63];
    }
    if (i + 1 == size) {
        const uint32_t v = uint32_t(data[i]) << 16;
        out += t[v >> 18];
        out += t[(v >> 12) & 63];
        out += "==";
    } else if (i + 2 == size) {
        const uint32_t v = uint32_t(data[i]) << 16 | uint32_t(data[i + 1]) << 8;
        out += t[v >> 18];
        out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

std::string hex_encode(const uint8_t* data, std::size_t size) {
    static const char* hex = "0123456789abcdef";
    std::string s;
    s.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        s.push_back(hex[data[i] >> 4]);
        s.push_back(hex[data[i] & 15]);
    }
    return s;
}

std::string base32_encode(const uint8_t* data, std::size_t size) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (std::size_t i = 0; i < size; ++i) {
        acc = (acc << 8) | data[i];
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out.push_back(t[(acc >> bits) & 31]);
        }
    }
    if (bits > 0) out.push_back(t[(acc << (5 - bits)) & 31]);
    return out;
}

bool hex_decode(std::string_view in, SecureBytes& out) {
    out.clear();
    int hi = -1;
    for (char c : in) {
        if (is_space(c)) continue;
        const int v = hex_value(c);
        if (v < 0) return false;
        if (hi < 0) {
            hi = v;
        } else {
            out.push_back(static_cast<uint8_t>((hi << 4) | v));
            hi = -1;
        }
    }
    return hi < 0;
}

bool base32_decode(std::string_view in, SecureBytes& out) {
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        if (is_space(c) || c == '=' || c == '-') continue;
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a';
        else if (c >= '2' && c <= '7') v = c - '2' + 26;
        else return false;
        acc = (acc << 5) | static_cast<uint32_t>(v);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    acc = 0;
    return !out.empty();
}

}  // namespace crypto
}  // namespace kdbx
