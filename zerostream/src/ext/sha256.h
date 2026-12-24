#pragma once

#include <string>

namespace zerostream::ext {

// SHA-256 as small hex digits.
std::string sha256_hex(const std::string& data);

}  // namespace zerostream::ext
