// SPDX-License-Identifier: MIT
#include "totp.h"

#include "crypto.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace kdbx::totp {
namespace {

std::string url_decode(const std::string& in) {
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() && std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
            out.push_back(static_cast<char>(std::strtol(in.substr(i + 1, 2).c_str(), nullptr, 16)));
            i += 2;
        } else if (in[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

bool set_algo(const std::string& name, Settings& s) {
    const std::string a = lower(name);
    if (a.empty() || a == "sha1" || a == "hmac-sha-1") s.algo = Settings::Algo::Sha1;
    else if (a == "sha256" || a == "hmac-sha-256") s.algo = Settings::Algo::Sha256;
    else if (a == "sha512" || a == "hmac-sha-512") s.algo = Settings::Algo::Sha512;
    else return false;
    return true;
}

bool valid(const Settings& s) {
    return !s.secret.empty() && (s.steam || (s.digits >= 4 && s.digits <= 10)) && s.period >= 1 && s.period <= 3600;
}

}  // namespace

bool parse_uri(const std::string& uri, Settings& out) {
    const std::string prefix = "otpauth://totp/";
    if (lower(uri.substr(0, prefix.size())) != prefix) return false;
    const std::size_t q = uri.find('?');
    std::string label = url_decode(uri.substr(prefix.size(), q == std::string::npos ? std::string::npos : q - prefix.size()));
    const std::size_t colon = label.find(':');
    if (colon != std::string::npos) {
        out.issuer = label.substr(0, colon);
        out.account = label.substr(colon + 1);
        while (!out.account.empty() && out.account[0] == ' ') out.account.erase(0, 1);
    } else {
        out.account = label;
    }
    if (q == std::string::npos) return false;
    std::size_t pos = q + 1;
    while (pos <= uri.size()) {
        std::size_t amp = uri.find('&', pos);
        if (amp == std::string::npos) amp = uri.size();
        const std::string pair = uri.substr(pos, amp - pos);
        const std::size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            const std::string k = lower(pair.substr(0, eq));
            std::string v = url_decode(pair.substr(eq + 1));
            if (k == "secret") {
                if (!crypto::base32_decode(v, out.secret)) return false;
            } else if (k == "digits") {
                out.digits = static_cast<unsigned>(std::strtoul(v.c_str(), nullptr, 10));
            } else if (k == "period") {
                out.period = static_cast<unsigned>(std::strtoul(v.c_str(), nullptr, 10));
            } else if (k == "algorithm") {
                if (!set_algo(v, out)) return false;
            } else if (k == "issuer") {
                out.issuer = v;
            } else if (k == "encoder" && lower(v) == "steam") {
                out.steam = true;
            }
            wipe_string(v);
        }
        pos = amp + 1;
    }
    if (lower(out.issuer) == "steam" && out.steam) out.digits = 5;
    return valid(out);
}

bool from_entry(const Entry& e, Settings& out) {
    out = Settings{};
    if (const Field* f = e.find("otp")) {
        if (f->value.rfind("otpauth://", 0) == 0) return parse_uri(f->value, out);
        // KeePassXC also accepts a bare seed in "otp".
        if (crypto::base32_decode(f->value, out.secret)) return valid(out);
    }
    if (const Field* seed = e.find("TOTP Seed")) {
        if (!crypto::base32_decode(seed->value, out.secret)) return false;
        if (const Field* st = e.find("TOTP Settings")) {
            // "period;digits" where digits may be "S" for Steam.
            const std::size_t semi = st->value.find(';');
            out.period = static_cast<unsigned>(std::strtoul(st->value.c_str(), nullptr, 10));
            if (semi != std::string::npos) {
                const std::string d = st->value.substr(semi + 1);
                if (!d.empty() && (d[0] == 'S' || d[0] == 's')) out.steam = true;
                else out.digits = static_cast<unsigned>(std::strtoul(d.c_str(), nullptr, 10));
            }
            if (out.period == 0) out.period = 30;
        }
        return valid(out);
    }
    bool have = false;
    if (const Field* f = e.find("TimeOtp-Secret-Base32")) have = crypto::base32_decode(f->value, out.secret);
    else if (const Field* f = e.find("TimeOtp-Secret-Hex")) have = crypto::hex_decode(f->value, out.secret);
    else if (const Field* f = e.find("TimeOtp-Secret-Base64")) have = crypto::base64_decode(f->value, out.secret);
    else if (const Field* f = e.find("TimeOtp-Secret")) {
        out.secret.assign(f->value.begin(), f->value.end());
        have = !out.secret.empty();
    }
    if (!have) return false;
    if (const Field* f = e.find("TimeOtp-Length")) out.digits = static_cast<unsigned>(std::strtoul(f->value.c_str(), nullptr, 10));
    if (const Field* f = e.find("TimeOtp-Period")) out.period = static_cast<unsigned>(std::strtoul(f->value.c_str(), nullptr, 10));
    if (const Field* f = e.find("TimeOtp-Algorithm")) {
        if (!set_algo(f->value, out)) return false;
    }
    return valid(out);
}

std::string code(const Settings& s, std::time_t now) {
    if (!valid(s) || now < 0) return {};
    const uint64_t counter = static_cast<uint64_t>(now) / s.period;
    uint8_t msg[8];
    for (int i = 0; i < 8; ++i) msg[i] = static_cast<uint8_t>(counter >> (56 - 8 * i));
    const crypto::HmacAlgo algo = s.algo == Settings::Algo::Sha256   ? crypto::HmacAlgo::Sha256
                                  : s.algo == Settings::Algo::Sha512 ? crypto::HmacAlgo::Sha512
                                                                     : crypto::HmacAlgo::Sha1;
    Bytes mac = crypto::hmac(algo, s.secret.data(), s.secret.size(), msg, sizeof(msg));
    if (mac.size() < 20) return {};
    const unsigned offset = mac.back() & 0x0F;
    uint32_t bin = (uint32_t(mac[offset] & 0x7F) << 24) | (uint32_t(mac[offset + 1]) << 16) |
                   (uint32_t(mac[offset + 2]) << 8) | uint32_t(mac[offset + 3]);
    wipe_vector(mac);
    std::string out;
    if (s.steam) {
        static const char alphabet[] = "23456789BCDFGHJKMNPQRTVWXY";
        for (int i = 0; i < 5; ++i) {
            out.push_back(alphabet[bin % 26]);
            bin /= 26;
        }
        return out;
    }
    uint64_t mod = 1;
    for (unsigned i = 0; i < s.digits; ++i) mod *= 10;
    const uint64_t value = bin % mod;
    out = std::to_string(value);
    while (out.size() < s.digits) out.insert(out.begin(), '0');
    return out;
}

unsigned remaining(const Settings& s, std::time_t now) {
    if (s.period == 0 || now < 0) return 0;
    return s.period - static_cast<unsigned>(static_cast<uint64_t>(now) % s.period);
}

}  // namespace kdbx::totp
