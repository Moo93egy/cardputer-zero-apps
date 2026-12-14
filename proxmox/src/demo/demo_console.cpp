// The demo console: a pretend shell (termproxy) and a pretend VM text screen (VNC), so the console
// screens can be tried and photographed without a server.
#include <chrono>
#include <cstring>
#include <ctime>
#include <thread>
#include <vector>

#include "demo/demo_font.h"
#include "pve/console.h"

namespace proxzero::pve {
namespace {

std::string host_of(const std::string& path) {
  // nodes/pve1, nodes/pve1/lxc/200, nodes/pve1/qemu/100
  const std::vector<std::pair<int, const char*>> names = {{100, "home-assistant"}, {101, "truenas"}, {102, "win11"},
                                                          {103, "ubuntu-dev"},     {104, "k3s-master"}, {200, "pihole"},
                                                          {201, "jellyfin"},       {202, "nginx-proxy"}, {203, "nextcloud"},
                                                          {204, "wireguard"}};
  const auto slash = path.rfind('/');
  const int id = std::atoi(path.c_str() + slash + 1);
  for (const auto& [k, v] : names) if (k == id) return v;
  const auto a = path.find('/');
  const auto b = path.find('/', a + 1);
  return path.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
}

std::string run_command(const std::string& cmd, const std::string& host, bool node) {
  auto starts = [&](const char* p) { return cmd.rfind(p, 0) == 0; };
  if (cmd.empty()) return "";
  if (cmd == "clear") return "\x1b[H\x1b[2J";
  if (cmd == "pveversion" && node) return "pve-manager/9.1.2/demo (running kernel: 6.17.2-1-pve)\r\n";
  if (cmd == "uptime") return " 14:21:07 up 23 days,  4:02,  1 user,  load average: 0.84, 0.91, 0.77\r\n";
  if (cmd == "hostname") return host + "\r\n";
  if (cmd == "qm list" && node)
    return "      VMID NAME                 STATUS     MEM(MB)    BOOTDISK(GB) PID\r\n"
           "       100 home-assistant       running    4096              32.00 4100\r\n"
           "       101 truenas              running    16384             32.00 4101\r\n"
           "       102 win11                stopped    8192             128.00 0\r\n";
  if (cmd == "pct list" && node)
    return "VMID       Status     Lock         Name\r\n"
           "200        running                 pihole\r\n"
           "201        running                 jellyfin\r\n"
           "204        running                 wireguard\r\n";
  if (cmd == "df -h")
    return "Filesystem            Size  Used Avail Use% Mounted on\r\n"
           "/dev/mapper/pve-root   94G   19G   71G  21% /\r\n"
           "tmpfs                  32G   46M   32G   1% /dev/shm\r\n"
           "/dev/nvme0n1p2        1022M  12M 1011M   2% /boot/efi\r\n";
  if (cmd == "free -h")
    return "               total        used        free      shared  buff/cache   available\r\n"
           "Mem:            62Gi        31Gi        18Gi       112Mi        13Gi        30Gi\r\n"
           "Swap:          8.0Gi       102Mi       7.9Gi\r\n";
  if (cmd == "ls") return "\x1b[1;34mbackup\x1b[0m  notes.txt  \x1b[1;32mupdate.sh\x1b[0m\r\n";
  if (cmd == "cat notes.txt") return "Remember: nightly backups at 03:00 to nas-backup.\r\n";
  if (starts("ping"))
    return "PING 1.1.1.1 (1.1.1.1) 56(84) bytes of data.\r\n64 bytes from 1.1.1.1: icmp_seq=1 ttl=57 time=11.2 ms\r\n"
           "64 bytes from 1.1.1.1: icmp_seq=2 ttl=57 time=10.9 ms\r\n";
  if (cmd == "exit" || cmd == "logout") return "logout\r\n";
  if (cmd == "help")
    return "Demo shell. Try: pveversion, qm list, pct list, uptime, df -h, free -h, ls, clear\r\n";
  return "-bash: " + cmd.substr(0, cmd.find(' ')) + ": command not found\r\n";
}

// ---- pretend VM screen (RFB server side) ----

struct TextScreen {
  static constexpr int kCols = 80, kRows = 25;
  std::vector<std::string> lines = std::vector<std::string>(kRows);
  int row = 0;
  void write(const std::string& s) {
    for (char c : s) {
      if (c == '\n') {
        if (++row >= kRows) {
          lines.erase(lines.begin());
          lines.emplace_back();
          row = kRows - 1;
        }
      } else if (c == '\b') {
        if (!lines[static_cast<size_t>(row)].empty()) lines[static_cast<size_t>(row)].pop_back();
      } else if (static_cast<int>(lines[static_cast<size_t>(row)].size()) < kCols) {
        lines[static_cast<size_t>(row)] += c;
      }
    }
  }
  // RGB565 little endian, 8x16 cells, light grey on black, a blinking-free block cursor.
  std::string render() const {
    const int w = kCols * 8, h = kRows * 16;
    std::string px(static_cast<size_t>(w) * h * 2, '\0');
    const uint16_t fg = 0xAD55;  // light grey
    for (int r = 0; r < kRows; ++r) {
      const std::string& l = lines[static_cast<size_t>(r)];
      for (int c = 0; c <= static_cast<int>(l.size()) && c < kCols; ++c) {
        const bool cursor = r == row && c == static_cast<int>(l.size());
        const char ch = c < static_cast<int>(l.size()) ? l[static_cast<size_t>(c)] : ' ';
        if (!cursor && (ch < 32 || ch > 126 || ch == ' ')) continue;
        for (int y = 0; y < 16; ++y) {
          uint8_t bits = (ch >= 32 && ch <= 126) ? demo::kFont8x16[(ch - 32) * 16 + y] : 0;
          if (cursor && y >= 13) bits = 0xFF;
          for (int x = 0; x < 8; ++x) {
            if (!(bits & (0x80 >> x))) continue;
            const size_t at = (static_cast<size_t>(r * 16 + y) * w + static_cast<size_t>(c * 8 + x)) * 2;
            px[at] = static_cast<char>(fg & 0xff);
            px[at + 1] = static_cast<char>(fg >> 8);
          }
        }
      }
    }
    return px;
  }
};

void put16(std::string& s, uint16_t v) { s += static_cast<char>(v >> 8), s += static_cast<char>(v & 0xff); }
void put32(std::string& s, uint32_t v) { put16(s, static_cast<uint16_t>(v >> 16)), put16(s, static_cast<uint16_t>(v & 0xffff)); }

}  // namespace

void ConsoleSession::run_demo() {
  const std::string host = host_of(path_);
  const bool node = path_.find("/lxc/") == std::string::npos && path_.find("/qemu/") == std::string::npos;
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  if (kind_ == Kind::Terminal) {
    const std::string prompt = "\x1b[1;32mroot@" + host + "\x1b[0m:\x1b[1;34m~\x1b[0m# ";
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (node) {
        in_ += "Linux " + host + " 6.17.2-1-pve #1 SMP PREEMPT_DYNAMIC PMX 6.17.2-1 x86_64\r\n\r\n"
               "The programs included with the Debian GNU/Linux system are free software.\r\n"
               "Last login: Sat Dec 13 09:12:44 2026 from 192.168.1.50\r\n";
      } else {
        in_ += "\r\nDebian GNU/Linux 13 " + host + " tty1\r\n\r\n" + host + " login: root (automatic login)\r\n\r\n";
      }
      in_ += prompt;
    }
    state_ = State::Open;
    std::string line;
    while (!stop_) {
      std::string got;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        // out_ holds "0:<len>:<data>" frames.
        while (!out_.empty()) {
          const auto a = out_.find(':');
          const auto b = out_.find(':', a + 1);
          if (out_[0] != '0' || a == std::string::npos || b == std::string::npos) {
            out_.clear();
            break;
          }
          const size_t len = static_cast<size_t>(std::atoi(out_.c_str() + a + 1));
          got += out_.substr(b + 1, len);
          out_.erase(0, b + 1 + len);
        }
      }
      std::string echo;
      for (char c : got) {
        if (c == '\r' || c == '\n') {
          echo += "\r\n" + run_command(line, host, node);
          if (line == "exit" || line == "logout") {
            std::lock_guard<std::mutex> lock(mutex_);
            in_ += echo;
            error_ = "The shell ended";
            state_ = State::Closed;
            return;
          }
          line.clear();
          echo += prompt;
        } else if (c == 0x7f || c == 0x08) {
          if (!line.empty()) {
            line.pop_back();
            echo += "\b \b";
          }
        } else if (c == 0x03) {
          line.clear();
          echo += "^C\r\n" + prompt;
        } else if (c == 0x0c) {
          echo += "\x1b[H\x1b[2J" + prompt + line;
        } else if (static_cast<unsigned char>(c) >= 32 && c != 0x1b) {
          line += c;
          echo += c;
        }
      }
      if (!echo.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        in_ += echo;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    state_ = State::Closed;
    return;
  }

  // VNC: speak the server side of RFB 3.8 with no authentication.
  TextScreen screen;
  const bool windows = host == "win11";
  if (windows) {
    screen.write("\n\n\n                      Windows Boot Manager\n\n  Windows failed to start. (demo)\n");
  } else {
    screen.write("Debian GNU/Linux 13 " + host + " tty1\n\n" + host + " login: root\nPassword:\n");
    screen.write("Linux " + host + " 6.12.57+deb13-amd64 #1 SMP PREEMPT_DYNAMIC x86_64\n\n");
    screen.write("Last login: Fri Dec 12 21:04:10 CET 2026 on tty1\n");
    screen.write("root@" + host + ":~# ");
  }
  std::string from_client;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    vnc_password_.clear();
    in_ += "RFB 003.008\n";
  }
  state_ = State::Open;
  enum { Version, SecType, Init, Normal } phase = Version;
  bool want_frame = false, dirty = true;
  std::string line;
  while (!stop_) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      from_client += out_;
      out_.clear();
    }
    std::string reply;
    bool progressed = true;
    while (progressed) {
      progressed = false;
      if (phase == Version && from_client.size() >= 12) {
        from_client.erase(0, 12);
        reply += std::string("\x01\x01", 2);  // one type: None
        phase = SecType;
        progressed = true;
      } else if (phase == SecType && from_client.size() >= 1) {
        from_client.erase(0, 1);
        put32(reply, 0);  // OK
        phase = Init;
        progressed = true;
      } else if (phase == Init && from_client.size() >= 1) {
        from_client.erase(0, 1);
        put16(reply, TextScreen::kCols * 8);
        put16(reply, TextScreen::kRows * 16);
        const uint8_t pf[16] = {32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0};
        reply.append(reinterpret_cast<const char*>(pf), 16);
        const std::string name = "VM " + host;
        put32(reply, static_cast<uint32_t>(name.size()));
        reply += name;
        phase = Normal;
        progressed = true;
      } else if (phase == Normal && !from_client.empty()) {
        const uint8_t t = static_cast<uint8_t>(from_client[0]);
        size_t need = 0;
        if (t == 0) need = 20;
        else if (t == 2) need = from_client.size() >= 4 ? 4 + 4 * ((uint8_t(from_client[2]) << 8) | uint8_t(from_client[3])) : 4;
        else if (t == 3) need = 10;
        else if (t == 4) need = 8;
        else if (t == 5) need = 6;
        else if (t == 6) need = from_client.size() >= 8 ? 8 + ((uint8_t(from_client[6]) << 8) | uint8_t(from_client[7])) : 8;
        else {
          from_client.clear();
          break;
        }
        if (from_client.size() < need) break;
        if (t == 3) {
          want_frame = true;
          if (from_client[1] == 0) dirty = true;
        } else if (t == 4 && from_client[1] == 1) {
          const uint32_t ks = (uint32_t(uint8_t(from_client[4])) << 24) | (uint32_t(uint8_t(from_client[5])) << 16) |
                              (uint32_t(uint8_t(from_client[6])) << 8) | uint8_t(from_client[7]);
          if (ks == 0xff0d) {
            std::string out = run_command(line, host, false);
            std::string cleaned;
            for (char c : out) if (c != '\r' && c != '\x1b') cleaned += c;
            if (line == "clear") {
              screen = TextScreen();
              screen.write("root@" + host + ":~# ");
            } else {
              screen.write("\n" + cleaned + "root@" + host + ":~# ");
            }
            line.clear();
          } else if (ks == 0xff08) {
            if (!line.empty()) line.pop_back(), screen.write("\b");
          } else if (ks >= 32 && ks < 127) {
            line += static_cast<char>(ks);
            screen.write(std::string(1, static_cast<char>(ks)));
          }
          dirty = true;
        }
        from_client.erase(0, need);
        progressed = true;
      }
    }
    if (phase == Normal && want_frame && dirty) {
      reply += '\0';
      reply += '\0';
      put16(reply, 1);
      put16(reply, 0), put16(reply, 0);
      put16(reply, TextScreen::kCols * 8), put16(reply, TextScreen::kRows * 16);
      put32(reply, 0);  // raw
      reply += screen.render();
      want_frame = false;
      dirty = false;
    }
    if (!reply.empty()) {
      std::lock_guard<std::mutex> lock(mutex_);
      in_ += reply;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  state_ = State::Closed;
}

}  // namespace proxzero::pve
