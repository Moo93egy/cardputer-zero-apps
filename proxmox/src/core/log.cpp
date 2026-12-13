#include "core/log.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace proxzero::log {
namespace {

constexpr off_t kMaxLogBytes = 256 * 1024;

std::mutex g_mutex;
int g_fd = -1;

void write_line(const char* level, const char* fmt, va_list ap) {
  char msg[1024];
  vsnprintf(msg, sizeof(msg), fmt, ap);
  const std::string clean = redact(msg);

  char stamp[32];
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_r(&t, &tm);
  std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);

  char line[1200];
  const int n = std::snprintf(line, sizeof(line), "%s %s %s\n", stamp, level, clean.c_str());
  if (n <= 0) return;
  const size_t len = static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line) - 1;

  std::lock_guard<std::mutex> lock(g_mutex);
  (void)!::write(STDERR_FILENO, line, len);
  if (g_fd >= 0) (void)!::write(g_fd, line, len);
}

}  // namespace

void open(const std::string& dir) {
  const std::string path = dir + "/proxzero.log";
  // Keep the file small: start fresh when it grew too big.
  struct stat st{};
  int flags = O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC;
  if (::stat(path.c_str(), &st) == 0 && st.st_size > kMaxLogBytes) flags |= O_TRUNC;
  const int fd = ::open(path.c_str(), flags, 0600);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_fd >= 0) ::close(g_fd);
  g_fd = fd;
}

int fd() { return g_fd; }

void info(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  write_line("I", fmt, ap);
  va_end(ap);
}

void warn(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  write_line("W", fmt, ap);
  va_end(ap);
}

void error(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  write_line("E", fmt, ap);
  va_end(ap);
}

std::string redact(const std::string& text) {
  std::string out = text;
  for (const char* key : {"PVEAuthCookie=", "PVEAPIToken=", "password=", "CSRFPreventionToken: ", "\"ticket\":\"", "vncticket=", "\"password\":\""}) {
    size_t pos = 0;
    const std::string k = key;
    while ((pos = out.find(k, pos)) != std::string::npos) {
      size_t start = pos + k.size();
      size_t end = start;
      while (end < out.size() && out[end] != '&' && out[end] != '"' && out[end] != ' ' && out[end] != '\n') ++end;
      out.replace(start, end - start, "***");
      pos = start + 3;
    }
  }
  return out;
}

}  // namespace proxzero::log
