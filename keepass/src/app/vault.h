// SPDX-License-Identifier: MIT
// Owns the open database and its file. Unlocking, creating a database and changing the master
// password run their key derivation (Argon2 / AES-KDF, seconds on the device) on a worker thread.
// Every change is saved at once: verified encryption, a backup of the previous file once per
// session, and an atomic replace. If the file changed on disk since it was opened (Syncthing,
// a PC), it is not overwritten: the changes go to a "-conflict-" copy next to it instead.
#pragma once

#include "edit.h"
#include "kdbx.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace app {

class Vault {
public:
    ~Vault();

    enum class State { Locked, Unlocking, Unlocked };
    enum class Job { None, Unlock, Create, Rekey };

    // Starts unlocking in the background. `password` is wiped by the call.
    void start_unlock(const std::string& db_path, std::string& password, const std::string& key_file_path);
    // Creates a new database at `db_path` (must not exist) protected by `password`.
    void start_create(const std::string& db_path, const std::string& name, std::string& password);
    // Changes the master password (the key file, if any, stays). The database stays usable.
    void start_rekey(std::string& password);
    // Call from the UI loop; returns true once when a started job has finished. `job` tells which.
    bool poll_finished(kdbx::Result& result, Job* job = nullptr);
    bool busy() const { return job_ != Job::None; }
    Job job() const { return job_; }

    // Saves unsaved changes (to a recovery copy if the file cannot be written), then forgets
    // everything. Returns a message when something had to be saved elsewhere.
    std::string lock();
    State state() const { return state_; }
    const kdbx::Database* db() const { return state_ == State::Unlocked ? db_.get() : nullptr; }
    const std::string& path() const { return path_; }
    const std::string& key_file() const { return key_file_; }

    // Applies an edit and saves. Returns the edit's or the save's error. `note` receives extra
    // information (e.g. "saved to a conflict copy").
    kdbx::Result change(const std::function<kdbx::Result(kdbx::Database&)>& edit, std::string* note = nullptr);
    kdbx::Result save_now(std::string* note = nullptr);
    bool dirty() const { return dirty_; }
    // Increases with every change; screens use it to notice that their pointers are stale.
    uint64_t generation() const { return generation_; }

    // Writes a copy of the current file (as saved, still encrypted) into `dir`.
    // Returns the copy's path, or "" with `error` set.
    std::string export_copy(const std::string& dir, std::string& error);

    // Case-insensitive search over title, user name, URL, tags and notes; all words must match.
    // The recycle bin is skipped. Results are ordered by title.
    std::vector<const kdbx::Entry*> search(const std::string& query, std::size_t limit = 200) const;

private:
    void join();
    void opened(const kdbx::Bytes& file);

    State state_ = State::Locked;
    Job job_ = Job::None;
    std::string path_;
    std::string key_file_;
    std::string create_name_;
    std::unique_ptr<kdbx::Database> db_;
    std::unique_ptr<kdbx::Database> pending_;
    std::unique_ptr<kdbx::NewKey> new_key_;
    std::thread worker_;
    std::mutex mutex_;
    std::atomic<bool> done_{false};
    kdbx::Result result_;

    kdbx::Bytes disk_hash_;  // SHA-256 of the file as we last read or wrote it
    bool backed_up_ = false;
    bool dirty_ = false;
    uint64_t generation_ = 0;
};

// Reads a whole file. Returns false on error.
bool read_file(const std::string& path, kdbx::Bytes& out, std::size_t max_size = 128u << 20);

}  // namespace app
