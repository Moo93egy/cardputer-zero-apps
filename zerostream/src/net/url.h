#pragma once

#include <optional>
#include <string>
#include <vector>

namespace zerostream::net {

// Percent-encodes a query value (RFC 3986 unreserved characters stay).
std::string url_encode(const std::string& value);

// Turns what the person typed ("192.168.1.5", "jf.example.com", "https://x/jellyfin/") into the
// addresses worth trying, most likely first. Returns an empty list for text that cannot be an
// address. Never throws.
std::vector<std::string> candidate_addresses(const std::string& typed);

// Trims spaces and a trailing slash.
std::string normalize_base(const std::string& url);

// Parses a port number. nullopt for anything that is not 1..65535 (no exceptions, unlike stoi).
std::optional<int> parse_port(const std::string& text);

}  // namespace zerostream::net
