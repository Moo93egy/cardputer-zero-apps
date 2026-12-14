#include "pve/console.h"

#include <chrono>

#include "core/log.h"
#include "demo/demo_server.h"
#include "net/websocket.h"

namespace proxzero::pve {

ConsoleSession::ConsoleSession(std::shared_ptr<Client> client, Kind kind, std::string path, int cols, int rows)
    : client_(std::move(client)), kind_(kind), path_(std::move(path)), cols_(cols), rows_(rows) {
  thread_ = std::thread([this] { run(); });
}

ConsoleSession::~ConsoleSession() { close(); }

void ConsoleSession::close() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  state_ = State::Closed;
}

std::string ConsoleSession::error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

std::string ConsoleSession::vnc_password() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return vnc_password_;
}

void ConsoleSession::set_error(const std::string& e) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (error_.empty()) error_ = e;
}

void ConsoleSession::send(const std::string& data) {
  if (data.empty()) return;
  std::lock_guard<std::mutex> lock(mutex_);
  if (kind_ == Kind::Terminal) out_ += "0:" + std::to_string(data.size()) + ":" + data;
  else out_ += data;
}

void ConsoleSession::resize(int cols, int rows) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (cols == cols_ && rows == rows_) return;
  cols_ = cols;
  rows_ = rows;
  resize_pending_ = true;
}

std::string ConsoleSession::take_incoming() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string s;
  s.swap(in_);
  return s;
}

void ConsoleSession::run() {
  using Clock = std::chrono::steady_clock;
  if (demo::is_demo_url(client_->base_url())) {
    run_demo();
    return;
  }
  Result<ConsoleTicket> t = kind_ == Kind::Terminal ? client_->termproxy(path_) : client_->vncproxy(path_);
  if (!t.ok()) {
    set_error(t.error.message);
    state_ = State::Closed;
    return;
  }
  if (stop_) {
    state_ = State::Closed;
    return;
  }
  auto ws = net::make_websocket();
  net::WebSocket::Options o;
  o.headers = client_->auth_headers(false);
  o.protocol = "binary";
  o.tls = client_->tls();
  std::string err;
  if (!ws->open(client_->console_url(t.value), o, err)) {
    log::warn("console websocket: %s", err.c_str());
    set_error("Console: " + err);
    state_ = State::Closed;
    return;
  }
  if (kind_ == Kind::Terminal) {
    // termproxy wants "user:ticket\n" first and answers "OK".
    if (!ws->send(net::ws::kBinary, t.value.user + ":" + t.value.ticket + "\n", err)) {
      set_error("Console: " + err);
      state_ = State::Closed;
      return;
    }
    std::string first;
    const int got = ws->recv(first, 8000, err);
    if (got <= 0 || first.rfind("OK", 0) != 0) {
      set_error(got <= 0 ? "Console: " + err : "Console refused the ticket");
      state_ = State::Closed;
      return;
    }
    if (first.size() > 2) {
      std::lock_guard<std::mutex> lock(mutex_);
      in_ += first.substr(2);
    }
  } else {
    std::lock_guard<std::mutex> lock(mutex_);
    vnc_password_ = t.value.password.empty() ? t.value.ticket : t.value.password;
  }
  state_ = State::Open;
  log::info("console open: %s", path_.c_str());

  auto last_ping = Clock::now();
  while (!stop_) {
    std::string out;
    bool resize = false;
    int cols = 0, rows = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      out.swap(out_);
      if (kind_ == Kind::Terminal && resize_pending_) {
        resize = true;
        resize_pending_ = false;
        cols = cols_;
        rows = rows_;
      }
    }
    if (resize && !ws->send(net::ws::kBinary, "1:" + std::to_string(cols) + ":" + std::to_string(rows) + ":", err)) break;
    if (!out.empty() && !ws->send(net::ws::kBinary, out, err)) break;
    if (kind_ == Kind::Terminal && Clock::now() - last_ping > std::chrono::seconds(30)) {
      last_ping = Clock::now();
      if (!ws->send(net::ws::kBinary, "2", err)) break;
    }
    std::string msg;
    const int got = ws->recv(msg, 15, err);
    if (got < 0) break;
    if (got > 0) {
      std::lock_guard<std::mutex> lock(mutex_);
      in_ += msg;
      // Read everything that is already there before sending again.
      for (int i = 0; i < 64; ++i) {
        std::string more;
        std::string e2;
        if (ws->recv(more, 0, e2) <= 0) break;
        in_ += more;
      }
    }
  }
  if (!stop_) {
    log::info("console closed: %s", err.c_str());
    set_error(err.empty() ? "Console closed" : err);
  }
  ws->close();
  state_ = State::Closed;
}

}  // namespace proxzero::pve
