// SPDX-License-Identifier: MIT
#include "storage.h"

#include "files.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace app {
namespace fs = std::filesystem;

namespace {

std::string timestamp() {
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
    return buf;
}

std::string home() {
    const char* h = std::getenv("HOME");
    return h && *h ? h : "/tmp";
}

bool writable_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec) && ::access(p.c_str(), W_OK) == 0;
}

}  // namespace

std::string write_atomic(const std::string& path, const kdbx::Bytes& data) {
    const fs::path target(path);
    fs::path dir = target.parent_path();
    if (dir.empty()) dir = ".";
    mode_t mode = 0600;
    struct stat st {};
    if (::stat(path.c_str(), &st) == 0) mode = st.st_mode & 0777;
    const fs::path tmp = dir / ("." + target.filename().string() + ".keezero-" + std::to_string(::getpid()) + ".tmp");
    ::unlink(tmp.c_str());
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    if (fd < 0) return "cannot write in " + shorten_path(dir.string()) + ": " + std::strerror(errno);
    std::size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            const std::string err = std::strerror(errno);
            ::close(fd);
            ::unlink(tmp.c_str());
            return "write failed: " + err;
        }
        done += static_cast<std::size_t>(n);
    }
    if (::fsync(fd) != 0 || ::close(fd) != 0) {
        const std::string err = std::strerror(errno);
        ::unlink(tmp.c_str());
        return "write failed: " + err;
    }
    // The temporary file must read back exactly before it replaces anything.
    kdbx::Bytes check(data.size());
    const int rfd = ::open(tmp.c_str(), O_RDONLY | O_CLOEXEC);
    std::size_t got = 0;
    if (rfd >= 0) {
        while (got < check.size()) {
            const ssize_t n = ::read(rfd, check.data() + got, check.size() - got);
            if (n <= 0) break;
            got += static_cast<std::size_t>(n);
        }
        ::close(rfd);
    }
    if (got != data.size() || check != data) {
        ::unlink(tmp.c_str());
        return "the written file did not read back correctly (storage problem?)";
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        const std::string err = std::strerror(errno);
        ::unlink(tmp.c_str());
        return "could not replace the file: " + err;
    }
    const int dfd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        ::fsync(dfd);
        ::close(dfd);
    }
    return {};
}

std::string data_dir() {
    if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x) return (fs::path(x) / "keezero").string();
    return (fs::path(home()) / ".local" / "share" / "keezero").string();
}

std::string backup_dir() { return (fs::path(data_dir()) / "backups").string(); }

namespace {
std::vector<fs::path> backups_of(const std::string& db_path) {
    std::vector<fs::path> out;
    const std::string prefix = fs::path(db_path).stem().string() + "-";
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(backup_dir(), ec)) {
        const std::string name = e.path().filename().string();
        // <stem>-YYYYmmdd-HHMMSS.kdbx
        if (name.size() == prefix.size() + 15 + 5 && name.rfind(prefix, 0) == 0 && e.path().extension() == ".kdbx")
            out.push_back(e.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}
}  // namespace

std::string backup_file(const std::string& db_path, const kdbx::Bytes& contents, int keep) {
    std::error_code ec;
    fs::create_directories(backup_dir(), ec);
    ::chmod(data_dir().c_str(), 0700);
    ::chmod(backup_dir().c_str(), 0700);
    const fs::path dest = fs::path(backup_dir()) / (fs::path(db_path).stem().string() + "-" + timestamp() + ".kdbx");
    std::string err = write_atomic(dest.string(), contents);
    if (!err.empty()) return "backup failed: " + err;
    auto all = backups_of(db_path);
    while (static_cast<int>(all.size()) > keep) {
        fs::remove(all.front(), ec);
        all.erase(all.begin());
    }
    return {};
}

int count_backups(const std::string& db_path) { return static_cast<int>(backups_of(db_path).size()); }

std::string sibling_name(const std::string& path, const std::string& suffix) {
    const fs::path p(path);
    const std::string base = p.stem().string() + "-" + suffix + "-" + timestamp();
    fs::path out = p.parent_path() / (base + ".kdbx");
    std::error_code ec;
    for (int i = 2; fs::exists(out, ec) && i < 100; ++i) out = p.parent_path() / (base + "-" + std::to_string(i) + ".kdbx");
    return out.string();
}

std::vector<ExportTarget> export_targets() {
    std::vector<ExportTarget> out;
    std::error_code ec;
    auto add = [&](const fs::path& p, const std::string& kind) {
        if (!writable_dir(p)) return;
        for (const auto& t : out)
            if (fs::equivalent(t.dir, p, ec)) return;
        out.push_back({p.string(), kind + ": " + shorten_path(p.string())});
    };
    // USB sticks: /media/<user>/<label>, /media/<label>, /run/media/<user>/<label>, /mnt/<x>.
    for (const char* base : {"/media", "/run/media", "/mnt"}) {
        for (const auto& e : fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
            if (!e.is_directory(ec)) continue;
            bool nested = false;
            for (const auto& inner : fs::directory_iterator(e.path(), fs::directory_options::skip_permission_denied, ec)) {
                if (inner.is_directory(ec) && writable_dir(inner.path())) {
                    add(inner.path(), "USB");
                    nested = true;
                }
            }
            if (!nested) add(e.path(), "USB");
        }
    }
    add("/boot/firmware", "SD card");
    add(fs::path(home()) / "keepass", "Device");
    if (!writable_dir(fs::path(home()) / "keepass") && writable_dir(home())) {
        out.push_back({(fs::path(home()) / "keepass").string(), "Device: ~/keepass (new folder)"});
    }
    return out;
}

}  // namespace app
