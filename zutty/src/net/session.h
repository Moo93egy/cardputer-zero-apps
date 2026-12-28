#pragma once

#include <memory>
#include <string>
#include <vector>

#include "net/link.h"
#include "store/profile.h"
#include "term/screen.h"

namespace zutty::net {

// Keys that have a meaning in a terminal.
enum class TermKey { Up, Down, Left, Right, Home, End, PageUp, PageDown, Insert, Delete, Backspace, Tab, Enter, Esc, F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12 };

// One running session: the connection, its terminal and its log. Lives on after its page is closed.
class Session {
 public:
  Session(Profile p, int cols, int rows);
  // A helper program (ssh-keygen, ssh-copy-id) instead of a connection.
  Session(std::string title, std::vector<std::string> argv, int cols, int rows);
  ~Session();

  Profile profile;
  term::Screen screen;
  std::string saved_as;         // name in the store, "": not saved
  bool from_usb = false;        // started from a plugged-in adapter

  void pump();                  // call often: moves what came in to the screen and the log
  void type(char32_t c);        // a letter, or 1..26 for Ctrl+letter
  void key(TermKey k);
  void paste(const std::string& text);
  void resize(int cols, int rows);
  void reconnect();
  void close();

  Link* link() { return link_.get(); }
  SerialLink* serial();
  bool asking() const { return asking_; }
  bool closed() const;
  bool open() const { return link_ && link_->state() == Link::State::Open; }
  std::string error() const;
  std::string title() const { return helper_.empty() ? profile.title() : title_; }
  bool is_helper() const { return !helper_.empty(); }
  // What the ssh program said about the end, when there is something the user can do.
  enum class Hint { None, HostKeyChanged, OldDevice };
  Hint hint() const;
  std::string known_host() const;  // how known_hosts names this host

  std::string start_log(const std::string& dir, int kind);  // "" or an error
  void stop_log();
  bool logging() const { return log_fd_ >= 0; }
  const std::string& log_path() const { return log_path_; }
  std::string log_dir;             // where a profile with logging writes

 private:
  void begin();
  void connect(const std::string& user);
  void transmit(const std::string& bytes);
  void log(const std::string& bytes);
  void edit_key(char32_t c);
  bool local_echo() const;
  bool local_edit() const;
  std::string enter_bytes() const;

  std::unique_ptr<Link> link_;
  std::vector<std::string> helper_;
  std::string title_;
  bool asking_ = false;            // "login as:"
  std::string typed_;              // the line being edited here
  std::string tail_;               // the last text, to recognise what ssh says
  int log_fd_ = -1;
  int log_kind_ = 0;
  size_t log_size_ = 0;
  std::string log_path_;
  int log_escape_ = 0;
};

}  // namespace zutty::net
