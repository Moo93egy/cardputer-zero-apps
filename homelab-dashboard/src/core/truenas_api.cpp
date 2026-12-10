#include "core/truenas_api.h"

#include <cstdio>
#include <cstdlib>

namespace labdash {

using json = nlohmann::json;

std::string TrueNasApi::websocket_url(const std::string& base_url) {
  std::string u = base_url;
  while (!u.empty() && u.back() == '/') u.pop_back();
  std::string scheme = "wss://";
  for (const char* p : {"https://", "wss://"}) {
    if (u.rfind(p, 0) == 0) u = u.substr(std::string(p).size());
  }
  for (const char* p : {"http://", "ws://"}) {
    if (u.rfind(p, 0) == 0) u = u.substr(std::string(p).size()), scheme = "ws://";
  }
  if (u.rfind("demo://", 0) == 0) return u + "/api/current";
  // A pasted web UI address ("https://nas/ui/dashboard") points at the UI, not the API; another
  // path is kept as a prefix (TrueNAS behind a reverse proxy).
  const auto slash = u.find('/');
  std::string host = u.substr(0, slash);
  std::string path = slash == std::string::npos ? "" : u.substr(slash);
  const auto ui = path.find("/ui");
  if (ui != std::string::npos && (ui + 3 == path.size() || path[ui + 3] == '/')) path.erase(ui);
  if (path.find("/api/") == std::string::npos) {
    while (!path.empty() && path.back() == '/') path.pop_back();
    path += "/api/current";
  }
  return scheme + host + path;
}

bool TrueNasApi::connect(const std::string& base_url, bool verify_tls, std::string& error) {
  if (!ws_) {
    error = "No websocket support";
    return false;
  }
  const std::string url = base_url.rfind("demo://", 0) == 0 ? base_url + "/api/current" : websocket_url(base_url);
  return ws_->open(url, verify_tls, 8000, error);
}

bool TrueNasApi::call(const std::string& method, const json& params, json& result, std::string& error,
                      long timeout_ms) {
  if (!connected()) {
    error = "Not connected";
    return false;
  }
  const long id = next_id_++;
  const json req = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
  static const bool trace = std::getenv("LABDASH_TRACE") != nullptr;
  if (trace) std::fprintf(stderr, "truenas > %s\n", method.c_str());
  if (!ws_->send_text(req.dump(), error)) return false;
  for (;;) {
    std::string text;
    if (!ws_->recv_text(text, timeout_ms, error)) {
      if (error == "Timed out") error = method + " timed out";
      return false;
    }
    if (trace) std::fprintf(stderr, "truenas < %.200s\n", text.c_str());
    const json m = json::parse(text, nullptr, false);
    if (m.is_discarded() || !m.is_object()) continue;
    if (!m.contains("id") || m["id"] != id) continue;  // events and other answers
    if (m.contains("error") && !m["error"].is_null()) {
      const json& e = m["error"];
      std::string reason;
      if (e.contains("data") && e["data"].is_object()) reason = e["data"].value("reason", std::string());
      if (reason.empty()) reason = e.value("message", std::string("error"));
      // "[EINVAL] x: y" -> keep it short but readable.
      while (!reason.empty() && (reason.back() == '\n' || reason.back() == ' ')) reason.pop_back();
      error = reason;
      return false;
    }
    result = m.value("result", json());
    return true;
  }
}

TrueNasApi::Login TrueNasApi::login_result(const json& r, std::string& error) {
  if (r.is_boolean()) {  // auth.login_with_api_key
    if (r.get<bool>()) return Login::Ok;
    error = "API key not accepted";
    return Login::Failed;
  }
  const std::string type = r.is_object() ? r.value("response_type", std::string()) : "";
  if (type == "SUCCESS") return Login::Ok;
  if (type == "OTP_REQUIRED") return Login::NeedOtp;
  if (type == "EXPIRED") error = "This key or password has expired";
  else if (type == "REDIRECT") error = "Sign in on the other controller of this TrueNAS";
  else error = "Wrong user name, password or key";
  return Login::Failed;
}

TrueNasApi::Login TrueNasApi::login_api_key(const std::string& username, const std::string& key, std::string& error) {
  json r;
  if (!username.empty()) {
    const json p = json::array({{{"mechanism", "API_KEY_PLAIN"}, {"username", username}, {"api_key", key}}});
    if (call("auth.login_ex", p, r, error)) return login_result(r, error);
    if (!connected()) return Login::Failed;
  }
  // Older versions, or a key without a user name.
  std::string e2;
  if (call("auth.login_with_api_key", json::array({key}), r, e2)) return login_result(r, error);
  if (error.empty()) error = e2;
  return Login::Failed;
}

TrueNasApi::Login TrueNasApi::login_password(const std::string& username, const std::string& password,
                                             std::string& error) {
  json r;
  const json p = json::array({{{"mechanism", "PASSWORD_PLAIN"}, {"username", username}, {"password", password}}});
  if (!call("auth.login_ex", p, r, error)) return Login::Failed;
  return login_result(r, error);
}

TrueNasApi::Login TrueNasApi::login_otp(const std::string& code, std::string& error) {
  json r;
  const json p = json::array({{{"mechanism", "OTP_TOKEN"}, {"otp_token", code}}});
  if (call("auth.login_ex", p, r, error)) return login_result(r, error);
  // Newer versions continue the same login with auth.login_ex_continue.
  std::string e2;
  if (connected() && call("auth.login_ex_continue", p, r, e2)) return login_result(r, error);
  return Login::Failed;
}

}  // namespace labdash
