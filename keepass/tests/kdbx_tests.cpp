// SPDX-License-Identifier: MIT
// Tests for the KDBX reader. data/demo.kdbx, keyfile.kdbx and keyonly.kdbx (KDBX 3.1)
// were made with KeePassXC 2.7 (keepassxc-cli import) from data/sample.xml; demo4.kdbx
// (KDBX 4, Argon2d) is a copy written by pykeepass. Password: "cardputer". Set KDBX_EXTRA_DIR to a folder of
// more databases (e.g. pykeepass's tests/) to run the extra format checks.
#include "kdbx.h"
#include "totp.h"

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

int main() {
    test_totp_rfc6238();
    test_key_files();
    test_sample_databases();
    if (const char* extra = std::getenv("KDBX_EXTRA_DIR")) test_extra(extra);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
