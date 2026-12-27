// RFC 854 and the options a terminal needs: echo, suppress go ahead, binary, terminal type, window size.
#include "net/link.h"

namespace zutty::net {
namespace {
enum : uint8_t { SE = 240, NOP = 241, SB = 250, WILL = 251, WONT = 252, DO = 253, DONT = 254, IAC = 255 };
enum : uint8_t { BINARY = 0, ECHO = 1, SGA = 3, TTYPE = 24, NAWS = 31 };
std::string bytes(std::initializer_list<int> v) {
  std::string s;
  for (int x : v) s += static_cast<char>(x);
  return s;
}
}  // namespace

std::string Telnet::size_message() const {
  std::string s = bytes({IAC, SB, NAWS});
  for (int v : {cols_ >> 8, cols_ & 255, rows_ >> 8, rows_ & 255}) {
    s += static_cast<char>(v);
    if (v == IAC) s += static_cast<char>(IAC);
  }
  return s + bytes({IAC, SE});
}

std::string Telnet::resize(int cols, int rows) {
  cols_ = cols;
  rows_ = rows;
  return us_[NAWS] ? size_message() : "";
}

// Answers only when something changes, so two sides can't keep asking each other.
void Telnet::command(uint8_t verb, uint8_t o, std::string& reply) {
  if (verb == DO || verb == DONT) {
    const bool on = verb == DO && (o == BINARY || o == SGA || o == TTYPE || o == NAWS);
    if (on == us_[o]) {
      if (verb == DO && !on) reply += bytes({IAC, WONT, o});
      return;
    }
    us_[o] = on;
    reply += bytes({IAC, on ? WILL : WONT, o});
    if (on && o == NAWS) reply += size_message();
  } else {
    const bool on = verb == WILL && (o == BINARY || o == SGA || o == ECHO);
    if (on == them_[o]) {
      if (verb == WILL && !on) reply += bytes({IAC, DONT, o});
      return;
    }
    them_[o] = on;
    if (o == ECHO) echo_ = on;
    reply += bytes({IAC, on ? DO : DONT, o});
  }
}

std::string Telnet::decode(const std::string& in, std::string& reply) {
  std::string out;
  for (char ch : in) {
    const uint8_t c = static_cast<uint8_t>(ch);
    switch (s_) {
      case S::Cr:
        s_ = S::Data;
        if (c == 0) break;  // CR NUL is a plain CR
        [[fallthrough]];
      case S::Data:
        if (c == IAC) {
          s_ = S::Iac;
        } else {
          out += ch;
          if (c == '\r' && !them_[BINARY]) s_ = S::Cr;
        }
        break;
      case S::Iac:
        s_ = S::Data;
        if (c == IAC) out += ch;
        else if (c >= WILL && c <= DONT) verb_ = c, s_ = S::Verb;
        else if (c == SB) sub_.clear(), s_ = S::Sub;
        break;
      case S::Verb:
        s_ = S::Data;
        command(verb_, c, reply);
        break;
      case S::Sub:
        if (c == IAC) s_ = S::SubIac;
        else if (sub_.size() < 256) sub_ += ch;
        break;
      case S::SubIac:
        if (c == SE) {
          s_ = S::Data;
          if (sub_.size() >= 2 && sub_[0] == TTYPE && sub_[1] == 1) reply += bytes({IAC, SB, TTYPE, 0}) + term_ + bytes({IAC, SE});
        } else {
          s_ = S::Sub;
          if (c == IAC) sub_ += ch;
        }
        break;
    }
  }
  return out;
}

std::string Telnet::encode(const std::string& in) const {
  std::string out;
  for (size_t i = 0; i < in.size(); ++i) {
    out += in[i];
    if (static_cast<uint8_t>(in[i]) == IAC) out += in[i];
    // A CR on its own must be followed by NUL.
    if (in[i] == '\r' && !us_[BINARY] && (i + 1 >= in.size() || in[i + 1] != '\n')) out += '\0';
  }
  return out;
}

}  // namespace zutty::net
