// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

namespace app {

struct FoundFile {
    std::string path;
    std::string display;  // short form for the screen, e.g. "~/keepass/Personal.kdbx"
    long long mtime = 0;
};

// Folders searched for databases: ~/, ~/keepass, ~/KeePass, ~/Documents, ~/Sync, ~/Nextcloud,
// /boot/firmware (the SD card's FAT partition), /media/*, /mnt/* and the configured extras.
std::vector<std::string> search_roots(const std::vector<std::string>& extra);

// Finds files with one of the extensions (lower case, with dot), newest first.
std::vector<FoundFile> find_files(const std::vector<std::string>& roots, const std::vector<std::string>& extensions,
                                  int max_depth = 3, std::size_t limit = 200);

std::string shorten_path(const std::string& path);
std::string file_name(const std::string& path);

}  // namespace app
