// SPDX-License-Identifier: MIT
#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace app {
namespace fs = std::filesystem;

std::string Config::path() {
    if (const char* p = std::getenv("KEEZERO_CONFIG")) return p;
    fs::path root;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) root = xdg;
    else if (const char* home = std::getenv("HOME"); home && *home) root = fs::path(home) / ".config";
    else root = "/tmp";
    return (root / "keezero" / "keezero.conf").string();
}

Config Config::load() {
    Config c;
    std::ifstream in(path());
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#' || line[0] == '[') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        while (!key.empty() && key.back() == ' ') key.pop_back();
        while (!value.empty() && value.front() == ' ') value.erase(0, 1);
        if (key == "last_database") c.last_database = value;
        else if (key == "last_key_file") c.last_key_file = value;
        else if (key == "lock_after_seconds") c.lock_after_seconds = std::max(0, std::atoi(value.c_str()));
        else if (key == "gen_length") c.gen_length = std::clamp(std::atoi(value.c_str()), 4, 128);
        else if (key == "gen_classes") c.gen_classes = value;
        else if (key == "web_port") {
            const int port = std::atoi(value.c_str());
            if (port > 0 && port < 65536) c.web_port = port;
        } else if (key == "extra_dirs") {
            std::stringstream ss(value);
            std::string dir;
            while (std::getline(ss, dir, ':'))
                if (!dir.empty()) c.extra_dirs.push_back(dir);
        }
    }
    return c;
}

bool Config::save() const {
    std::error_code ec;
    fs::create_directories(fs::path(path()).parent_path(), ec);
    std::ofstream out(path(), std::ios::trunc);
    if (!out) return false;
    out << "# KeeZero settings (no passwords are stored here)\n";
    out << "last_database=" << last_database << "\n";
    out << "last_key_file=" << last_key_file << "\n";
    out << "lock_after_seconds=" << lock_after_seconds << "\n";
    std::string dirs;
    for (const auto& d : extra_dirs) dirs += (dirs.empty() ? "" : ":") + d;
    out << "extra_dirs=" << dirs << "\n";
    out << "gen_length=" << gen_length << "\n";
    out << "gen_classes=" << gen_classes << "\n";
    out << "web_port=" << web_port << "\n";
    return static_cast<bool>(out);
}

}  // namespace app
