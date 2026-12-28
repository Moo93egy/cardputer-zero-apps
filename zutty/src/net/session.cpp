#include "net/session.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <ctime>
#include <filesystem>

#include "core/files.h"

namespace zutty::net {
namespace {

constexpr size_t kMaxLog = 256u << 20;

// Closing can take a moment (a name lookup, ssh saying goodbye), so it never happens on the user's time.
void bury(std::unique_ptr<Link> l) {
  if (l) std::thread([p = std::shared_ptr<Link>(std::move(l))]() mutable { p.reset(); }).detach();
}

}  // namespace

Session::Session(Profile p, int cols, int rows) : profile(std::move(p)), screen(cols, rows) { begin(); }

Session::Session(std::string title, std::vector<std::string> argv, int cols, int rows) : screen(cols, rows), helper_(std::move(argv)), title_(std::move(title)) {
  begin();
}

Session::~Session() {
  stop_log();
  bury(std::move(link_));
}

void Session::begin() {
  screen.charset = static_cast<term::Charset>(profile.charset);
  screen.lf_does_cr = profile.lf_cr;
  tail_.clear();
  typed_.clear();
  if (!helper_.empty()) {
    link_ = run_program(helper_, "xterm-256color", screen.cols(), screen.rows());
    return;
  }
  if (profile.kind == Kind::Ssh && profile.user.empty()) {
    asking_ = true;
    screen.feed("login as: ");
    return;
  }
  connect(profile.user);
}

void Session::connect(const std::string& user) {
  link_ = open_link(profile, user, screen.cols(), screen.rows());
}

void Session::reconnect() {
  bury(std::move(link_));
  asking_ = false;
  if (screen.cursor_x() > 0) screen.feed("\r\n");
  screen.feed("\x1b[!p\x1b[?1049l\x1b[?2004l");
  begin();
}

void Session::close() { bury(std::move(link_)); }

SerialLink* Session::serial() { return dynamic_cast<SerialLink*>(link_.get()); }
bool Session::closed() const { return !asking_ && (!link_ || link_->state() == Link::State::Closed); }
std::string Session::error() const { return link_ ? link_->error() : ""; }

void Session::pump() {
  if (!link_) return;
  const std::string in = link_->take();
  if (in.empty()) return;
  log(in);
  tail_ += in;
  if (tail_.size() > 6000) tail_.erase(0, tail_.size() - 4000);
  screen.feed(in);
  if (const std::string r = screen.take_reply(); !r.empty()) link_->send(r);
}

bool Session::local_echo() const {
  if (profile.echo) return profile.echo == 1;
  return link_ && !link_->remote_echo();
}
bool Session::local_edit() const {
  if (profile.line_edit) return profile.line_edit == 1;
  return link_ && !link_->remote_echo();
}

std::string Session::enter_bytes() const {
  if (is_helper() || profile.kind == Kind::Ssh) return "\r";
  if (profile.kind == Kind::Telnet && profile.enter == 0) return "\r\n";  // the Telnet new line
  static const char* const e[] = {"\r", "\r\n", "\n"};
  // A whole line sent to a raw port ends with CR LF, as in PuTTY.
  return profile.enter == 0 && profile.kind == Kind::Raw && local_edit() ? "\r\n" : e[profile.enter];
}

void Session::transmit(const std::string& bytes) {
  if (link_) link_->send(bytes);
}

// Typing on a line that is kept here until Enter.
void Session::edit_key(char32_t c) {
  const bool show = asking_ || local_echo();
  const auto rub = [&] {
    while (!typed_.empty() && (typed_.back() & 0xC0) == 0x80) typed_.pop_back();
    if (!typed_.empty()) typed_.pop_back();
    if (show) screen.feed("\b \b");
  };
  if (c == '\r') {
    if (show) screen.feed("\r\n");
    std::string line;
    line.swap(typed_);
    if (asking_) {
      if (line.empty() || line[0] == '-') return screen.feed("login as: ");
      asking_ = false;
      connect(line);
    } else {
      transmit(line + enter_bytes());
    }
  } else if (c == 127) {
    if (!typed_.empty()) rub();
  } else if (c == 21) {
    while (!typed_.empty()) rub();
  } else if (c >= 32) {
    std::string s;
    term::append_utf8(s, c);
    typed_ += s;
    if (show) screen.feed(s);
  } else if (!asking_) {
    transmit(std::string(1, static_cast<char>(c)));  // Ctrl+C and friends go at once
  }
}

void Session::type(char32_t c) {
  if (asking_ || local_edit()) return edit_key(c);
  std::string s;
  if (c == 0) s.assign(1, '\0');
  else if (c < 0x100 && c >= 0x80 && profile.charset) s.assign(1, static_cast<char>(c));
  else term::append_utf8(s, c);
  if (local_echo() && c >= 32) screen.feed(s);
  transmit(s);
}

void Session::key(TermKey k) {
  if (asking_ || local_edit()) {
    if (k == TermKey::Enter) edit_key('\r');
    if (k == TermKey::Backspace) edit_key(127);
    if (k == TermKey::Tab && !asking_) edit_key(9);
    if (k == TermKey::Esc && !asking_) edit_key(27);
    return;
  }
  const auto arrow = [&](char c) { return std::string(screen.app_cursor_keys() ? "\x1bO" : "\x1b[") + c; };
  std::string s;
  switch (k) {
    case TermKey::Up: s = arrow('A'); break;
    case TermKey::Down: s = arrow('B'); break;
    case TermKey::Right: s = arrow('C'); break;
    case TermKey::Left: s = arrow('D'); break;
    case TermKey::Home: s = "\x1b[1~"; break;
    case TermKey::Insert: s = "\x1b[2~"; break;
    case TermKey::Delete: s = "\x1b[3~"; break;
    case TermKey::End: s = "\x1b[4~"; break;
    case TermKey::PageUp: s = "\x1b[5~"; break;
    case TermKey::PageDown: s = "\x1b[6~"; break;
    case TermKey::Backspace: s = profile.backspace_h && !is_helper() ? "\b" : "\x7f"; break;
    case TermKey::Tab: s = "\t"; break;
    case TermKey::Esc: s = "\x1b"; break;
    case TermKey::Enter:
      s = enter_bytes();
      if (local_echo()) screen.feed("\r\n");
      break;
    default: {
      // F1 to F12, as PuTTY sends them.
      static const char* const f[] = {"11", "12", "13", "14", "15", "17", "18", "19", "20", "21", "23", "24"};
      s = std::string("\x1b[") + f[static_cast<int>(k) - static_cast<int>(TermKey::F1)] + "~";
    }
  }
  transmit(s);
}

void Session::paste(const std::string& text) {
  if (asking_ || local_edit()) {
    for (char c : text) edit_key(c == '\n' ? U'\r' : static_cast<unsigned char>(c) < 32 ? U' ' : static_cast<unsigned char>(c));
    return;
  }
  std::string s;
  for (char c : text) {
    if (c == '\n') s += enter_bytes();
    else if (static_cast<unsigned char>(c) >= 32 || c == '\t') s += c;  // no escape codes from a copied text
  }
  transmit(screen.bracketed_paste() ? "\x1b[200~" + s + "\x1b[201~" : s);
}

void Session::resize(int cols, int rows) {
  screen.resize(cols, rows);
  if (link_) link_->resize(cols, rows);
}

Session::Hint Session::hint() const {
  if (!closed() || is_helper() || profile.kind != Kind::Ssh) return Hint::None;
  if (tail_.find("HOST IDENTIFICATION HAS CHANGED") != std::string::npos) return Hint::HostKeyChanged;
  if (!profile.old_devices && tail_.find("Unable to negotiate with") != std::string::npos) return Hint::OldDevice;
  return Hint::None;
}

std::string Session::known_host() const { return profile.port == 22 ? profile.host : "[" + profile.host + "]:" + std::to_string(profile.port); }

// ---------- the log ----------

std::string Session::start_log(const std::string& dir, int kind) {
  stop_log();
  if (!make_dirs(dir)) return "Can't create the folder " + dir;
  std::string name;
  for (char c : title()) name += std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' ? c : '_';
  if (name.size() > 60) name.resize(60);
  char stamp[40];
  const std::time_t t = std::time(nullptr);
  std::strftime(stamp, sizeof stamp, "_%Y-%m-%d_%H%M%S", std::localtime(&t));
  const std::string path = dir + "/" + name + stamp + (kind == 2 ? ".raw" : ".txt");
  log_fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
  if (log_fd_ < 0) return "Can't write there: " + std::string(strerror(errno));
  log_kind_ = kind;
  log_size_ = 0;
  log_escape_ = 0;
  log_path_ = path;
  return "";
}

void Session::stop_log() {
  if (log_fd_ >= 0) ::close(log_fd_);
  log_fd_ = -1;
}

void Session::log(const std::string& bytes) {
  if (log_fd_ < 0) return;
  std::string s;
  if (log_kind_ == 2) {
    s = bytes;
  } else {
    // Readable text: without colours and cursor movements.
    for (char ch : bytes) {
      const unsigned char c = static_cast<unsigned char>(ch);
      if (log_escape_ == 1) {
        log_escape_ = c == '[' ? 2 : c == ']' || c == 'P' ? 3 : c == '(' || c == ')' || c == '#' ? 4 : 0;
      } else if (log_escape_ == 2) {
        if (c >= 0x40 && c <= 0x7E) log_escape_ = 0;
      } else if (log_escape_ == 3) {
        if (c == 7 || c == '\\' || c == '\n') log_escape_ = 0;
      } else if (log_escape_ == 4) {
        log_escape_ = 0;
      } else if (c == 27) {
        log_escape_ = 1;
      } else if (c >= 32 ? c != 127 : c == '\n' || c == '\t') {
        s += ch;
      }
    }
  }
  log_size_ += s.size();
  if (write(log_fd_, s.data(), s.size()) < 0 || log_size_ > kMaxLog) {
    screen.feed("\r\n\x1b[0;33m[The log stopped: " + std::string(log_size_ > kMaxLog ? "it reached 256 MB" : strerror(errno)) + "]\x1b[0m\r\n");
    stop_log();
  }
}

}  // namespace zutty::net
