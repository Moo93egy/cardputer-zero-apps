#pragma once

#include <ctime>
#include <string>

namespace proxzero::fmt {

// 1536 -> "1.5 KiB" (binary units, like the Proxmox web UI).
std::string bytes(double b);
// Bytes per second -> "1.2 MB/s" (decimal units for network rates).
std::string rate(double bytes_per_s);
// 0.256 -> "26%" (`ratio` 0..1), decimals as asked.
std::string percent(double ratio, int decimals = 0);
// Seconds -> "3d 4h", "5h 02m", "4m 10s".
std::string duration(long long seconds);
// A time -> "14:05" today, "Mon 14:05" this week, "2026-12-01" older.
std::string when(time_t t, bool clock_24h = true);
// A time -> "2026-12-01 14:05".
std::string date_time(time_t t);
// Seconds since -> "5 min ago".
std::string ago(time_t t, time_t now);
// Cuts to n characters (UTF-8 safe), adding "…".
std::string ellipsize(const std::string& s, size_t n);

}  // namespace proxzero::fmt
