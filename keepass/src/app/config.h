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
    // Password generator defaults.
    int gen_length = 20;
    std::string gen_classes = "aA1#";  // a = lower, A = upper, 1 = digits, # = symbols, ! = avoid look-alikes
    int web_port = 8443;              // web console (HTTPS), off until turned on from the menu

    static std::string path();
    static Config load();
    bool save() const;
};

}  // namespace app
