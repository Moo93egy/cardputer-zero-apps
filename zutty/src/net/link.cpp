#include "net/link.h"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "core/log.h"

namespace zutty::net {

namespace {
constexpr size_t kMaxIn = 1u << 20;  // then the other side has to wait
constexpr size_t kMaxOut = 1u << 20;
}  // namespace

Link::Link() {
  if (pipe2(pipe_, O_CLOEXEC | O_NONBLOCK) != 0) pipe_[0] = pipe_[1] = -1;
}

Link::~Link() {
  stop();
  if (fd_ >= 0) close(fd_);
  for (int p : pipe_)
    if (p >= 0) close(p);
}

void Link::start() { thread_ = std::thread([this] { run(); }); }

void Link::stop() {
  quit_ = true;
  wake();
  if (thread_.joinable()) thread_.join();
}

void Link::wake() {
  const char c = 0;
  if (pipe_[1] >= 0 && write(pipe_[1], &c, 1) < 0) {}  // full: it wakes up anyway
}

std::string Link::strerror_text(int e) {
  char b[128] = {};
  return strerror_r(e, b, sizeof b);
}

std::string Link::error() const {
  std::lock_guard<std::mutex> l(mutex_);
  return error_;
}

std::string Link::take(size_t max) {
  std::string r;
  {
    std::lock_guard<std::mutex> l(mutex_);
    if (in_.size() <= max) {
      r.swap(in_);
    } else {
      r = in_.substr(0, max);
      in_.erase(0, max);
    }
  }
  if (!r.empty()) wake();
  return r;
}

void Link::send(const std::string& bytes) {
  {
    std::lock_guard<std::mutex> l(mutex_);
    if (state_ == State::Closed || state_ == State::Waiting || out_.size() + bytes.size() > kMaxOut) return;
    out_ += bytes;
  }
  wake();
}

void Link::resize(int cols, int rows) {
  if (cols == cols_ && rows == rows_) return;
  cols_ = cols;
  rows_ = rows;
  resized_ = true;
  wake();
}

void Link::say(const std::string& text) {
  std::lock_guard<std::mutex> l(mutex_);
  in_ += text;
}

void Link::raw_send(const std::string& wire) { wire_ += wire; }

void Link::run() {
  std::string err;
  fd_ = open_fd(err);
  if (fd_ >= 0) {
    state_ = State::Open;
    on_open();
    while (loop() && !quit_) {
      close(fd_);
      fd_ = -1;
      wire_.clear();
      state_ = State::Waiting;
      while (!quit_ && !reopen()) {
        pollfd p{pipe_[0], POLLIN, 0};
        poll(&p, 1, 500);
        char b[64];
        while (read(pipe_[0], b, sizeof b) > 0) {}
      }
      if (quit_) break;
      state_ = State::Open;
    }
    err = on_end(0);
  }
  std::lock_guard<std::mutex> l(mutex_);
  if (error_.empty()) error_ = err;
  state_ = State::Closed;
}

bool Link::loop() {
  timespec last{};
  clock_gettime(CLOCK_MONOTONIC, &last);
  char buf[16384];
  while (!quit_) {
    bool room;
    std::string todo;
    {
      std::lock_guard<std::mutex> l(mutex_);
      room = in_.size() < kMaxIn;
      if (wire_.size() < 65536) todo.swap(out_);
    }
    if (!todo.empty()) wire_ += encode(todo);
    if (resized_.exchange(false)) on_resize(cols_, rows_);
    if (break_.exchange(false)) on_break();

    pollfd p[2] = {{fd_, static_cast<short>((room ? POLLIN : 0) | (wire_.empty() ? 0 : POLLOUT)), 0}, {pipe_[0], POLLIN, 0}};
    if (poll(p, 2, 1000) < 0 && errno != EINTR) return false;
    if (p[1].revents) while (read(pipe_[0], buf, sizeof buf) > 0) {}
    if (p[0].revents & POLLOUT) {
      const ssize_t n = write(fd_, wire_.data(), wire_.size());
      if (n > 0) wire_.erase(0, static_cast<size_t>(n)), sent_ += static_cast<uint64_t>(n);
      else if (n < 0 && errno != EAGAIN && errno != EINTR) {
        if (comes_back()) return true;
        std::lock_guard<std::mutex> l(mutex_);
        error_ = strerror_text(errno);
        return false;
      }
    }
    if (p[0].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
      if (!room && !(p[0].revents & (POLLERR | POLLNVAL))) {
        usleep(20000);  // hung up with text still waiting to be shown
        continue;
      }
      const ssize_t n = read(fd_, buf, sizeof buf);
      if (n > 0) {
        received_ += static_cast<uint64_t>(n);
        const std::string text = decode(std::string(buf, static_cast<size_t>(n)));
        std::lock_guard<std::mutex> l(mutex_);
        in_ += text;
      } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
        // EIO is how a terminal says that its program ended.
        if (n < 0 && errno != EIO && !comes_back()) {
          std::lock_guard<std::mutex> l(mutex_);
          error_ = strerror_text(errno);
        }
        return comes_back();
      }
    }
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (now.tv_sec != last.tv_sec) last = now, on_idle();
  }
  return false;
}

}  // namespace zutty::net
