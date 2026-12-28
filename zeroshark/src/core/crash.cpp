#include "core/crash.h"

#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <typeinfo>

#include "core/log.h"

namespace zeroshark::crash {
namespace {

char g_crash_path[512] = {};
void (*g_fatal_hook)() = nullptr;
char g_alt_stack[64 * 1024];

void write_str(int fd, const char* s) {
  if (fd >= 0 && s) (void)!::write(fd, s, std::strlen(s));
}

// Async-signal-safe: open, write, backtrace_symbols_fd and close only.
void dump(const char* reason) {
  const int fd = ::open(g_crash_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  void* frames[64];
  const int n = backtrace(frames, 64);
  for (int out : {fd, log::fd(), static_cast<int>(STDERR_FILENO)}) {
    if (out < 0) continue;
    write_str(out, "FATAL: ");
    write_str(out, reason);
    write_str(out, "\n");
    backtrace_symbols_fd(frames, n, out);
  }
  if (fd >= 0) ::close(fd);
}

void on_fatal_signal(int sig) {
  if (g_fatal_hook) g_fatal_hook();
  const char* name = "signal";
  switch (sig) {
    case SIGSEGV: name = "SIGSEGV (bad memory access)"; break;
    case SIGABRT: name = "SIGABRT (abort)"; break;
    case SIGBUS: name = "SIGBUS"; break;
    case SIGFPE: name = "SIGFPE"; break;
    case SIGILL: name = "SIGILL"; break;
    default: break;
  }
  dump(name);
  // Die with the same signal, so the exit status stays honest.
  signal(sig, SIG_DFL);
  raise(sig);
}

void on_terminate() {
  if (g_fatal_hook) g_fatal_hook();
  static char reason[400];
  std::snprintf(reason, sizeof(reason), "std::terminate");
  if (auto ex = std::current_exception()) {
    try {
      std::rethrow_exception(ex);
    } catch (const std::exception& e) {
      std::snprintf(reason, sizeof(reason), "uncaught exception: %s", e.what());
    } catch (...) {
      std::snprintf(reason, sizeof(reason), "uncaught non-standard exception");
    }
  }
  dump(reason);
  signal(SIGABRT, SIG_DFL);
  std::abort();
}

}  // namespace

void set_fatal_hook(void (*hook)()) { g_fatal_hook = hook; }

void install(const std::string& dir) {
  std::snprintf(g_crash_path, sizeof(g_crash_path), "%s/crash.log", dir.c_str());

  stack_t ss{};
  ss.ss_sp = g_alt_stack;
  ss.ss_size = sizeof(g_alt_stack);
  sigaltstack(&ss, nullptr);

  struct sigaction sa{};
  sa.sa_handler = on_fatal_signal;
  sa.sa_flags = SA_ONSTACK | SA_RESETHAND;
  sigemptyset(&sa.sa_mask);
  for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) sigaction(sig, &sa, nullptr);

  signal(SIGPIPE, SIG_IGN);
  std::set_terminate(on_terminate);

  // Warm up backtrace(): the first call may load libgcc, which is not safe inside a signal handler.
  void* warm[2];
  backtrace(warm, 2);
}

bool last_run_crashed(const std::string& dir, bool consume) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path p = fs::path(dir) / "crash.log";
  if (!fs::exists(p, ec)) return false;
  if (consume) {
    fs::rename(p, fs::path(dir) / "crash-last.log", ec);
    if (ec) fs::remove(p, ec);
  }
  return true;
}

}  // namespace zeroshark::crash
