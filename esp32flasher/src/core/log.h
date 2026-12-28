#pragma once

#include <string>

namespace esp32flasher::log {

// Opens the log file (esp32flasher.log in `dir`). Safe to call once at start. Without it, logs go to stderr only.
void open(const std::string& dir);

// printf-style logging. Thread safe. Never throws.
void info(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void warn(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void error(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// File descriptor of the log file, or -1. Used by the crash handler (async-signal-safe write).
int fd();

// Removes tickets, API tokens and passwords from text before it is logged.
std::string redact(const std::string& text);

}  // namespace esp32flasher::log
