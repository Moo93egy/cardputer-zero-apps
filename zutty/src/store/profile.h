#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zutty {

enum class Kind { Ssh, Telnet, Raw, Serial };

// A saved session: where to connect and how the terminal behaves. Never holds a password.
struct Profile {
  std::string name;
  Kind kind = Kind::Ssh;

  // Network
  std::string host;
  int port = 22;
  std::string user;
  int keepalive = 30;           // seconds, 0: off

  // SSH
  std::string key;              // file name in ~/.ssh, "": try all
  std::string jump;             // user@host:port to go through
  std::string command;          // instead of a login shell
  std::vector<std::string> tunnels;  // "L 8080 localhost:80", "R 9000 localhost:22", "D 1080"
  bool compress = false;
  bool old_devices = false;     // also allow outdated algorithms

  // Serial
  std::string device;           // "": the first USB adapter
  uint32_t baud = 9600;
  int data_bits = 8;
  char parity = 'n';            // n o e m s
  int stop_bits = 1;            // 1, 2 (with 5 data bits: 1.5)
  int flow = 0;                 // 0 none, 1 XON/XOFF, 2 RTS/CTS

  // Terminal
  int font = 2;                 // index into term::kFonts
  bool fixed_size = false;      // 80 x 24 with a moving view, instead of what fits
  std::string scheme = "zutty";
  int charset = 0;              // term::Charset
  int enter = 0;                // 0 CR, 1 CR LF, 2 LF
  bool backspace_h = false;     // Ctrl+H instead of Ctrl+? (127)
  int echo = 0;                 // 0 auto, 1 on, 2 off: show typed text ourselves
  int line_edit = 0;            // 0 auto, 1 on, 2 off: send whole lines
  bool lf_cr = false;           // a line feed also returns to the left
  std::string term = "xterm-256color";
  int log = 0;                  // 0 off, 1 readable text, 2 everything

  std::string title() const;    // the name, or where it goes
  std::string target() const;   // "admin@switch:2222", "ttyUSB0, 9600 8N1"
  std::string line_settings() const;  // "9600 8N1"
};

int default_port(Kind k);
const char* kind_name(Kind k);

// Problems with what was typed; "" when fine.
std::string check(const Profile& p);
bool parse_tunnel(const std::string& s, std::string& flag, std::string& spec);  // "L 8080 host:80" -> "-L", "8080:host:80"

class Store {
 public:
  std::vector<Profile> sessions;
  Profile usb;     // settings for an adapter that was just plugged in
  Profile fresh;   // what a new session starts with: the font and colours used last
  Profile* find(const std::string& name);
  void sort();

  void load(const std::string& path);
  std::string save() const;  // "" when it worked

 private:
  std::string path_;
};

std::string to_json(const Profile& p);
Profile from_json(const std::string& s);

// Sessions in a file made with: regedit, HKEY_CURRENT_USER\Software\SimonTatham\PuTTY\Sessions, Export (UTF-16 or
// ANSI). What can't be used is named in `notes`.
std::vector<Profile> import_putty(const std::string& file, std::vector<std::string>& notes);

}  // namespace zutty
