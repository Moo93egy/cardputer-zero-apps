#pragma once

#include <string>

namespace beyond::log {

// Opens the log file (beyond-earth.log in `dir`). Safe to call once at start. Without it, logs go to stderr only.
void open(const std::string& dir);

// printf-style logging. Thread safe. Never throws.
void info(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void warn(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void error(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// File descriptor of the log file, or -1. Used by the crash handler (async-signal-safe write).
int fd();

}  // namespace beyond::log
