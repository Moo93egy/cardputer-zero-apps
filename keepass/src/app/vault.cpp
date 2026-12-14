// SPDX-License-Identifier: MIT
#include "vault.h"

#include "crypto.h"
#include "files.h"
#include "storage.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace app {
namespace fs = std::filesystem;

namespace {
// Argon2id cost for new databases: 64 MiB like KeePassXC, ~1 s on the device.
constexpr uint64_t kNewDbMemoryKib = 64 * 1024;
constexpr uint32_t kNewDbParallelism = 2;
constexpr unsigned kNewDbTargetMs = 1000;

kdbx::Bytes hash_of(const kdbx::Bytes& data) {
    auto h = kdbx::crypto::sha256(data.data(), data.size());
    return kdbx::Bytes(h.begin(), h.end());
}
}  // namespace

bool read_file(const std::string& path, kdbx::Bytes& out, std::size_t max_size) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff size = f.tellg();
    if (size < 0 || static_cast<std::size_t>(size) > max_size) return false;
    out.resize(static_cast<std::size_t>(size));
    f.seekg(0);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), size)) || size == 0;
}

Vault::~Vault() {
    join();
    lock();
}

void Vault::join() {
    if (worker_.joinable()) worker_.join();
}

void Vault::opened(const kdbx::Bytes& file) {
    disk_hash_ = hash_of(file);
    backed_up_ = false;
    dirty_ = false;
    ++generation_;
}

void Vault::start_unlock(const std::string& db_path, std::string& password, const std::string& key_file_path) {
    join();
    lock();
    path_ = db_path;
    key_file_ = key_file_path;
    state_ = State::Unlocking;
    job_ = Job::Unlock;
    done_ = false;
    auto creds = std::make_shared<kdbx::Credentials>();
    creds->password.swap(password);
    kdbx::wipe_string(password);
    std::string key_path = key_file_path;
    worker_ = std::thread([this, creds, db_path, key_path] {
        kdbx::Result r;
        auto db = std::make_unique<kdbx::Database>();
        kdbx::Bytes file;
        if (!read_file(db_path, file)) {
            r = kdbx::Result{kdbx::Status::Io, "could not read " + db_path};
        } else {
            bool key_ok = true;
            if (!key_path.empty()) {
                kdbx::Bytes key;
                if (!read_file(key_path, key, 16u << 20)) {
                    r = kdbx::Result{kdbx::Status::InvalidKeyFile, "could not read the key file"};
                    key_ok = false;
                } else {
                    creds->key_file.assign(key.begin(), key.end());
                    kdbx::wipe_vector(key);
                }
            }
            if (key_ok) r = kdbx::open(file, *creds, *db);
        }
        kdbx::wipe_string(creds->password);
        kdbx::wipe_vector(creds->key_file);
        std::lock_guard<std::mutex> lock(mutex_);
        result_ = r;
        if (r.ok()) {
            pending_ = std::move(db);
            disk_hash_ = hash_of(file);
        }
        done_ = true;
    });
}

void Vault::start_create(const std::string& db_path, const std::string& name, std::string& password) {
    join();
    lock();
    path_ = db_path;
    key_file_.clear();
    create_name_ = name;
    state_ = State::Unlocking;
    job_ = Job::Create;
    done_ = false;
    auto creds = std::make_shared<kdbx::Credentials>();
    creds->password.swap(password);
    kdbx::wipe_string(password);
    worker_ = std::thread([this, creds] {
        auto key = std::make_unique<kdbx::NewKey>();
        const uint64_t it = kdbx::argon2_iterations_for(kNewDbMemoryKib, kNewDbParallelism, kNewDbTargetMs);
        kdbx::Result r = kdbx::default_key_template(*key, kNewDbMemoryKib, kNewDbParallelism, it);
        if (r.ok()) r = kdbx::derive_key(*key, *creds);
        kdbx::wipe_string(creds->password);
        std::lock_guard<std::mutex> lock(mutex_);
        result_ = r;
        if (r.ok()) new_key_ = std::move(key);
        done_ = true;
    });
}

void Vault::start_rekey(std::string& password) {
    if (state_ != State::Unlocked || busy()) {
        kdbx::wipe_string(password);
        return;
    }
    join();
    auto key = std::make_shared<kdbx::NewKey>();
    kdbx::Result r = kdbx::key_template(*db_, *key);
    job_ = Job::Rekey;
    done_ = false;
    auto creds = std::make_shared<kdbx::Credentials>();
    creds->password.swap(password);
    kdbx::wipe_string(password);
    const std::string key_path = key_file_;
    worker_ = std::thread([this, creds, key, key_path, r]() mutable {
        if (r.ok() && !key_path.empty()) {
            kdbx::Bytes k;
            if (!read_file(key_path, k, 16u << 20)) r = kdbx::Result{kdbx::Status::InvalidKeyFile, "could not read the key file"};
            creds->key_file.assign(k.begin(), k.end());
            kdbx::wipe_vector(k);
        }
        creds->use_password = !creds->password.empty() || creds->key_file.empty();
        if (r.ok()) r = kdbx::derive_key(*key, *creds);
        kdbx::wipe_string(creds->password);
        kdbx::wipe_vector(creds->key_file);
        std::lock_guard<std::mutex> lock(mutex_);
        result_ = r;
        if (r.ok()) new_key_ = std::make_unique<kdbx::NewKey>(std::move(*key));
        done_ = true;
    });
}

bool Vault::poll_finished(kdbx::Result& result, Job* job) {
    if (job_ == Job::None || !done_) return false;
    join();
    std::lock_guard<std::mutex> lock(mutex_);
    result = result_;
    const Job finished = job_;
    job_ = Job::None;
    if (job) *job = finished;
    switch (finished) {
        case Job::Unlock:
            if (result.ok() && pending_) {
                db_ = std::move(pending_);
                state_ = State::Unlocked;
                backed_up_ = false;
                dirty_ = false;
                ++generation_;
            } else {
                state_ = State::Locked;
            }
            break;
        case Job::Create:
            if (result.ok() && new_key_) {
                db_ = std::make_unique<kdbx::Database>();
                result = kdbx::create(*db_, create_name_, *new_key_);
                new_key_.reset();
                kdbx::Bytes out;
                if (result.ok()) result = kdbx::save(*db_, out);
                std::error_code ec;
                if (result.ok() && fs::exists(path_, ec)) result = {kdbx::Status::Io, shorten_path(path_) + " already exists"};
                if (result.ok()) {
                    fs::create_directories(fs::path(path_).parent_path(), ec);
                    const std::string err = write_atomic(path_, out);
                    if (!err.empty()) result = {kdbx::Status::Io, err};
                }
                if (result.ok()) {
                    opened(out);
                    backed_up_ = true;  // nothing to back up yet
                    state_ = State::Unlocked;
                } else {
                    db_.reset();
                    state_ = State::Locked;
                }
            } else {
                state_ = State::Locked;
            }
            break;
        case Job::Rekey:
            if (result.ok() && new_key_ && db_) {
                result = kdbx::apply_key(*db_, *new_key_);
                new_key_.reset();
                dirty_ = true;
                if (result.ok()) result = save_now();
            }
            break;
        case Job::None: break;
    }
    return true;
}

kdbx::Result Vault::save_now(std::string* note) {
    if (!db_ || state_ != State::Unlocked) return {kdbx::Status::Io, "the database is locked"};
    kdbx::Bytes out;
    kdbx::Result r = kdbx::save(*db_, out);
    if (!r.ok()) return r;

    kdbx::Bytes disk;
    std::error_code ec;
    const bool exists = fs::exists(path_, ec);
    if (exists && !read_file(path_, disk)) return {kdbx::Status::Io, "could not read " + shorten_path(path_) + " before saving"};
    if (exists && !disk_hash_.empty() && hash_of(disk) != disk_hash_) {
        // Someone else changed the file. Never overwrite their version.
        const std::string copy = sibling_name(path_, "conflict");
        const std::string err = write_atomic(copy, out);
        if (!err.empty()) return {kdbx::Status::Io, err};
        if (note)
            *note = file_name(path_) + " was changed by another app, so your changes went to " + file_name(copy) +
                    ". Merge them in KeePassXC.";
        path_ = copy;
        disk_hash_ = hash_of(out);
        dirty_ = false;
        return {};
    }
    if (exists && !backed_up_) {
        const std::string err = backup_file(path_, disk);
        if (!err.empty()) return {kdbx::Status::Io, err};
        backed_up_ = true;
    }
    const std::string err = write_atomic(path_, out);
    if (!err.empty()) return {kdbx::Status::Io, err};
    disk_hash_ = hash_of(out);
    dirty_ = false;
    return {};
}

kdbx::Result Vault::change(const std::function<kdbx::Result(kdbx::Database&)>& edit, std::string* note) {
    if (!db_ || state_ != State::Unlocked) return {kdbx::Status::Io, "the database is locked"};
    if (busy()) return {kdbx::Status::Io, "busy, try again in a moment"};
    kdbx::Result r = edit(*db_);
    ++generation_;  // the tree was rebuilt even if the edit failed half-way
    if (!r.ok()) return r;
    dirty_ = true;
    r = save_now(note);
    if (!r.ok()) r.message = "Not saved: " + r.message;
    return r;
}

std::string Vault::export_copy(const std::string& dir, std::string& error) {
    error.clear();
    if (dirty_) {
        kdbx::Result r = save_now();
        if (!r.ok()) {
            error = r.message;
            return {};
        }
    }
    kdbx::Bytes data;
    if (!read_file(path_, data)) {
        error = "could not read " + shorten_path(path_);
        return {};
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string dest = (fs::path(dir) / fs::path(path_).filename()).string();
    if (fs::exists(dest, ec) && !fs::equivalent(dest, path_, ec)) {
        kdbx::Bytes old;
        if (!read_file(dest, old) || old != data) dest = sibling_name(dest, "copy");  // never replace a different file
    } else if (fs::exists(dest, ec)) {
        error = "that is where the vault already is";
        return {};
    }
    error = write_atomic(dest, data);
    return error.empty() ? dest : std::string();
}

std::string Vault::lock() {
    std::string note;
    if (db_ && dirty_ && state_ == State::Unlocked) {
        kdbx::Result r = save_now(&note);
        if (!r.ok()) {
            // Keep the work: an encrypted copy in the data folder.
            kdbx::Bytes out;
            if (kdbx::save(*db_, out).ok()) {
                std::error_code ec;
                fs::create_directories(data_dir(), ec);
                const std::string rescue = (fs::path(data_dir()) / fs::path(sibling_name(path_, "unsaved")).filename()).string();
                if (write_atomic(rescue, out).empty()) note = "Unsaved changes were kept in " + shorten_path(rescue);
            }
        }
    }
    if (db_) db_->wipe();
    db_.reset();
    dirty_ = false;
    if (job_ == Job::Rekey) job_ = Job::None;  // the result is dropped
    if (state_ != State::Unlocking) state_ = State::Locked;
    ++generation_;
    return note;
}

namespace {

std::string lower(const std::string& s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::tolower(c); });
    return out;
}

void collect(const kdbx::Group& g, const std::vector<std::string>& words, std::vector<const kdbx::Entry*>& out,
             std::size_t limit) {
    if (g.is_recycle_bin) return;
    for (const auto& e : g.entries) {
        if (out.size() >= limit) return;
        std::string hay = lower(e->title + "\n" + e->username + "\n" + e->url + "\n" + e->notes + "\n" + g.name);
        for (const auto& t : e->tags) hay += "\n" + lower(t);
        bool all = true;
        for (const auto& w : words)
            if (hay.find(w) == std::string::npos) {
                all = false;
                break;
            }
        kdbx::wipe_string(hay);
        if (all) out.push_back(e.get());
    }
    for (const auto& sub : g.groups) collect(*sub, words, out, limit);
}

}  // namespace

std::vector<const kdbx::Entry*> Vault::search(const std::string& query, std::size_t limit) const {
    std::vector<const kdbx::Entry*> out;
    const kdbx::Database* d = db();
    if (!d || !d->root) return out;
    std::vector<std::string> words;
    std::istringstream in(lower(query));
    std::string w;
    while (in >> w) words.push_back(w);
    if (words.empty()) return out;
    collect(*d->root, words, out, limit);
    std::stable_sort(out.begin(), out.end(), [](const kdbx::Entry* a, const kdbx::Entry* b) {
        return lower(a->title) < lower(b->title);
    });
    return out;
}

}  // namespace app
