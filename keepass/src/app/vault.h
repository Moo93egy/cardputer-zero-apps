// SPDX-License-Identifier: MIT
// Owns the open database. Unlocking runs on a worker thread because the key
// derivation (Argon2 / AES-KDF) takes seconds on the device.
#pragma once

#include "kdbx.h"

#include <atomic>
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

    // Starts unlocking in the background. `password` is wiped by the call.
    void start_unlock(const std::string& db_path, std::string& password, const std::string& key_file_path);
    // Call from the UI loop; returns true once when a started unlock has finished.
    bool poll_finished(kdbx::Result& result);

    void lock();
    State state() const { return state_; }
    const kdbx::Database* db() const { return state_ == State::Unlocked ? db_.get() : nullptr; }
    const std::string& path() const { return path_; }

    // Case-insensitive search over title, user name, URL, tags and notes; all words must match.
    // The recycle bin is skipped. Results are ordered by title.
    std::vector<const kdbx::Entry*> search(const std::string& query, std::size_t limit = 200) const;

private:
    void join();

    State state_ = State::Locked;
    std::string path_;
    std::unique_ptr<kdbx::Database> db_;
    std::unique_ptr<kdbx::Database> pending_;
    std::thread worker_;
    std::mutex mutex_;
    std::atomic<bool> done_{false};
    kdbx::Result result_;
};

// Reads a whole file. Returns false on error.
bool read_file(const std::string& path, kdbx::Bytes& out, std::size_t max_size = 128u << 20);

}  // namespace app
