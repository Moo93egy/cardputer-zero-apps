// SPDX-License-Identifier: MIT
// Read-only parser for KeePass KDBX 3.1 and KDBX 4.x databases.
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

struct Database {
    std::string name;
    std::string generator;
    uint32_t version_major = 0;
    uint32_t version_minor = 0;
    std::string cipher;  // "AES-256", "ChaCha20"
    std::string kdf;     // "AES-KDF", "Argon2d", "Argon2id"
    std::unique_ptr<Group> root;

    Database() = default;
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    ~Database() { wipe(); }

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

}  // namespace kdbx
