// zerorouter-agent: gives NetworkManager the profiles that zerorouterd plans. NetworkManager lets the person's own
// programs do that, but not a system service, so this runs in the person's session. It ends when the router is off.
// While the router shall start with the Zero, it keeps a service file of its own in the person's home for that.
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/log.h"
#include "ui/link.h"

namespace {
using nlohmann::json;

int nmcli(std::vector<std::string> args, std::string& out) {
  int p[2];
  if (pipe(p) != 0) return -1;
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(p[1], 1), dup2(p[1], 2), close(p[0]), close(p[1]);
    setenv("LC_ALL", "C", 1);
    args.insert(args.begin(), "nmcli");
    std::vector<char*> a;
    for (auto& s : args) a.push_back(s.data());
    a.push_back(nullptr);
    execvp(a[0], a.data());
    _exit(127);
  }
  close(p[1]);
  out.clear();
  char b[4096];
  for (ssize_t n; pid > 0 && (n = read(p[0], b, sizeof(b))) > 0;) out.append(b, static_cast<size_t>(n));
  close(p[0]);
  int status = 0;
  return pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// Only what differs goes and comes again, so that the other ports keep their connections. Returns what went wrong first.
std::string apply(const json& plan, std::map<std::string, json>& done) {
  const auto word = [](const json& a, const char* key) -> std::string {
    for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i] == key) return a[i + 1];
    return "";
  };
  std::map<std::string, json> want;
  for (const auto& a : plan["add"]) want[word(a, "con-name")] = a;
  std::set<std::string> keep;
  for (const auto& [name, a] : want) {
    // A port of a bridge that is made again has to join again.
    const std::string bridge = word(a, "master").empty() ? "" : "zerorouter-" + word(a, "master");
    if (done.count(name) && done[name] == a && (bridge.empty() || (done.count(bridge) && want.count(bridge) && done[bridge] == want[bridge]))) keep.insert(name);
  }
  done.clear();
  std::string out, error;
  if (const int code = nmcli({"-t", "-f", "UUID,NAME", "connection", "show"}, out); code != 0) return code == 127 ? "NetworkManager is missing" : "NetworkManager: " + out.substr(0, out.find('\n'));
  std::stringstream ss(out);
  std::vector<std::string> remove{"connection", "delete"};
  for (std::string l; std::getline(ss, l);) {
    const size_t c = l.find(':');
    if (c == std::string::npos || l.compare(c + 1, 11, "zerorouter-") != 0) continue;
    std::string name;
    for (size_t i = c + 1; i < l.size(); ++i) if (l[i] != '\\' || ++i < l.size()) name += l[i];
    if (keep.count(name)) done[name] = want[name];
    else remove.push_back(l.substr(0, c));
  }
  if (remove.size() > 2) nmcli(remove, out);
  std::set<std::string> fresh;
  for (const auto& a : plan["add"]) {
    const std::string name = word(a, "con-name");
    if (done.count(name)) continue;
    fresh.insert(name);
    if (nmcli(a.get<std::vector<std::string>>(), out) == 0) {
      done[name] = a;
      continue;
    }
    zerorouter::log::error("nmcli: %s", out.c_str());
    if (error.empty()) error = "NetworkManager: " + out.substr(0, out.find('\n'));
  }
  // Without a cable this fails now, and NetworkManager does it by itself later.
  for (const auto& u : plan["up"]) if (fresh.count(u.get<std::string>())) nmcli({"-w", "0", "connection", "up", u.get<std::string>()}, out);
  return error;
}
void start_with_the_zero(bool yes) {
  namespace fs = std::filesystem;
  const char *config = std::getenv("XDG_CONFIG_HOME"), *home = std::getenv("HOME");
  if (!(config && *config) && !(home && *home)) return;
  const fs::path dir = (config && *config ? fs::path(config) : fs::path(home) / ".config") / "systemd/user", file = dir / "zerorouter-agent.service", wanted = dir / "default.target.wants" / file.filename();
  std::error_code ec;
  if (!yes) {
    fs::remove(wanted, ec), fs::remove(file, ec);
    return;
  }
  fs::create_directories(wanted.parent_path(), ec);
  std::ofstream(file) << "# Made by ZeroRouter: Settings > At start\n[Unit]\nDescription=ZeroRouter's helper, gives its port settings to NetworkManager\n"
                         "ConditionPathExists=/usr/share/zerorouter/zerorouter-agent\n\n[Service]\nExecStart=/usr/share/zerorouter/zerorouter-agent\nRestart=on-failure\nRestartSec=3\n\n"
                         "[Install]\nWantedBy=default.target\n";
  if (!fs::is_symlink(wanted, ec)) fs::create_symlink(file, wanted, ec);
  if (ec) zerorouter::log::error("%s: %s", wanted.c_str(), ec.message().c_str());
}
}  // namespace

int main() {
  const auto link = zerorouter::ui::make_socket_link("", 0);
  std::string have;
  std::map<std::string, json> done;  // the profiles that NetworkManager has from us
  for (int lost = 0; lost < 30;) {
    // The answer comes when the plan differs from the one we have.
    const json p = link->call({{"do", "plan"}, {"have", have}});
    if (!p.value("ok", false)) {
      ++lost;
      sleep(1);
      continue;
    }
    lost = 0;
    const std::string error = apply(p, done);
    start_with_the_zero(p.value("boot", false));
    have = p.value("hash", "");
    link->call({{"do", "plan_done"}, {"hash", have}, {"error", error}});
    if (!p.value("on", false)) return 0;
  }
  return 1;
}
