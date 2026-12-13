#pragma once

#include <cstdint>
#include <ctime>
#include <string>

namespace podshelf {

// "1:02:03" or "2:03". Negative or unknown values give "--:--".
std::string format_clock(double seconds);
// "1h 2m" or "12m" or "45s". Used in lists where space is short.
std::string format_length(double seconds);
// "3 Dec 2026", or "" for 0.
std::string format_date(std::time_t t);

// itunes:duration: "3600", "1:00:00", "59:59". Returns 0 when unknown.
double parse_duration(const std::string& s);
// RFC 822 dates from RSS ("Tue, 03 Dec 2026 10:00:00 GMT", also +0100 zones). Returns 0 on failure.
std::time_t parse_rfc822(const std::string& s);
// ISO 8601 ("2026-12-03T10:00:00Z") or epoch milliseconds as text. Returns 0 on failure.
std::time_t parse_iso8601(const std::string& s);

// Removes HTML tags, decodes the common entities and folds whitespace.
std::string strip_html(const std::string& html);
std::string trim(const std::string& s);
std::string to_lower(std::string s);
bool starts_with(const std::string& s, const std::string& prefix);
std::string url_encode(const std::string& s);
// Joins a server base ("http://host:13378/") and a path ("/api/x") with exactly one slash.
std::string join_url(const std::string& base, const std::string& path);
// Adds http:// when the user typed a bare host. Removes a trailing slash.
std::string normalize_server(const std::string& typed);

}  // namespace podshelf
