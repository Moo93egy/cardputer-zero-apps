#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace zerostream::net {

// A small web page on the local network where a phone sends one line of text: the address of a
// repository. It runs only while the page with the QR code is open. The address holds a random code,
// so somebody else in the network cannot use it without seeing the Zero's screen.
class PhonePage {
 public:
  struct State {
    bool busy = false;                // looking at the last address
    bool failed = false;
    std::string message;              // how it went
    std::vector<std::string> added;   // names of the repositories the Zero has
  };

  PhonePage() = default;
  ~PhonePage() { stop(); }
  PhonePage(const PhonePage&) = delete;
  PhonePage& operator=(const PhonePage&) = delete;

  bool start(std::string& error);
  void stop();

  int port() const { return port_; }
  std::string path() const { return "/" + code_; }

  void set_state(State s);
  // What the phone sent since the last call. False: nothing new.
  bool take(std::string& text);

 private:
  struct Connection;
  void run();
  std::string answer(const std::string& method, const std::string& path, const std::string& body);

  int listen_ = -1;
  int port_ = 0;
  std::string code_;
  std::thread thread_;
  std::atomic<bool> quit_{false};
  std::mutex mutex_;
  State state_;
  std::string sent_;
};

// This machine's address in the local network, Wi-Fi first. Empty: not connected.
std::string local_address();

}  // namespace zerostream::net
