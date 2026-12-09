// SPDX-License-Identifier: MIT
#include "vault.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>

namespace app {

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

void Vault::start_unlock(const std::string& db_path, std::string& password, const std::string& key_file_path) {
    join();
    lock();
    path_ = db_path;
    state_ = State::Unlocking;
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
        if (r.ok()) pending_ = std::move(db);
        done_ = true;
    });
}

bool Vault::poll_finished(kdbx::Result& result) {
    if (state_ != State::Unlocking || !done_) return false;
    join();
    std::lock_guard<std::mutex> lock(mutex_);
    result = result_;
    if (result.ok() && pending_) {
        db_ = std::move(pending_);
        state_ = State::Unlocked;
    } else {
        state_ = State::Locked;
    }
    return true;
}

void Vault::lock() {
    if (db_) db_->wipe();
    db_.reset();
    if (state_ != State::Unlocking) state_ = State::Locked;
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
