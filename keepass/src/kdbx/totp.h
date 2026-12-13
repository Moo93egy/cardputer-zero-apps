// SPDX-License-Identifier: MIT
// Time-based one-time passwords (RFC 6238) from the formats KeePass clients store.
#pragma once

#include "kdbx.h"

#include <ctime>
#include <string>

namespace kdbx::totp {

struct Settings {
    SecureBytes secret;
    unsigned digits = 6;
    unsigned period = 30;
    enum class Algo { Sha1, Sha256, Sha512 } algo = Algo::Sha1;
    bool steam = false;  // Steam Guard 5-character codes
    std::string issuer;
    std::string account;
};

// Reads TOTP settings from an entry:
//  - "otp" field with an otpauth://totp/... URI (KeePassXC, KeePassDX, Strongbox)
//  - "TOTP Seed" + optional "TOTP Settings" ("30;6" or "30;S") (older KeePassXC)
//  - "TimeOtp-Secret-Base32" / "-Hex" / "-Base64" / "TimeOtp-Secret" with
//    "TimeOtp-Length", "TimeOtp-Period", "TimeOtp-Algorithm" (KeePass 2.47+)
bool from_entry(const Entry& entry, Settings& out);

// Parses an otpauth:// URI.
bool parse_uri(const std::string& uri, Settings& out);

// Code for the given Unix time, or an empty string on error.
std::string code(const Settings& s, std::time_t now);

// Seconds until the current code changes.
unsigned remaining(const Settings& s, std::time_t now);

}  // namespace kdbx::totp
