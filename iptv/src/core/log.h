#pragma once

#include <string>

namespace smartzeros::log {

// Opens the log file (smartzeros.log in `dir`). Safe to call once at start. Without it, logs go to stderr only.
void open(const std::string& dir);

// printf-style logging. Thread safe. Never throws.
void info(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void warn(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void error(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// File descriptor of the log file, or -1. Used by the crash handler (async-signal-safe write).
int fd();

// Removes passwords, tokens and all of an address but its host from text before it is logged.
std::string redact(const std::string& text);

}  // namespace smartzeros::log
