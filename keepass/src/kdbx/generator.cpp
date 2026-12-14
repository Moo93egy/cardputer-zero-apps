// SPDX-License-Identifier: MIT
#include "generator.h"

#include "crypto.h"
#include "secure.h"

#include <cmath>
#include <vector>

namespace kdbx::gen {
namespace {

std::vector<std::string> classes(const Options& o) {
    auto strip = [&](std::string s) {
        if (!o.avoid_lookalikes) return s;
        std::string out;
        for (char c : s)
            if (std::string("Il1O0|").find(c) == std::string::npos) out.push_back(c);
        return out;
    };
    std::vector<std::string> out;
    if (o.lower) out.push_back(strip("abcdefghijklmnopqrstuvwxyz"));
    if (o.upper) out.push_back(strip("ABCDEFGHIJKLMNOPQRSTUVWXYZ"));
    if (o.digits) out.push_back(strip("0123456789"));
    if (o.symbols) out.push_back(strip("!#$%&*+-=?@^_~.,:;/()[]{}"));
    return out;
}

// Uniform number in [0, n).
bool uniform(uint32_t n, uint32_t& out) {
    const uint32_t limit = UINT32_MAX - UINT32_MAX % n;
    uint8_t b[4];
    do {
        if (!crypto::random_bytes(b, 4)) return false;
        out = uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
    } while (out >= limit);
    out %= n;
    return true;
}

}  // namespace

std::string password(const Options& o) {
    const auto cls = classes(o);
    if (cls.empty() || o.length < 4 || o.length > 128 || o.length < static_cast<int>(cls.size())) return {};
    std::string all;
    for (const auto& c : cls) all += c;
    std::string out;
    out.reserve(static_cast<std::size_t>(o.length));
    uint32_t r = 0;
    for (const auto& c : cls) {  // one of each class
        if (!uniform(static_cast<uint32_t>(c.size()), r)) return {};
        out.push_back(c[r]);
    }
    while (static_cast<int>(out.size()) < o.length) {
        if (!uniform(static_cast<uint32_t>(all.size()), r)) return {};
        out.push_back(all[r]);
    }
    for (std::size_t i = out.size() - 1; i > 0; --i) {  // Fisher-Yates
        if (!uniform(static_cast<uint32_t>(i + 1), r)) {
            wipe_string(out);
            return {};
        }
        std::swap(out[i], out[r]);
    }
    return out;
}

double entropy_bits(const Options& o) {
    std::size_t n = 0;
    for (const auto& c : classes(o)) n += c.size();
    return n ? o.length * std::log2(static_cast<double>(n)) : 0.0;
}

}  // namespace kdbx::gen
