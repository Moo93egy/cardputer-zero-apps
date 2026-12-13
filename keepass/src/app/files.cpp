// SPDX-License-Identifier: MIT
#include "files.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <set>

namespace app {
namespace fs = std::filesystem;

namespace {

std::string home_dir() {
    const char* h = std::getenv("HOME");
    return h ? h : "";
}

std::string lower_ext(const fs::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return std::tolower(c); });
    return e;
}

void scan(const fs::path& dir, int depth, const std::vector<std::string>& exts, std::vector<FoundFile>& out,
          std::set<std::string>& seen, std::size_t limit) {
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) return;
    for (const auto& entry : it) {
        if (out.size() >= limit) return;
        const fs::path& p = entry.path();
        const std::string name = p.filename().string();
        if (name.empty() || name[0] == '.') continue;  // hidden files and folders
        std::error_code e2;
        if (entry.is_directory(e2)) {
            if (depth > 0 && !entry.is_symlink(e2) && name != "node_modules" && name != "proc" && name != "sys")
                scan(p, depth - 1, exts, out, seen, limit);
            continue;
        }
        if (!entry.is_regular_file(e2)) continue;
        if (std::find(exts.begin(), exts.end(), lower_ext(p)) == exts.end()) continue;
        std::string canon = fs::weakly_canonical(p, e2).string();
        if (!seen.insert(canon).second) continue;
        FoundFile f;
        f.path = p.string();
        f.display = shorten_path(f.path);
        auto t = entry.last_write_time(e2);
        f.mtime = e2 ? 0 : static_cast<long long>(t.time_since_epoch().count());
        out.push_back(std::move(f));
    }
}

}  // namespace

std::vector<std::string> search_roots(const std::vector<std::string>& extra) {
    std::vector<std::string> roots(extra.begin(), extra.end());
    const std::string home = home_dir();
    if (!home.empty()) {
        for (const char* sub : {"keepass", "KeePass", "Documents", "Sync", "Nextcloud", "Downloads"})
            roots.push_back(home + "/" + sub);
        roots.push_back(home);
    }
    // The launcher may run apps as root: also look in every user's usual folders.
    std::error_code ec;
    for (const auto& user : fs::directory_iterator("/home", fs::directory_options::skip_permission_denied, ec)) {
        const std::string h = user.path().string();
        if (h == home) continue;
        for (const char* sub : {"keepass", "KeePass", "Documents", "Sync", "Nextcloud", "Downloads"})
            roots.push_back(h + "/" + sub);
    }
    roots.push_back("/boot/firmware");
    for (const char* base : {"/media", "/mnt", "/run/media"}) roots.push_back(base);
    return roots;
}

std::vector<FoundFile> find_files(const std::vector<std::string>& roots, const std::vector<std::string>& extensions,
                                  int max_depth, std::size_t limit) {
    std::vector<FoundFile> out;
    std::set<std::string> seen;
    const std::string home = home_dir();
    for (const auto& r : roots) {
        std::error_code ec;
        if (!fs::is_directory(r, ec)) continue;
        // The home folder itself is scanned shallowly; dedicated folders and media deeper.
        const int depth = (r == home) ? 1 : max_depth;
        scan(r, depth, extensions, out, seen, limit);
    }
    std::stable_sort(out.begin(), out.end(), [](const FoundFile& a, const FoundFile& b) { return a.mtime > b.mtime; });
    return out;
}

std::string shorten_path(const std::string& path) {
    const std::string home = home_dir();
    if (!home.empty() && path.rfind(home + "/", 0) == 0) return "~" + path.substr(home.size());
    return path;
}

std::string file_name(const std::string& path) { return fs::path(path).filename().string(); }

}  // namespace app
