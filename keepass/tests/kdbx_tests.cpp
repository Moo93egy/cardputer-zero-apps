// SPDX-License-Identifier: MIT
// Tests for the KDBX reader. data/demo.kdbx, keyfile.kdbx and keyonly.kdbx (KDBX 3.1)
// were made with KeePassXC 2.7 (keepassxc-cli import) from data/sample.xml; demo4.kdbx
// (KDBX 4, Argon2d) is a copy written by pykeepass. Password: "cardputer". Set KDBX_EXTRA_DIR to a folder of
// more databases (e.g. pykeepass's tests/) to run the extra format checks.
#include "edit.h"
#include "generator.h"
#include "kdbx.h"
#include "totp.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                             \
    do {                                                                        \
        ++checks;                                                               \
        if (!(cond)) {                                                          \
            ++failures;                                                         \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                       \
    } while (0)

static kdbx::Bytes read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return kdbx::Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static kdbx::SecureBytes read_secure(const std::string& path) {
    kdbx::Bytes b = read_file(path);
    return kdbx::SecureBytes(b.begin(), b.end());
}

static const kdbx::Entry* find_title(const kdbx::Group& g, const std::string& title) {
    for (const auto& e : g.entries)
        if (e->title == title) return e.get();
    for (const auto& sub : g.groups)
        if (const kdbx::Entry* e = find_title(*sub, title)) return e;
    return nullptr;
}

static kdbx::Result open_db(const std::string& file, const std::string& pw, const std::string& key, kdbx::Database& db,
                            bool use_password = true) {
    kdbx::Credentials c;
    c.password = pw;
    c.use_password = use_password;
    if (!key.empty()) c.key_file = read_secure(key);
    return kdbx::open(read_file(file), c, db);
}

static void check_sample(const kdbx::Database& db, bool kdbx4 = false) {
    CHECK(db.name == "Demo Vault");
    CHECK(db.version_major == (kdbx4 ? 4u : 3u));
    CHECK(db.root && db.root->groups.size() == 6);
    CHECK(db.entry_count() == 10);
    const kdbx::Entry* mail = find_title(*db.root, "Fastmail");
    CHECK(mail != nullptr);
    if (mail) {
        CHECK(mail->username == "alex@example.org");
        CHECK(mail->password == "tr0ub4dor&3-horse");
        CHECK(mail->url == "https://app.fastmail.example");
        CHECK(mail->notes == "Recovery codes are in the safe.");
        CHECK(mail->tags.size() == 2);
        CHECK(mail->parent && mail->parent->name == "Email");
        kdbx::totp::Settings s;
        CHECK(kdbx::totp::from_entry(*mail, s));
        CHECK(s.digits == 6 && s.period == 30 && s.issuer == "Fastmail");
        // JBSWY3DPEHPK3PXP = "Hello!\xDE\xAD\xBE\xEF"; reference value from oathtool.
        CHECK(kdbx::totp::code(s, 1700000000) == "324550");
    }
    const kdbx::Entry* alias = find_title(*db.root, "GitHub (alias)");
    if (!kdbx4) {  // the KDBX 4 copy has new UUIDs, so its references dangle
        CHECK(alias && db.resolve(alias->password) == "g1thub-Example-Pass!");
        CHECK(alias && db.resolve(alias->username) == "alex-dev");
    } else {
        CHECK(alias && db.resolve(alias->password) == alias->password);
    }
    const kdbx::Entry* bank = find_title(*db.root, "Example Bank");
    CHECK(bank != nullptr);
    if (bank) {
        kdbx::totp::Settings s;
        CHECK(kdbx::totp::from_entry(*bank, s));
        CHECK(s.digits == 8);
        CHECK(bank->expires && !bank->expired(1700000000));
    }
    const kdbx::Entry* old = find_title(*db.root, "Old VPN");
    CHECK(old && old->expired(1800000000));
    const kdbx::Entry* steam = find_title(*db.root, "Steam");
    if (steam) {
        kdbx::totp::Settings s;
        CHECK(kdbx::totp::from_entry(*steam, s));
        CHECK(s.steam && kdbx::totp::code(s, 1700000000).size() == 5);
    }
    if (!kdbx4) {
        bool found_bin = false;
        for (const auto& g : db.root->groups)
            if (g->is_recycle_bin) found_bin = g->name == "Recycle Bin";
        CHECK(found_bin);
    }
}

static void test_totp_rfc6238() {
    // RFC 6238 appendix B, SHA-1, 8 digits.
    kdbx::totp::Settings s;
    const std::string key = "12345678901234567890";
    s.secret.assign(key.begin(), key.end());
    s.digits = 8;
    CHECK(kdbx::totp::code(s, 59) == "94287082");
    CHECK(kdbx::totp::code(s, 1111111109) == "07081804");
    CHECK(kdbx::totp::code(s, 20000000000) == "65353130");
    kdbx::totp::Settings s256;
    const std::string key256 = "12345678901234567890123456789012";
    s256.secret.assign(key256.begin(), key256.end());
    s256.digits = 8;
    s256.algo = kdbx::totp::Settings::Algo::Sha256;
    CHECK(kdbx::totp::code(s256, 59) == "46119246");
    kdbx::totp::Settings s512;
    const std::string key512 = "1234567890123456789012345678901234567890123456789012345678901234";
    s512.secret.assign(key512.begin(), key512.end());
    s512.digits = 8;
    s512.algo = kdbx::totp::Settings::Algo::Sha512;
    CHECK(kdbx::totp::code(s512, 59) == "90693936");
    CHECK(kdbx::totp::remaining(s, 59) == 1);
    kdbx::totp::Settings bad;
    CHECK(!kdbx::totp::parse_uri("otpauth://hotp/x?secret=JBSWY3DPEHPK3PXP", bad));
}

static void test_key_files() {
    kdbx::SecureBytes out;
    kdbx::SecureBytes raw32(32, 0x41);
    CHECK(kdbx::key_file_component(raw32, out).ok() && out == raw32);
    const std::string hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    kdbx::SecureBytes hexfile(hex.begin(), hex.end());
    CHECK(kdbx::key_file_component(hexfile, out).ok() && out.size() == 32 && out[31] == 0x1f);
    const std::string bad_xml = "<?xml version=\"1.0\"?><KeyFile><Meta><Version>2.0</Version></Meta><Key><Data Hash=\"00000000\">"
                                "7E72F0A3 F95937FE 9A4A9B18 6647199C 54EAA934 B4B98ACE 396FD847 3F5B40BC</Data></Key></KeyFile>";
    kdbx::SecureBytes badfile(bad_xml.begin(), bad_xml.end());
    CHECK(kdbx::key_file_component(badfile, out).status == kdbx::Status::InvalidKeyFile);
}

static void test_sample_databases() {
    const std::string dir = TEST_DATA_DIR;
    {
        kdbx::Database db;
        kdbx::Result r = open_db(dir + "/demo.kdbx", "cardputer", "", db);
        if (!r.ok()) std::fprintf(stderr, "demo.kdbx: %s\n", r.message.c_str());
        CHECK(r.ok());
        if (r.ok()) check_sample(db);
        CHECK(db.kdf == "AES-KDF");
        db.wipe();
        CHECK(db.root == nullptr);
    }
    {
        kdbx::Database db;
        kdbx::Result r = open_db(dir + "/demo4.kdbx", "cardputer", "", db);
        if (!r.ok()) std::fprintf(stderr, "demo4.kdbx: %s\n", r.message.c_str());
        CHECK(r.ok());
        if (r.ok()) check_sample(db, true);
        CHECK(db.kdf == "Argon2d");
        kdbx::Database bad;
        CHECK(open_db(dir + "/demo4.kdbx", "Cardputer", "", bad).status == kdbx::Status::WrongKey);
        // Damage one payload byte of the KDBX 4 file: the block HMAC must catch it.
        kdbx::Bytes file = read_file(dir + "/demo4.kdbx");
        file[file.size() - 60] ^= 0x80;
        kdbx::Credentials c;
        c.password = "cardputer";
        kdbx::Database db3;
        CHECK(kdbx::open(file, c, db3).status == kdbx::Status::Corrupt);
    }
    {
        kdbx::Database db;
        kdbx::Result r = open_db(dir + "/demo.kdbx", "wrong", "", db);
        CHECK(r.status == kdbx::Status::WrongKey);
        CHECK(db.root == nullptr);
    }
    {
        kdbx::Database db;
        kdbx::Result r = open_db(dir + "/keyfile.kdbx", "cardputer", dir + "/demo.keyx", db);
        CHECK(r.ok());
        if (r.ok()) check_sample(db);
        kdbx::Database db2;
        CHECK(open_db(dir + "/keyfile.kdbx", "cardputer", "", db2).status == kdbx::Status::WrongKey);
    }
    {
        kdbx::Database db;
        kdbx::Result r = open_db(dir + "/keyonly.kdbx", "", dir + "/demo.keyx", db);
        if (!r.ok()) std::fprintf(stderr, "keyonly.kdbx: %s\n", r.message.c_str());
        CHECK(r.ok());
    }
    {
        // Flip one byte in the encrypted payload: must be reported as damaged, never parsed.
        kdbx::Bytes file = read_file(dir + "/demo.kdbx");
        file[file.size() - 40] ^= 0x01;
        kdbx::Credentials c;
        c.password = "cardputer";
        kdbx::Database db;
        CHECK(kdbx::open(file, c, db).status == kdbx::Status::Corrupt);
        kdbx::Bytes junk = {'n', 'o', 't', ' ', 'a', ' ', 'd', 'b', 0, 0, 0, 0, 0};
        CHECK(kdbx::open(junk, c, db).status == kdbx::Status::NotKdbx);
        kdbx::Bytes truncated(file.begin(), file.begin() + 100);
        kdbx::Result tr = kdbx::open(truncated, c, db);
        CHECK(!tr.ok());
    }
}

// Optional: pykeepass test databases (KDBX 3.1, ChaCha20, AES-KDF, Argon2id, hex/keyx key files).
static void test_extra(const std::string& dir) {
    struct Case { const char* file; const char* pw; const char* key; kdbx::Status want; };
    const Case cases[] = {
        {"test3.kdbx", "password", "test3.key", kdbx::Status::Ok},
        {"test4.kdbx", "password", "test4.key", kdbx::Status::Ok},
        {"test4_aes.kdbx", "password", "test4.key", kdbx::Status::Ok},
        {"test4_aeskdf.kdbx", "password", "test4.key", kdbx::Status::Ok},
        {"test4_chacha20.kdbx", "password", "test4.key", kdbx::Status::Ok},
        {"test4_hex.kdbx", "password", "test4_hex.key", kdbx::Status::Ok},
        {"test4_argon2id.kdbx", "password", nullptr, kdbx::Status::Ok},
        {"test4_aes_uncompressed.kdbx", "password", nullptr, kdbx::Status::Ok},
        {"test4_chacha20_uncompressed.kdbx", "password", nullptr, kdbx::Status::Ok},
        {"test4_keyx.kdbx", "", "test4_keyx.keyx", kdbx::Status::Ok},
        {"test4_blankpass.kdbx", "", "test4.key", kdbx::Status::Ok},
        {"test4_twofish.kdbx", "password", "test4.key", kdbx::Status::UnsupportedCipher},
        {"test3.kdbx", "nope", "test3.key", kdbx::Status::WrongKey},
    };
    for (const Case& c : cases) {
        const std::string path = dir + "/" + c.file;
        if (read_file(path).empty()) continue;
        kdbx::Database db;
        kdbx::Result r = open_db(path, c.pw, c.key ? dir + "/" + c.key : "", db);
        if (r.status != c.want) {
            // keyx case: some versions use a password as well
            if (std::string(c.file) == "test4_keyx.kdbx") r = open_db(path, "password", dir + "/" + c.key, db);
        }
        std::fprintf(stderr, "  %-34s %-28s entries=%zu %s %s\n", c.file, r.ok() ? "ok" : r.message.c_str(),
                     db.entry_count(), db.cipher.c_str(), db.kdf.c_str());
        CHECK(r.status == c.want);
    }
}

static void write_out(const std::string& name, const kdbx::Bytes& data) {
    const char* dir = std::getenv("KDBX_OUT_DIR");
    if (!dir) return;
    std::ofstream f(std::string(dir) + "/" + name, std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

// Save -> reopen with the original credentials -> same content, for every sample format.
static void test_save_roundtrip() {
    const std::string dir = TEST_DATA_DIR;
    struct Case { const char* file; const char* pw; const char* key; bool kdbx4; };
    const Case cases[] = {
        {"demo.kdbx", "cardputer", nullptr, false},
        {"demo4.kdbx", "cardputer", nullptr, true},
        {"keyfile.kdbx", "cardputer", "demo.keyx", false},
        {"keyonly.kdbx", "", "demo.keyx", false},
    };
    for (const Case& c : cases) {
        const std::string key = c.key ? dir + "/" + c.key : "";
        kdbx::Database db;
        CHECK(open_db(dir + "/" + c.file, c.pw, key, db).ok());
        kdbx::Bytes out;
        kdbx::Result r = kdbx::save(db, out);
        if (!r.ok()) std::fprintf(stderr, "save %s: %s\n", c.file, r.message.c_str());
        CHECK(r.ok());
        write_out(std::string("roundtrip-") + c.file, out);
        kdbx::Credentials cr;
        cr.password = c.pw;
        if (c.key) cr.key_file = read_secure(key);
        kdbx::Database again;
        r = kdbx::open(out, cr, again);
        if (!r.ok()) std::fprintf(stderr, "reopen %s: %s\n", c.file, r.message.c_str());
        CHECK(r.ok());
        if (r.ok() && std::string(c.file).find("demo") == 0) check_sample(again, c.kdbx4);
        CHECK(again.entry_count() == db.entry_count());
        // A second save of the same data differs (fresh seed and IV) but opens the same way.
        kdbx::Bytes out2;
        CHECK(kdbx::save(again, out2).ok() && out2 != out);
    }
}

static const kdbx::Group* group_named(const kdbx::Group& g, const std::string& name) {
    if (g.name == name) return &g;
    for (const auto& sub : g.groups)
        if (const kdbx::Group* f = group_named(*sub, name)) return f;
    return nullptr;
}

static void test_edit(const char* file, bool kdbx4) {
    const std::string dir = TEST_DATA_DIR;
    kdbx::Database db;
    CHECK(open_db(dir + "/" + file, "cardputer", "", db).ok());
    const std::size_t before = db.entry_count();
    const std::string home = group_named(*db.root, "Home")->uuid;

    // Add an entry with a protected custom field, a 2FA secret and a whitespace-only password.
    kdbx::EntryFields f;
    f.title = "Printer <&> \"office\"";
    f.username = "admin";
    f.password = " ";
    f.url = "http://printer.local";
    f.notes = "line 1\nline 2";
    f.tags = "home, office";
    f.custom.push_back({"PIN", "1234", true});
    f.custom.push_back({"otp", kdbx::otp_uri("jbsw y3dp ehpk 3pxp", "Printer", "admin"), true});
    std::string id;
    CHECK(kdbx::add_entry(db, home, f, &id).ok());
    CHECK(id.size() == 32);
    CHECK(db.entry_count() == before + 1);
    const kdbx::Entry* e = db.find_entry(id);
    CHECK(e && e->password == " " && e->parent && e->parent->name == "Home");
    CHECK(e && e->tags.size() == 2);
    kdbx::totp::Settings ts;
    CHECK(e && kdbx::totp::from_entry(*e, ts) && kdbx::totp::code(ts, 1700000000) == "324550");

    // Edit it: history keeps the old version.
    kdbx::EntryFields g = kdbx::fields_of(*e);
    g.password = "n3w-Pass";
    g.custom.erase(g.custom.begin());  // drop PIN
    CHECK(kdbx::update_entry(db, id, g).ok());
    e = db.find_entry(id);
    CHECK(e && e->password == "n3w-Pass" && e->find("PIN") == nullptr && e->find("otp") != nullptr);

    // Groups.
    std::string gid;
    CHECK(kdbx::add_group(db, db.root->uuid, "Work", &gid).ok());
    CHECK(kdbx::move_entry(db, id, gid).ok());
    e = db.find_entry(id);
    CHECK(e && e->parent && e->parent->name == "Work");
    CHECK(kdbx::rename_group(db, gid, "Job").ok());
    CHECK(kdbx::find_group(db, gid) && kdbx::find_group(db, gid)->name == "Job");

    // Delete: first to the recycle bin, then for good.
    bool permanent = true;
    CHECK(kdbx::delete_entry(db, id, &permanent).ok() && !permanent);
    e = db.find_entry(id);
    CHECK(e && kdbx::in_recycle_bin(e->parent));
    CHECK(kdbx::delete_entry(db, id, &permanent).ok() && permanent);
    CHECK(db.find_entry(id) == nullptr);
    CHECK(kdbx::delete_group(db, gid, &permanent).ok() && !permanent);
    CHECK(kdbx::delete_group(db, db.root->uuid).status != kdbx::Status::Ok);

    // Put a fresh entry back so the saved file has something to check, then save and reopen.
    std::string id2;
    CHECK(kdbx::add_entry(db, home, f, &id2).ok());
    CHECK(kdbx::update_entry(db, id2, f).ok());
    kdbx::Bytes out;
    kdbx::Result r = kdbx::save(db, out);
    if (!r.ok()) std::fprintf(stderr, "save edited %s: %s\n", file, r.message.c_str());
    CHECK(r.ok());
    write_out(std::string("edited-") + file, out);
    kdbx::Credentials c;
    c.password = "cardputer";
    kdbx::Database again;
    r = kdbx::open(out, c, again);
    CHECK(r.ok());
    const kdbx::Entry* back = again.find_entry(id2);
    CHECK(back && back->password == " " && back->title == f.title && back->notes == f.notes);
    CHECK(back && back->find("PIN") && back->find("PIN")->is_protected && back->find("PIN")->value == "1234");
    CHECK(again.version_major == (kdbx4 ? 4u : 3u));
    CHECK(kdbx::empty_recycle_bin(again).ok());
    // demo.kdbx's bin holds "Deleted thing"; demo4's bin UUID dangles, so a new, emptied bin was made.
    CHECK(again.entry_count() == db.entry_count() - (kdbx4 ? 0 : 1));
}

static void test_create_and_rekey() {
    kdbx::NewKey key;
    CHECK(kdbx::default_key_template(key, 1024, 1, 2).ok());
    kdbx::Credentials c;
    c.password = "first";
    CHECK(kdbx::derive_key(key, c).ok());
    kdbx::Database db;
    CHECK(kdbx::create(db, "My Vault", key).ok());
    CHECK(db.root && db.root->name == "My Vault" && db.name == "My Vault");
    kdbx::EntryFields f;
    f.title = "Mail";
    f.password = "m41l";
    CHECK(kdbx::add_entry(db, db.root->uuid, f).ok());
    kdbx::Bytes out;
    kdbx::Result sr = kdbx::save(db, out);
    if (!sr.ok()) std::fprintf(stderr, "save created: %s\n", sr.message.c_str());
    CHECK(sr.ok());
    write_out("created.kdbx", out);
    kdbx::Database again;
    CHECK(kdbx::open(out, c, again).ok() && again.entry_count() == 1 && again.kdf == "Argon2id");

    // Change the master password.
    kdbx::NewKey nk;
    CHECK(kdbx::key_template(again, nk).ok());
    kdbx::Credentials c2;
    c2.password = "second";
    CHECK(kdbx::derive_key(nk, c2).ok());
    CHECK(kdbx::apply_key(again, nk).ok());
    CHECK(kdbx::save(again, out).ok());
    write_out("rekeyed.kdbx", out);
    kdbx::Database third;
    CHECK(kdbx::open(out, c, third).status == kdbx::Status::WrongKey);
    CHECK(kdbx::open(out, c2, third).ok() && third.entry_count() == 1);

    // KDBX 3.1 re-key keeps AES-KDF.
    kdbx::Database d3;
    CHECK(open_db(std::string(TEST_DATA_DIR) + "/demo.kdbx", "cardputer", "", d3).ok());
    kdbx::NewKey k3;
    CHECK(kdbx::key_template(d3, k3).ok() && k3.major == 3);
    CHECK(kdbx::derive_key(k3, c2).ok() && kdbx::apply_key(d3, k3).ok());
    CHECK(kdbx::save(d3, out).ok());
    kdbx::Database d3b;
    CHECK(kdbx::open(out, c2, d3b).ok() && d3b.entry_count() == 10);
}

static void test_generator() {
    kdbx::gen::Options o;
    o.length = 32;
    std::string p = kdbx::gen::password(o);
    CHECK(p.size() == 32);
    bool lower = false, upper = false, digit = false, sym = false;
    for (char c : p) {
        lower |= c >= 'a' && c <= 'z';
        upper |= c >= 'A' && c <= 'Z';
        digit |= c >= '0' && c <= '9';
        sym |= !std::isalnum(static_cast<unsigned char>(c));
    }
    CHECK(lower && upper && digit && sym);
    CHECK(kdbx::gen::password(o) != p);
    o.symbols = false;
    o.upper = false;
    o.lower = false;
    o.length = 6;
    p = kdbx::gen::password(o);
    CHECK(p.size() == 6 && p.find_first_not_of("0123456789") == std::string::npos);
    o.digits = false;
    CHECK(kdbx::gen::password(o).empty());
    kdbx::gen::Options a;
    a.length = 20;
    a.avoid_lookalikes = true;
    p = kdbx::gen::password(a);
    CHECK(p.find_first_of("Il1O0|") == std::string::npos);
    CHECK(kdbx::gen::entropy_bits(kdbx::gen::Options{}) > 100);
    CHECK(kdbx::otp_uri("not base32!", "x", "y").empty());
}

int main() {
    test_totp_rfc6238();
    test_key_files();
    test_sample_databases();
    test_save_roundtrip();
    test_edit("demo.kdbx", false);
    test_edit("demo4.kdbx", true);
    test_create_and_rekey();
    test_generator();
    if (const char* extra = std::getenv("KDBX_EXTRA_DIR")) test_extra(extra);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
