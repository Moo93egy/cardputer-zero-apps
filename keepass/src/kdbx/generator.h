// SPDX-License-Identifier: MIT
// Random password generator (OpenSSL RAND_bytes, unbiased).
#pragma once

#include <string>

namespace kdbx::gen {

struct Options {
    int length = 20;
    bool lower = true;
    bool upper = true;
    bool digits = true;
    bool symbols = true;
    bool avoid_lookalikes = false;  // leaves out I l 1 O 0 |
};

// A password with at least one character from every chosen class. Empty if no class is chosen or
// the length is out of range (4..128).
std::string password(const Options& options);
// Strength estimate: length * log2(alphabet size).
double entropy_bits(const Options& options);

}  // namespace kdbx::gen
