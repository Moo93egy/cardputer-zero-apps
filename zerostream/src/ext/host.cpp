#include "ext/host.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>

#include "core/log.h"

extern char** environ;

namespace zerostream::ext {
namespace {

namespace fs = std::filesystem;
using media::ErrorKind;
using media::Result;

bool exists(const std::string& path) {
  std::error_code ec;
  return fs::exists(path, ec);
}

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

// The folder with the runtime's jars.
std::string runtime_dir() {
  for (const std::string& d : {env("ZEROSTREAM_RUNTIME"), std::string("/usr/share/zerostream/runtime")}) {
    if (!d.empty() && exists(d)) return d;
  }
  return {};
}

std::string java() {
  const std::string e = env("ZEROSTREAM_JAVA");
  if (!e.empty()) return e;
  for (const char* p : {"/usr/lib/jvm/java-21-openjdk-arm64/bin/java", "/usr/bin/java"}) if (exists(p)) return p;
  return {};
}

int run(const std::vector<std::string>& args) {
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_addopen(&files, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&files, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid = -1;
  const int rc = posix_spawnp(&pid, argv[0], &files, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&files);
  if (rc != 0) return -1;
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::vector<std::string> sandbox(const std::string& data) {
  std::vector<std::string> a = {"bwrap", "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", "--tmpfs", "/run"};
  // Name lookup needs these when they are links into /run.
  for (const char* p : {"/run/systemd/resolve", "/run/NetworkManager", "/run/resolvconf"}) a.insert(a.end(), {"--ro-bind-try", p, p});
  for (const char* p : {"/home", "/root", "/media", "/mnt", "/var"}) if (exists(p)) a.insert(a.end(), {"--tmpfs", p});
  const std::string runtime = runtime_dir();
  a.insert(a.end(), {"--ro-bind", runtime, runtime, "--ro-bind", data, data, "--unshare-pid", "--unshare-ipc", "--new-session", "--die-with-parent",
                     "--clearenv", "--setenv", "HOME", "/tmp", "--setenv", "LANG", "C.UTF-8"});
  // Proxy settings, trust stores: only what Java itself reads.
  for (const char* name : {"JAVA_TOOL_OPTIONS"}) if (!env(name).empty()) a.insert(a.end(), {"--setenv", name, env(name)});
  a.push_back("--");
  return a;
}

int ms_left(std::chrono::steady_clock::time_point until) {
  const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
  return static_cast<int>(std::max<long long>(0, left));
}

}  // namespace

std::string Host::missing() {
  if (java().empty()) return "Extensions need Java: sudo apt install openjdk-21-jre-headless";
  if (runtime_dir().empty()) return "The part that runs extensions is not installed";
  if (!sandboxed() && env("ZEROSTREAM_NO_SANDBOX").empty()) return "Extensions need a sandbox: sudo apt install bubblewrap";
  return {};
}

bool Host::sandboxed() {
  static const bool ok = env("ZEROSTREAM_NO_SANDBOX").empty() && run({"bwrap", "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc", "--unshare-pid", "true"}) == 0;
  return ok;
}

Host::~Host() { stop(); }

void Host::set_jars(std::vector<std::string> jars) {
  std::lock_guard<std::mutex> lock(mutex_);
  jars_ = std::move(jars);
  stop_locked();
}

void Host::stop() {
  std::lock_guard<std::mutex> lock(mutex_);
  stop_locked();
}

void Host::interrupt() {
  const pid_t pid = pid_;
  if (pid > 0) kill(-pid, SIGKILL);
}

void Host::stop_if_idle(int seconds) {
  std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
  if (lock.owns_lock() && pid_ > 0 && std::time(nullptr) - used_ > seconds) stop_locked();
}

void Host::stop_locked() {
  if (pid_ <= 0) return;
  log::info("extensions: stopping");
  // Its own process group: the sandbox and Java go together.
  kill(-pid_, SIGKILL);
  while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {
  }
  // Behind the sandbox Java ends a little later. Its end of the socket closes once its memory is free, which the video needs.
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  char rest[4096];
  for (pollfd p{out_, POLLIN, 0}; poll(&p, 1, ms_left(until)) > 0;)
    if (const ssize_t n = read(out_, rest, sizeof rest); n == 0 || (n < 0 && errno != EINTR)) break;
  close(in_);
  close(out_);
  pid_ = -1;
  in_ = out_ = -1;
  buffer_.clear();
  loaded_ = nullptr;
}

Result<bool> Host::start_locked() {
  using R = Result<bool>;
  if (pid_ > 0) return R::of(true);
  if (const std::string why = missing(); !why.empty()) return R::fail(ErrorKind::Source, why);
  std::vector<std::string> args;
  // When memory runs out, the extensions go first: before the player, which has 800.
  if (exists("/usr/bin/choom")) args = {"/usr/bin/choom", "-n", "900", "--"};
  if (sandboxed()) {
    const auto box = sandbox(data_);
    args.insert(args.end(), box.begin(), box.end());
  } else {
    log::warn("extensions: no sandbox here");
  }
  const std::string runtime = runtime_dir();
  args.push_back(java());
  // Small and quick to start rather than fast in the long run: the Zero has 352 MB for everything.
  for (const char* a : {"-Xmx72m", "-Xms8m", "-Xss512k", "-XX:+UseSerialGC", "-XX:TieredStopAtLevel=1", "-XX:ReservedCodeCacheSize=24m",
                        "-XX:MaxMetaspaceSize=64m", "-XX:MinHeapFreeRatio=10", "-XX:MaxHeapFreeRatio=20", "-XX:-UsePerfData", "-Xshare:auto",
                        "-Djava.net.preferIPv4Stack=true"})
    args.emplace_back(a);
  args.insert(args.end(), {"-Djava.io.tmpdir=/tmp", "-cp", runtime + "/lib/*", "zerostream.HostKt"});

  const auto began = std::chrono::steady_clock::now();
  const auto took = [began] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
  // Sockets rather than pipes: send() can say no to SIGPIPE when Java is gone.
  int in[2], out[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, in) != 0) return R::fail(ErrorKind::Source, "Could not start the extensions");
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, out) != 0) {
    close(in[0]);
    close(in[1]);
    return R::fail(ErrorKind::Source, "Could not start the extensions");
  }
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_adddup2(&files, in[1], 0);
  posix_spawn_file_actions_adddup2(&files, out[1], 1);
  posix_spawn_file_actions_addopen(&files, 2, (data_ + "/extensions.log").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&attr, 0);
  pid_t pid = -1;
  const int rc = posix_spawnp(&pid, argv[0], &files, &attr, argv.data(), environ);
  posix_spawnattr_destroy(&attr);
  posix_spawn_file_actions_destroy(&files);
  close(in[1]);
  close(out[1]);
  pid_ = pid;
  in_ = in[0];
  out_ = out[0];
  used_ = std::time(nullptr);
  if (rc != 0) {
    pid_ = -1;
    close(in_);
    close(out_);
    return R::fail(ErrorKind::Source, std::string("Could not start the extensions: ") + std::strerror(rc));
  }
  std::string ready;
  if (!read_line_locked(ready, 60000)) {
    stop_locked();
    return R::fail(ErrorKind::Source, "The extensions did not start (see extensions.log)");
  }
  const double java_s = took();
  auto r = exchange_locked({{"cmd", "load"}, {"jars", jars_}}, 90000);
  if (!r.ok()) return R::fail(r.error);
  loaded_ = std::move(r.value);
  log::info("extensions: started, %zu sources (Java %.1f s, extensions %.1f s)", jarr(loaded_, "providers").size(), java_s, took() - java_s);
  return R::of(true);
}

bool Host::read_line_locked(std::string& line, int timeout_ms) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  for (;;) {
    const size_t end = buffer_.find('\n');
    if (end != std::string::npos) {
      line = buffer_.substr(0, end);
      buffer_.erase(0, end + 1);
      return true;
    }
    pollfd p{out_, POLLIN, 0};
    const int rc = poll(&p, 1, ms_left(until));
    if (rc < 0 && errno == EINTR) continue;
    if (rc <= 0) return false;
    char chunk[16384];
    const ssize_t n = read(out_, chunk, sizeof(chunk));
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0 || buffer_.size() > 32 * 1024 * 1024) return false;
    buffer_.append(chunk, static_cast<size_t>(n));
  }
}

Result<json> Host::exchange_locked(json message, int timeout_ms) {
  using R = Result<json>;
  const int id = ++next_id_;
  message["id"] = id;
  const std::string text = message.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
  for (size_t at = 0; at < text.size();) {
    const ssize_t n = send(in_, text.data() + at, text.size() - at, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) {
      stop_locked();
      return R::fail(ErrorKind::Source, "The extension stopped unexpectedly");
    }
    at += static_cast<size_t>(n);
  }
  std::string line;
  if (!read_line_locked(line, timeout_ms)) {
    siginfo_t gone{};
    const bool died = waitid(P_PID, static_cast<id_t>(pid_.load()), &gone, WEXITED | WNOHANG | WNOWAIT) == 0 && gone.si_pid == pid_;
    stop_locked();
    return R::fail(ErrorKind::Source, died ? "The extension stopped unexpectedly (out of memory?)" : "The source took too long to answer");
  }
  used_ = std::time(nullptr);
  json answer = json::parse(line, nullptr, false);
  if (!answer.is_object() || jint(answer, "id") != id) {
    stop_locked();
    return R::fail(ErrorKind::Parse, "The extension gave a wrong answer");
  }
  if (!jbool(answer, "ok")) return R::fail(ErrorKind::Source, jstr(answer, "error"));
  return R::of(std::move(answer));
}

Result<json> Host::request(json message, int timeout_ms) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (auto r = start_locked(); !r.ok()) return Result<json>::fail(r.error);
  return exchange_locked(std::move(message), timeout_ms);
}

Result<json> Host::loaded() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (auto r = start_locked(); !r.ok()) return Result<json>::fail(r.error);
  return Result<json>::of(loaded_);
}

}  // namespace zerostream::ext
