#pragma once

#include <memory>
#include <string>

#include <nlohmann/json.hpp>

#include "core/websocket.h"

namespace labdash {

// The TrueNAS JSON-RPC 2.0 websocket API (wss://host/api/current, TrueNAS 25.04 and later; the
// REST API is gone since TrueNAS 26).
class TrueNasApi {
 public:
  explicit TrueNasApi(std::unique_ptr<WebSocket> ws) : ws_(std::move(ws)) {}

  // "https://nas" or "nas.lan" -> "wss://nas/api/current". http:// becomes ws://.
  static std::string websocket_url(const std::string& base_url);

  bool connect(const std::string& base_url, bool verify_tls, std::string& error);
  bool connected() const { return ws_ && ws_->is_open(); }
  void close() {
    if (ws_) ws_->close();
  }

  // Calls a method. On a JSON-RPC error, error holds its reason.
  bool call(const std::string& method, const nlohmann::json& params, nlohmann::json& result, std::string& error,
            long timeout_ms = 15000);

  enum class Login { Ok, NeedOtp, Failed };
  // auth.login_ex with API_KEY_PLAIN (falls back to auth.login_with_api_key on old versions).
  Login login_api_key(const std::string& username, const std::string& key, std::string& error);
  Login login_password(const std::string& username, const std::string& password, std::string& error);
  Login login_otp(const std::string& code, std::string& error);

 private:
  Login login_result(const nlohmann::json& r, std::string& error);

  std::unique_ptr<WebSocket> ws_;
  long next_id_ = 1;
};

}  // namespace labdash
