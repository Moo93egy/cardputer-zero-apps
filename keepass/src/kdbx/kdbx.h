// SPDX-License-Identifier: MIT
// Reader and writer for KeePass KDBX 3.1 and KDBX 4.x databases. Editing is in edit.h.
#pragma once

#include "secure.h"

#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kdbx {

struct Field {
    std::string key;
    std::string value;
    bool is_protected = false;
};

struct Group;

struct Entry {
    std::string uuid;  // hex
    std::string title;
    std::string username;
    std::string password;
    std::string url;
    std::string notes;
    std::vector<Field> custom;            // every other string field, in file order
    std::vector<std::string> attachments; // attachment names (contents are not kept)
    std::vector<std::string> tags;
    int icon = 0;
    std::time_t modified = 0;
    std::time_t expiry = 0;
    bool expires = false;
    Group* parent = nullptr;

    // Value of a custom field, or nullptr.
    const Field* find(const std::string& key) const;
    bool expired(std::time_t now) const { return expires && expiry != 0 && expiry < now; }
};

struct Group {
    std::string uuid;
    std::string name;
    std::string notes;
    int icon = 0;
    bool is_recycle_bin = false;
    Group* parent = nullptr;
    std::vector<std::unique_ptr<Group>> groups;
    std::vector<std::unique_ptr<Entry>> entries;
};

struct SaveState;  // state.h: what is needed to write the file back

struct Database {
    std::string name;
    std::string generator;
    uint32_t version_major = 0;
    uint32_t version_minor = 0;
    std::string cipher;  // "AES-256", "ChaCha20"
    std::string kdf;     // "AES-KDF", "Argon2d", "Argon2id"
    std::unique_ptr<Group> root;
    std::unique_ptr<SaveState> state;  // set by open(); needed for editing and saving

    Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    ~Database();

    // Overwrites every string in the tree and frees it.
    void wipe();
    std::size_t entry_count() const;
    // Resolves {REF:<field>@I:<uuid>} references for display. Returns the input when it has none.
    std::string resolve(const std::string& value, int depth = 0) const;
    const Entry* find_entry(const std::string& uuid_hex) const;
};

enum class Status {
    Ok,
    Io,
    NotKdbx,
    Kdb1,          // old KeePass 1.x .kdb file
    UnsupportedVersion,
    UnsupportedCipher,
    UnsupportedKdf,
    InvalidKeyFile,
    WrongKey,      // password or key file is wrong
    Corrupt,
    KdfFailed,     // e.g. not enough memory
};

struct Result {
    Status status = Status::Ok;
    std::string message;
    bool ok() const { return status == Status::Ok; }
};

struct Credentials {
    bool use_password = true;
    std::string password;   // UTF-8
    SecureBytes key_file;   // raw contents of the key file, empty when none

    ~Credentials() { wipe_string(password); }
};

// Information readable without the key.
struct HeaderInfo {
    uint32_t version_major = 0;
    uint32_t version_minor = 0;
    std::string cipher;
    std::string kdf;
    uint64_t kdf_memory_kib = 0;
    uint64_t kdf_iterations = 0;
    uint32_t kdf_parallelism = 0;
    uint64_t kdf_rounds = 0;  // AES-KDF
};

Result read_header_info(const Bytes& file, HeaderInfo& info);

// Turns key file contents into the 32-byte key component (KeePass 2 rules:
// XML v1/v2, 32 raw bytes, 64 hex characters, otherwise the SHA-256 of the file).
Result key_file_component(const SecureBytes& contents, SecureBytes& out);

// Decrypts and parses `file`. On success `db` holds the tree.
// If the password is empty and a key file is given, both "no password" and
// "empty password" are tried, as KeePassXC does.
Result open(const Bytes& file, const Credentials& credentials, Database& db);

const char* describe(Status status);

// ---- writing -----------------------------------------------------------------------------

// Encrypts the open database into `out`, in the format it was read in (KDBX 3.1 or 4.x), with a
// fresh master seed, IV and protected-value key. The cached KDF result is reused, so this is fast.
// Before returning Ok it decrypts `out` again and checks that it gives back exactly the same
// document, so a bug can never produce a file that does not open.
Result save(const Database& db, Bytes& out);

// A master key being prepared: the key derivation settings and, after derive_key(), its result.
struct NewKey {
    uint32_t major = 4;
    Bytes kdf_params;          // KDBX 4 variant dictionary (with a fresh salt)
    Bytes transform_seed;      // KDBX 3 AES-KDF seed
    uint64_t transform_rounds = 0;
    SecureBytes transformed;   // 32 bytes once derived
};

// Same key derivation settings as `db`, with a new random salt.
Result key_template(const Database& db, NewKey& out);
// Settings for a new KDBX 4 database: Argon2id with the given cost.
Result default_key_template(NewKey& out, uint64_t memory_kib, uint32_t parallelism, uint64_t iterations);
// Runs the key derivation (slow: Argon2 or AES-KDF). Uses nothing but its arguments, so it can run
// on a worker thread while the database stays in use.
Result derive_key(NewKey& key, const Credentials& credentials);
// Installs a derived key: the next save() is encrypted with it.
Result apply_key(Database& db, NewKey& key);
// Makes a new, empty KDBX 4.0 database (AES-256, gzip) protected by `key`.
Result create(Database& db, const std::string& name, NewKey& key);
// Argon2 iterations that take about `target_ms` on this machine (at least 2).
uint64_t argon2_iterations_for(uint64_t memory_kib, uint32_t parallelism, unsigned target_ms);

}  // namespace kdbx
