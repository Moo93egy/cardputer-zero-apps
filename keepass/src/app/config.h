// SPDX-License-Identifier: MIT
// Settings kept in $XDG_CONFIG_HOME/keezero/keezero.conf (~/.config/keezero/keezero.conf).
// No secrets are ever stored here: only paths and preferences.
#pragma once

#include <string>
#include <vector>

namespace app {

struct Config {
    std::string last_database;
    std::string last_key_file;       // key file used with last_database ("" = none)
    int lock_after_seconds = 120;    // auto-lock when idle; 0 = never
    std::vector<std::string> extra_dirs;  // more folders to scan for .kdbx files

    static std::string path();
    static Config load();
    bool save() const;
};

}  // namespace app
