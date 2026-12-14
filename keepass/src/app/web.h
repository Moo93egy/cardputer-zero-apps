// SPDX-License-Identifier: MIT
// Web console: a small HTTPS server on the local network so a phone or PC can browse and edit
// the open vault and download the .kdbx file.
//
// Safety rules:
//  - Off by default; turned on from the device menu only, and only while the vault is unlocked.
//    It stops when the vault locks, when KeeZero exits, after 10 minutes without requests, and
//    after 5 wrong access codes.
//  - TLS only (self-signed certificate made on the device; its fingerprint is shown on screen).
//  - Signing in needs the access code shown on the device screen (new code every start).
//    Sessions are cookies (HttpOnly, Secure, SameSite=Strict) and every API call must carry a
//    custom header, so other web sites cannot send requests on your behalf.
//  - Requests are answered on the UI thread, one at a time: the database is never touched
//    from two threads.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace app {

class App;

struct HttpRequest {
    std::string method;
    std::string path;    // without the query
    std::map<std::string, std::string> query;  // query string, or form fields of a POST body
    std::map<std::string, std::string> headers;  // lower-case names
    std::string body;
    std::string peer;    // client IP
    ~HttpRequest();
};

struct HttpResponse {
    int status = 200;
    std::string type = "application/json";
    std::string body;
    std::vector<std::string> headers;  // extra "Name: value" lines
    ~HttpResponse();
};

class WebConsole {
public:
    WebConsole();
    ~WebConsole();

    // Starts the server. Returns "" or an error message.
    std::string start(int port);
    void stop(const std::string& reason = {});
    bool running() const { return running_; }

    const std::string& access_code() const { return code_; }
    const std::string& fingerprint() const { return fingerprint_; }
    int port() const { return port_; }
    std::vector<std::string> urls() const;
    int sessions() const;
    // Something worth telling the user on the device (sign-ins, shutdowns). Empty if nothing new.
    std::string take_event();
    // Why the server last stopped by itself ("" if it did not).
    std::string take_stop_reason();

    // UI thread: answers waiting API requests. Returns true if any request was handled.
    bool process(App& app);

private:
    struct Pending {
        HttpRequest req;
        HttpResponse res;
        bool done = false;
    };

    void serve();
    void handle_connection(int fd, const std::string& peer);
    HttpResponse dispatch(HttpRequest& req);
    HttpResponse api(App& app, HttpRequest& req);
    std::string session_of(const HttpRequest& req) const;
    void event(const std::string& text);

    std::atomic<bool> running_{false};
    std::atomic<bool> stopping_{false};
    std::thread thread_;
    int listen_fd_ = -1;
    int port_ = 0;
    void* ssl_ctx_ = nullptr;
    std::string code_;
    std::string fingerprint_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Pending*> queue_;
    std::map<std::string, uint32_t> sessions_;  // token -> last use (ms)
    int failures_ = 0;
    uint32_t last_request_ms_ = 0;
    std::string event_;
    std::string stop_reason_;
};

}  // namespace app
