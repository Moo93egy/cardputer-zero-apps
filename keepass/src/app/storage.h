// SPDX-License-Identifier: MIT
// Writing database files safely: atomic replace, backups, copies for other devices.
#pragma once

#include "secure.h"

#include <string>
#include <vector>

namespace app {

// Writes `data` to `path` without ever leaving a half-written file: a temporary file in the
// same folder is written and fsync'ed, then renamed over `path`, then the folder is fsync'ed.
// Keeps the old file's permissions (new files get 0600). Returns "" or an error message.
std::string write_atomic(const std::string& path, const kdbx::Bytes& data);

// ~/.local/share/keezero (or $XDG_DATA_HOME/keezero).
std::string data_dir();
std::string backup_dir();

// Copies the file at `db_path` (as it is on disk) into backup_dir() as <name>-<time>.kdbx and
// keeps the newest `keep` backups of that database. Returns "" or an error message.
std::string backup_file(const std::string& db_path, const kdbx::Bytes& contents, int keep = 10);
int count_backups(const std::string& db_path);

// A free file name next to `path`: <stem>-<suffix>-<YYYYmmdd-HHMMSS>.kdbx.
std::string sibling_name(const std::string& path, const std::string& suffix);

struct ExportTarget {
    std::string dir;
    std::string label;  // e.g. "USB: /media/pi/STICK"
};
// Writable places to copy the vault to: USB sticks, the SD card's boot partition, ~/keepass.
std::vector<ExportTarget> export_targets();

}  // namespace app
