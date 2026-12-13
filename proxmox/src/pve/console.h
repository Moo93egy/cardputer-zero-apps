#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "pve/client.h"

namespace proxzero::pve {

// A live console connection: Proxmox's termproxy (text: node shell, container console, VM serial
// port) or vncproxy (VM screen). A thread of its own asks for the ticket, opens the websocket and moves
// bytes; the UI thread sends with send() and reads with take_incoming(). Closing joins the thread.
class ConsoleSession {
 public:
  enum class Kind { Terminal, Vnc };
  enum class State { Connecting, Open, Closed };

  ConsoleSession(std::shared_ptr<Client> client, Kind kind, std::string path, int cols = 80, int rows = 24);
  ~ConsoleSession();
  ConsoleSession(const ConsoleSession&) = delete;
  ConsoleSession& operator=(const ConsoleSession&) = delete;

  Kind kind() const { return kind_; }
  State state() const { return state_; }
  std::string error() const;
  // VNC: the password for VNC authentication (valid once the session is open).
  std::string vnc_password() const;

  // Terminal: keystrokes (UTF-8). VNC: RFB bytes.
  void send(const std::string& data);
  // Terminal only: the new size in characters.
  void resize(int cols, int rows);
  // What arrived since the last call.
  std::string take_incoming();
  void close();

 private:
  void run();
  void run_demo();  // demo/demo_console.cpp: a pretend shell and VM screen
  void set_error(const std::string& e);

  std::shared_ptr<Client> client_;
  Kind kind_;
  std::string path_;
  std::atomic<State> state_{State::Connecting};
  std::atomic<bool> stop_{false};
  mutable std::mutex mutex_;
  std::string out_;
  std::string in_;
  std::string error_;
  std::string vnc_password_;
  int cols_, rows_;
  bool resize_pending_ = true;
  std::thread thread_;
};

}  // namespace proxzero::pve
