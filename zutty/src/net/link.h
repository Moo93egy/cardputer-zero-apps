#pragma once

#include <sys/types.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "store/profile.h"

namespace zutty::net {

// A connection. Its own thread opens it, reads and writes; the user interface only fills and empties buffers.
class Link {
 public:
  enum class State { Connecting, Open, Waiting, Closed };  // Waiting: the serial adapter is unplugged

  virtual ~Link();
  Link(const Link&) = delete;
  Link& operator=(const Link&) = delete;

  State state() const { return state_; }
  std::string error() const;       // why it closed; "" when it ended normally
  std::string take(size_t max = 65536);
  void send(const std::string& bytes);
  void resize(int cols, int rows);
  void send_break() { break_ = true; wake(); }

  // What the other side asked for (Telnet). Else as fits the kind.
  virtual bool remote_echo() const { return true; }

  uint64_t received() const { return received_; }
  uint64_t sent() const { return sent_; }

 protected:
  Link();
  void start();                     // call at the end of the subclass's constructor
  void stop();                      // call in the subclass's destructor

  // All of these run on the thread.
  virtual int open_fd(std::string& error) = 0;  // -1: failed
  virtual void on_open() {}
  virtual std::string decode(const std::string& in) { return in; }        // from the wire
  virtual std::string encode(const std::string& in) { return in; }        // to the wire
  virtual void on_resize(int cols, int rows) { (void)cols; (void)rows; }
  virtual void on_break() {}
  virtual void on_idle() {}         // about once a second
  virtual bool comes_back() const { return false; }  // when the other end goes away: wait for it with reopen()
  virtual bool reopen() { return false; }            // sets fd_
  virtual std::string on_end(int err) { return err ? std::string(strerror_text(err)) : ""; }

  void raw_send(const std::string& wire);       // straight to the wire
  void say(const std::string& text);            // shown in the terminal, as if received
  static std::string strerror_text(int e);

  std::atomic<bool> quit_{false};
  std::atomic<int> cols_{80}, rows_{24};
  int fd_ = -1;

 private:
  void run();
  bool loop();                      // false: over; true: try reopen()
  void wake();

  std::atomic<State> state_{State::Connecting};
  mutable std::mutex mutex_;
  std::string in_, out_, error_;
  std::string wire_;                // encoded, not yet written (thread only)
  std::atomic<bool> break_{false}, resized_{false};
  std::atomic<uint64_t> received_{0}, sent_{0};
  int pipe_[2] = {-1, -1};
  std::thread thread_;
};

// A program in a terminal of its own: ssh, ssh-keygen, ssh-copy-id.
std::unique_ptr<Link> run_program(const std::vector<std::string>& argv, const std::string& term, int cols, int rows);
std::unique_ptr<Link> open_link(const Profile& p, const std::string& user, int cols, int rows);

std::vector<std::string> ssh_command(const Profile& p, const std::string& user);
std::string ssh_dir();

// ---------- Telnet, apart from the socket so it can be tested ----------

class Telnet {
 public:
  Telnet(std::string term, int cols, int rows) : term_(std::move(term)), cols_(cols), rows_(rows) {}
  std::string decode(const std::string& in, std::string& reply);  // the text; `reply` goes back at once
  std::string encode(const std::string& in) const;
  std::string resize(int cols, int rows);  // what to send
  bool echo() const { return echo_; }

 private:
  void command(uint8_t verb, uint8_t option, std::string& reply);
  std::string size_message() const;
  std::string term_;
  int cols_, rows_;
  enum class S { Data, Iac, Verb, Sub, SubIac, Cr } s_ = S::Data;
  uint8_t verb_ = 0;
  std::string sub_;
  bool us_[256] = {}, them_[256] = {};
  std::atomic<bool> echo_{false};
};

// ---------- Serial ----------

struct SerialPortInfo {
  std::string path;   // /dev/ttyUSB0
  std::string label;  // "CP210x adapter"
  std::string usb;    // the USB socket it is in; "" for the built-in pins
};
std::vector<SerialPortInfo> list_serial(const std::string& sys = "/sys", const std::string& dev = "/dev");
// Whether the USB ports are on, and an adapter without a driver.
struct UsbHint {
  bool host_mode = false;
  std::string no_driver;
};
UsbHint usb_hint(const std::string& sys = "/sys");

class SerialLink : public Link {
 public:
  explicit SerialLink(const Profile& p);
  ~SerialLink() override;
  void find_speed() { probe_ = true; }
  uint32_t baud() const { return baud_; }
  void set_line(bool dtr, bool rts) { dtr_ = dtr, rts_ = rts, lines_changed_ = true; }
  bool dtr() const { return dtr_; }
  bool rts() const { return rts_; }
  std::string path() const;

 protected:
  int open_fd(std::string& error) override;
  void on_break() override;
  void on_idle() override;
  bool comes_back() const override { return true; }
  bool reopen() override;

 private:
  bool configure(int fd, uint32_t baud, std::string& error);
  void probe();
  Profile p_;
  bool told_ = false;  // that it is unplugged
  mutable std::mutex path_mutex_;
  std::string path_, usb_;
  std::atomic<uint32_t> baud_;
  std::atomic<bool> probe_{false}, dtr_{true}, rts_{true}, lines_changed_{false};
};

// How much a reply looks like text: 0 to 1.
double text_score(const std::string& s);

}  // namespace zutty::net
