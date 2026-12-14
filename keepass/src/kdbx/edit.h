// SPDX-License-Identifier: MIT
// Changing an open database: entries, groups, recycle bin, history.
// Every function edits the XML document kept in Database::state and then rebuilds
// Database::root, so pointers to Group and Entry objects taken before a call are invalid after
// it. Look things up again by UUID. Nothing is written to disk here: call kdbx::save().
#pragma once

#include "kdbx.h"

#include <ctime>
#include <string>
#include <vector>

namespace kdbx {

struct EntryFields {
    std::string title;
    std::string username;
    std::string password;
    std::string url;
    std::string notes;
    std::string tags;            // separated by ';' or ','
    std::vector<Field> custom;   // the complete set of other fields (otp, ...), replacing the old set
    bool expires = false;
    std::time_t expiry = 0;

    ~EntryFields();
};

// The current values of an entry, ready to be changed and passed to update_entry().
EntryFields fields_of(const Entry& entry);

// Adds an entry to a group. `new_uuid` receives its hex UUID.
Result add_entry(Database& db, const std::string& group_uuid, const EntryFields& fields, std::string* new_uuid = nullptr);
// Changes an entry. The previous version is kept in the entry's history (KeePass's HistoryMaxItems).
Result update_entry(Database& db, const std::string& uuid, const EntryFields& fields);
// Moves an entry to the recycle bin, or deletes it for good when it is already there or the bin
// is turned off. `permanent` tells which happened.
Result delete_entry(Database& db, const std::string& uuid, bool* permanent = nullptr);
Result move_entry(Database& db, const std::string& uuid, const std::string& group_uuid);

Result add_group(Database& db, const std::string& parent_uuid, const std::string& name, std::string* new_uuid = nullptr);
Result rename_group(Database& db, const std::string& uuid, const std::string& name);
// Like delete_entry, for a group and everything in it. The root group cannot be deleted.
Result delete_group(Database& db, const std::string& uuid, bool* permanent = nullptr);
// Deletes everything in the recycle bin for good.
Result empty_recycle_bin(Database& db);

const Group* find_group(const Database& db, const std::string& uuid);
// True if the group is the recycle bin or inside it.
bool in_recycle_bin(const Group* g);

// Builds an otpauth:// URI (KeePassXC's "otp" field) from a base32 secret, or returns the input
// unchanged when it already is a URI. Returns "" when the secret is not valid base32.
std::string otp_uri(const std::string& secret_or_uri, const std::string& issuer, const std::string& account);
// Field names other KeePass clients use for TOTP; replaced when a new secret is set.
bool is_totp_field(const std::string& key);

}  // namespace kdbx
