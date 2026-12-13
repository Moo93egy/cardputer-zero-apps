// SPDX-License-Identifier: MIT
// Debug tool: kdbx_dump <file.kdbx> [key file]  (password from KDBX_PASSWORD)
// Prints the group tree; secrets are never printed.
#include "kdbx.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

static void dump(const kdbx::Group& g, int depth) {
    std::printf("%*s[%s]%s\n", depth * 2, "", g.name.c_str(), g.is_recycle_bin ? " (recycle bin)" : "");
    for (const auto& e : g.entries)
        std::printf("%*s- %s (%s)%s\n", depth * 2 + 2, "", e->title.c_str(), e->username.c_str(),
                    e->find("otp") ? " [otp]" : "");
    for (const auto& sub : g.groups) dump(*sub, depth + 1);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s file.kdbx [keyfile]\n", argv[0]);
        return 2;
    }
    std::ifstream f(argv[1], std::ios::binary);
    kdbx::Bytes file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    kdbx::HeaderInfo info;
    kdbx::read_header_info(file, info);
    std::printf("KDBX %u.%u %s %s mem=%llu KiB it=%llu par=%u rounds=%llu\n", info.version_major, info.version_minor,
                info.cipher.c_str(), info.kdf.c_str(), (unsigned long long)info.kdf_memory_kib,
                (unsigned long long)info.kdf_iterations, info.kdf_parallelism, (unsigned long long)info.kdf_rounds);
    kdbx::Credentials c;
    if (const char* pw = std::getenv("KDBX_PASSWORD")) c.password = pw;
    if (argc > 2) {
        std::ifstream k(argv[2], std::ios::binary);
        kdbx::Bytes kb((std::istreambuf_iterator<char>(k)), std::istreambuf_iterator<char>());
        c.key_file.assign(kb.begin(), kb.end());
    }
    kdbx::Database db;
    const auto t0 = std::chrono::steady_clock::now();
    kdbx::Result r = kdbx::open(file, c, db);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    if (!r.ok()) {
        std::printf("error: %s (%lld ms)\n", r.message.c_str(), (long long)ms);
        return 1;
    }
    std::printf("opened \"%s\" in %lld ms, %zu entries\n", db.name.c_str(), (long long)ms, db.entry_count());
    dump(*db.root, 0);
    return 0;
}
