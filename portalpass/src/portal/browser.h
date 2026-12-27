#pragma once

#include <sys/types.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "net/localproxy.h"

namespace portalpass::portal {

struct Frame {
  int w = 0, h = 0;
  std::vector<uint16_t> rgb565;
};

// The installed Chromium without a window, driven over the DevTools pipe (no open port). Its picture is
// drawn by our own screen and our keys go to the page. It uses a throwaway profile.
class Browser {
 public:
  explicit Browser(net::Dns& dns);
  ~Browser();
  Browser(const Browser&) = delete;
  Browser& operator=(const Browser&) = delete;

  static std::string find_chromium();  // "" when not installed

  struct Options {
    std::string profile_dir;   // created, and deleted at the end
    std::string user_agent;    // empty: Chromium's own
    int width = 320, height = 150;
    double zoom = 0.75;        // size of the page's text
  };
  bool start(const std::string& url, const Options& o, std::string& error);
  void stop();
  bool running() const { return running_; }

  // All of these return at once.
  void key(const std::string& dom_key, const std::string& text, int code, int modifiers = 0);
  void scroll(int dy);
  void click(int x, int y);
  void navigate(const std::string& url);
  void reload();
  void back();
  void set_zoom(double z);
  void ignore_certificates();  // the person agreed
  // Puts values into fields by name, or by type when the name is "" ("user" and "password" boxes).
  void fill(const std::map<std::string, std::string>& by_name, const std::string& user, const std::string& password);

  // True when a new picture came since the last call.
  bool take_frame(Frame& out);
  struct Info {
    std::string url, title;
    std::string trouble;       // the last thing that failed: "login.example.com: name not found"
    bool certificate = false;  // stopped at an untrusted certificate
    bool loading = false;
    int requests = 0, failed = 0;
  };
  Info info();
  std::vector<std::string> log();  // for the report; hide secrets before use

 private:
  using json = nlohmann::json;
  void reader();
  void on_message(const json& m);
  void on_event(const std::string& method, const json& p, const std::string& session);
  int send(const std::string& method, json params = json::object(), bool to_page = true);
  void attach(const std::string& target);
  void set_metrics();
  void add_log(const std::string& line);
  void trouble(const std::string& what);
  std::string reason(const std::string& host);

  net::LocalProxy proxy_;
  Options opt_;
  pid_t pid_ = -1;
  int in_ = -1, out_ = -1;
  std::atomic<bool> running_{false};
  std::thread thread_;
  std::mutex send_mutex_;
  std::mutex mutex_;  // everything below
  std::string first_url_;
  std::string session_, target_;
  std::vector<std::string> targets_;
  std::map<std::string, std::string> requests_;  // id -> "POST https://..."
  std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
  std::map<std::string, std::string> unreachable_;  // host -> why our proxy could not connect
  std::map<int, std::string> replies_;           // id -> what it was for
  Info info_;
  std::deque<std::string> log_;
  Frame frame_;
  bool fresh_ = false;
  bool ignore_certs_ = false;
  std::atomic<int> next_id_{1};
};

bool decode_png(const std::string& png, Frame& out);
std::string base64_decode(const std::string& s);

}  // namespace portalpass::portal
