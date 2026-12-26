#pragma once

#include <array>
#include <memory>
#include <string>

#include "sim/bytes.h"

// Signing in the way Windows computers do without a domain controller: NTLM version 2, with signed and
// encrypted messages. Older versions are refused.
namespace fieldrack::dcom {

struct Account {
  std::string user, password, domain;  // user "": nobody
};

using Key = std::array<uint8_t, 16>;

class Rc4 {
 public:
  explicit Rc4(const Key& key);
  void apply(uint8_t* p, size_t n);

 private:
  uint8_t s_[256];
  uint8_t i_ = 0, j_ = 0;
};
Key md4(const Bytes& data);

// One signed-in connection. Both directions count their messages, so each must be used once and in order.
class NtlmSession {
 public:
  NtlmSession(const Key& session, bool client, uint32_t flags);
  static constexpr size_t kSignature = 16;
  // Encrypts `size` bytes at `secret` (0: only signs) and signs all of `message` as it was before.
  Bytes protect(uint8_t* message, size_t n, size_t secret, size_t size);
  // The way back. False: somebody changed the message, or the password is wrong.
  bool open(uint8_t* message, size_t n, size_t secret, size_t size, const uint8_t* signature);

 private:
  struct Way {
    Key sign;
    Rc4 seal;
    uint32_t count = 0;
  };
  Bytes signature(Way& w, const uint8_t* message, size_t n);
  Way out_, in_;
  bool key_exchange_;
};

class NtlmClient {
 public:
  explicit NtlmClient(const Account& a) : account_(a) {}
  Bytes negotiate();
  // Answers the server's challenge. Empty: it can't be understood.
  Bytes authenticate(const Bytes& challenge);
  std::unique_ptr<NtlmSession> session;

 private:
  Account account_;
  Bytes first_;
};

class NtlmServer {
 public:
  explicit NtlmServer(const Account& a) : account_(a) {}
  Bytes challenge(const Bytes& negotiate);
  // Checks the client's answer. "" or why it may not sign in.
  std::string check(const Bytes& authenticate);
  std::unique_ptr<NtlmSession> session;
  std::string user;  // who signed in; "" for nobody

 private:
  Account account_;
  Bytes first_, second_;
};

}  // namespace fieldrack::dcom
