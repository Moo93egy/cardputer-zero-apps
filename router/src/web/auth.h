// The web page's password (PBKDF2 with SHA-256) and sign-ins.
#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace zerorouter::web {

std::string sha256(const std::string& data);  // 32 bytes
std::string pbkdf2(const std::string& password, const std::string& salt, int rounds);
std::string hex(const std::string& bytes);
std::string random_hex(size_t bytes);
std::string hash_password(const std::string& password);  // "rounds$salt$hash"
bool check_password(const std::string& password, const std::string& hash);

// Who is signed in, and how often somebody guessed wrong.
class Sessions {
 public:
  std::string open(int64_t now);  // a new token
  bool valid(const std::string& token, int64_t now);
  void close(const std::string& token) { open_.erase(token); }
  void close_all() { open_.clear(); }
  int wait(const std::string& who, int64_t now) const;  // seconds until this address may try again
  void failed(const std::string& who, int64_t now);
  void worked(const std::string& who) { wrong_.erase(who); }

 private:
  struct Wrong {
    int count = 0;
    int64_t until = 0;
  };
  std::map<std::string, int64_t> open_;  // token -> last used
  std::map<std::string, Wrong> wrong_;
};

}  // namespace zerorouter::web
