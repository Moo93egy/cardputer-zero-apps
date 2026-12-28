// Runs ssh and its helpers in a terminal of their own. The system's OpenSSH does the cryptography, checks host keys
// and asks for passwords, which therefore go straight to it.
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <mutex>
#include <set>
#include <sstream>

#include "core/files.h"
#include "core/log.h"
#include "net/link.h"

extern char** environ;

namespace zutty::net {
namespace {

class ProgramLink : public Link {
 public:
  ProgramLink(std::vector<std::string> argv, std::string term, int cols, int rows) : argv_(std::move(argv)), term_(std::move(term)) {
    cols_ = cols;
    rows_ = rows;
    start();
  }
  ~ProgramLink() override { stop(); }

 protected:
  int open_fd(std::string& error) override {
    const int fd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);
    char name[64];
    if (fd < 0 || grantpt(fd) != 0 || unlockpt(fd) != 0 || ptsname_r(fd, name, sizeof name) != 0) {
      error = "No terminal: " + strerror_text(errno);
      if (fd >= 0) close(fd);
      return -1;
    }
    set_size(fd);
    std::vector<std::string> env = {"TERM=" + term_};
    for (char** e = environ; *e; ++e)
      if (std::string v = *e; v.rfind("TERM=", 0) != 0 && v.rfind("SSH_ASKPASS", 0) != 0) env.push_back(std::move(v));
    std::vector<char*> envp, args;
    for (auto& v : env) envp.push_back(v.data());
    for (auto& v : argv_) args.push_back(v.data());
    envp.push_back(nullptr);
    args.push_back(nullptr);

    posix_spawn_file_actions_t act;
    posix_spawnattr_t attr;
    posix_spawn_file_actions_init(&act);
    posix_spawnattr_init(&attr);
    // In a new session the first terminal that is opened becomes its own.
    posix_spawn_file_actions_addopen(&act, 0, name, O_RDWR, 0);
    posix_spawn_file_actions_adddup2(&act, 0, 1);
    posix_spawn_file_actions_adddup2(&act, 0, 2);
    sigset_t all, none;
    sigfillset(&all);
    sigemptyset(&none);
    posix_spawnattr_setsigdefault(&attr, &all);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
    const int e = posix_spawnp(&pid_, args[0], &act, &attr, args.data(), envp.data());
    posix_spawn_file_actions_destroy(&act);
    posix_spawnattr_destroy(&attr);
    if (e != 0) {
      pid_ = -1;
      close(fd);
      error = e == ENOENT ? argv_[0] + " is not installed. Over SSH run: sudo apt install openssh-client" : argv_[0] + ": " + strerror_text(e);
      return -1;
    }
    return fd;
  }

  void on_resize(int, int) override { set_size(fd_); }

  std::string on_end(int) override {
    if (pid_ <= 0) return "";
    if (quit_) kill(pid_, SIGHUP);
    int status = 0;
    for (int i = 0; waitpid(pid_, &status, WNOHANG) == 0; ++i) {
      if (i == 40) kill(pid_, SIGHUP);
      if (i == 80) kill(pid_, SIGKILL);
      usleep(25000);
    }
    pid_ = -1;
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0) return argv_[0] + " ended with code " + std::to_string(WEXITSTATUS(status));
    if (WIFSIGNALED(status)) return argv_[0] + " was stopped (signal " + std::to_string(WTERMSIG(status)) + ")";
    return "";
  }

 private:
  void set_size(int fd) {
    winsize w{};
    w.ws_col = static_cast<unsigned short>(cols_);
    w.ws_row = static_cast<unsigned short>(rows_);
    ioctl(fd, TIOCSWINSZ, &w);
  }
  std::vector<std::string> argv_;
  std::string term_;
  pid_t pid_ = -1;
};

// Those of `wanted` that this ssh still knows: one unknown name would make it refuse to start.
std::string known(const char* what, const std::string& wanted) {
  std::string out, all;
  run({"ssh", "-Q", what}, all);
  std::istringstream have(all), want(wanted);
  std::set<std::string> names;
  std::string s;
  while (have >> s) names.insert(s);
  while (want >> s)
    if (names.count(s)) out += (out.empty() ? "" : ",") + s;
  return out;
}

const std::vector<std::string>& outdated_options() {
  static std::vector<std::string> o;
  static std::once_flag once;
  std::call_once(once, [] {
    const auto add = [&](const char* option, const char* what, const char* names) {
      if (const std::string k = known(what, names); !k.empty()) o.push_back("-o"), o.push_back(std::string(option) + "=+" + k);
    };
    add("KexAlgorithms", "kex", "diffie-hellman-group-exchange-sha1 diffie-hellman-group14-sha1 diffie-hellman-group1-sha1");
    add("HostKeyAlgorithms", "key", "ssh-rsa ssh-dss");
    add("PubkeyAcceptedAlgorithms", "key", "ssh-rsa ssh-dss");
    add("Ciphers", "cipher", "aes128-cbc aes192-cbc aes256-cbc 3des-cbc");
    add("MACs", "mac", "hmac-sha1 hmac-sha1-96 hmac-md5 hmac-md5-96");
  });
  return o;
}

}  // namespace

std::string ssh_dir() {
  if (const char* e = getenv("ZUTTY_SSH_DIR"); e && *e) return e;  // tests
  const passwd* p = getpwuid(getuid());  // where ssh itself looks, whatever $HOME says
  return (p && p->pw_dir ? std::string(p->pw_dir) : home_dir()) + "/.ssh";
}

std::vector<std::string> ssh_command(const Profile& p, const std::string& user) {
  // -e none: no hidden ~ commands, as in PuTTY.
  std::vector<std::string> a = {"ssh", "-e", "none", "-p", std::to_string(p.port), "-o", "ConnectTimeout=15"};
  const auto option = [&](const std::string& o) { a.push_back("-o"), a.push_back(o); };
  if (getenv("ZUTTY_SSH_DIR")) option("UserKnownHostsFile=" + ssh_dir() + "/known_hosts");
  if (p.keepalive > 0) option("ServerAliveInterval=" + std::to_string(p.keepalive)), option("ServerAliveCountMax=3");
  if (p.compress) a.push_back("-C");
  if (!p.key.empty()) {
    a.push_back("-i"), a.push_back(p.key[0] == '/' ? p.key : ssh_dir() + "/" + p.key);
    option("IdentitiesOnly=yes");
  }
  if (!p.jump.empty()) a.push_back("-J"), a.push_back(p.jump);
  for (const auto& t : p.tunnels) {
    std::string flag, spec;
    if (parse_tunnel(t, flag, spec)) a.push_back(flag), a.push_back(spec);
  }
  if (p.old_devices) a.insert(a.end(), outdated_options().begin(), outdated_options().end());
  if (!user.empty()) a.push_back("-l"), a.push_back(user);
  if (!p.command.empty()) a.push_back("-t");
  a.push_back("--");
  a.push_back(p.host);
  if (!p.command.empty()) a.push_back(p.command);
  return a;
}

std::unique_ptr<Link> run_program(const std::vector<std::string>& argv, const std::string& term, int cols, int rows) {
  return std::make_unique<ProgramLink>(argv, term, cols, rows);
}

}  // namespace zutty::net
