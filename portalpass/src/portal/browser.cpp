#include "portal/browser.h"

#include <fcntl.h>
#include <poll.h>
#include <png.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "core/log.h"
#include "net/url.h"

namespace portalpass::portal {
namespace {

// Shows where the keyboard is, and fills fields the way typing does (frameworks listen for input events).
const char* kPageScript = R"JS(
(() => {
  const css = '*:focus{outline:3px solid #ff8a00 !important;outline-offset:1px}';
  const add = () => { if (!document.documentElement) return; const s = document.createElement('style'); s.textContent = css; document.documentElement.appendChild(s); };
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', add); else add();
})();
)JS";

const char* kFillScript = R"JS(
((names, user, pass) => {
  const docs = [document];
  for (const f of document.querySelectorAll('iframe,frame')) { try { if (f.contentDocument) docs.push(f.contentDocument); } catch (e) {} }
  let n = 0;
  const put = (el, v) => {
    const proto = el.tagName === 'SELECT' ? HTMLSelectElement.prototype : HTMLInputElement.prototype;
    Object.getOwnPropertyDescriptor(proto, 'value').set.call(el, v);
    el.dispatchEvent(new Event('input', {bubbles: true}));
    el.dispatchEvent(new Event('change', {bubbles: true}));
    n++;
  };
  for (const d of docs) {
    const shown = [...d.querySelectorAll('input,select')].filter(e => e.offsetParent !== null && !e.disabled && !e.readOnly);
    const texts = shown.filter(e => ['text', 'email', 'tel', 'number', ''].includes(e.type));
    const passes = shown.filter(e => e.type === 'password');
    let named = false;
    for (const e of shown) {
      if (!(e.name in names)) continue;
      if (e.type === 'checkbox') { if (e.checked !== !!names[e.name]) e.click(); }
      else if (names[e.name]) { put(e, names[e.name]); named = true; }
    }
    if (named) { (passes[0] || texts[0] || shown[0]).focus(); continue; }
    if (user && texts[0]) put(texts[0], user);
    if (pass && passes[0]) { put(passes[0], pass); passes[0].focus(); }
    else if (pass && !passes[0] && texts[1]) put(texts[1], pass);
  }
  return n;
}))JS";

std::string memory_available() {
  std::ifstream f("/proc/meminfo");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("MemAvailable:", 0) == 0) return std::to_string(std::atol(line.c_str() + 13) / 1024) + " MB";
  }
  return "unknown";
}

// Clears away ended Chromium helpers that were handed to us. Only those: other children belong to whoever started them.
void collect_helpers() {
  const std::string me = std::to_string(::getpid());
  for (int round = 0; round < 10; ++round) {
    bool left = false;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator("/proc", ec)) {
      const std::string id = e.path().filename().string();
      if (!std::isdigit(static_cast<unsigned char>(id[0]))) continue;
      std::ifstream f(e.path() / "stat");
      std::string s;
      std::getline(f, s);
      const size_t a = s.find('('), b = s.rfind(')');
      if (a == std::string::npos || b == std::string::npos || s.compare(a + 1, 4, "chro") != 0) continue;
      const std::string rest = s.substr(b + 2);  // "Z 1234 ...": state, parent
      if (rest.substr(2, rest.find(' ', 2) - 2) != me) continue;
      if (::waitpid(std::atoi(id.c_str()), nullptr, WNOHANG) <= 0) left = true;
    }
    if (!left) return;
    ::usleep(50000);
  }
}

std::string short_value(const nlohmann::json& p, const char* a, const char* b = nullptr) {
  if (!p.contains(a)) return "";
  const auto& v = p[a];
  if (b) return v.is_object() && v.contains(b) && v[b].is_string() ? v[b].get<std::string>() : "";
  return v.is_string() ? v.get<std::string>() : "";
}

}  // namespace

std::string base64_decode(const std::string& s) {
  std::string out;
  out.reserve(s.size() * 3 / 4);
  unsigned v = 0;
  int bits = 0;
  for (char c : s) {
    int d;
    if (c >= 'A' && c <= 'Z') d = c - 'A';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
    else if (c >= '0' && c <= '9') d = c - '0' + 52;
    else if (c == '+') d = 62;
    else if (c == '/') d = 63;
    else continue;
    v = v << 6 | static_cast<unsigned>(d);
    if ((bits += 6) >= 8) {
      bits -= 8;
      out += static_cast<char>(v >> bits & 255);
    }
  }
  return out;
}

bool decode_png(const std::string& data, Frame& out) {
  png_image img{};
  img.version = PNG_IMAGE_VERSION;
  if (!png_image_begin_read_from_memory(&img, data.data(), data.size())) return false;
  img.format = PNG_FORMAT_RGB;
  if (img.width == 0 || img.height == 0 || img.width > 2000 || img.height > 2000) {
    png_image_free(&img);
    return false;
  }
  std::vector<uint8_t> rgb(PNG_IMAGE_SIZE(img));
  if (!png_image_finish_read(&img, nullptr, rgb.data(), 0, nullptr)) return false;
  out.w = static_cast<int>(img.width);
  out.h = static_cast<int>(img.height);
  out.rgb565.resize(static_cast<size_t>(out.w) * static_cast<size_t>(out.h));
  for (size_t i = 0; i < out.rgb565.size(); ++i) {
    out.rgb565[i] = static_cast<uint16_t>((rgb[i * 3] >> 3) << 11 | (rgb[i * 3 + 1] >> 2) << 5 | rgb[i * 3 + 2] >> 3);
  }
  return true;
}

Browser::Browser(net::Dns& dns) : proxy_(dns) {
  proxy_.on_connect = [this](const std::string& target, const std::string& error) {
    {
      // Only kept here: Chromium also calls home, and that is no trouble of the page.
      std::lock_guard<std::mutex> lock(mutex_);
      const std::string host = target.substr(0, target.rfind(':'));
      if (error.empty()) unreachable_.erase(host);
      else unreachable_[host] = error;
    }
    if (error.empty()) return;
    add_log("connection to " + target + " FAILED: " + error);
  };
}

Browser::~Browser() { stop(); }

std::string Browser::find_chromium() {
  std::vector<std::string> paths;
  if (const char* e = std::getenv("PORTALPASS_CHROMIUM"); e && *e) paths.emplace_back(e);
  for (const char* p : {"/usr/bin/chromium-headless-shell", "/usr/bin/chromium", "/usr/bin/chromium-browser", "/usr/bin/google-chrome"}) paths.emplace_back(p);
  for (const auto& p : paths) if (::access(p.c_str(), X_OK) == 0) return p;
  return "";
}

bool Browser::start(const std::string& url, const Options& o, std::string& error) {
  const std::string exe = find_chromium();
  if (exe.empty()) {
    error = "Chromium is not installed (sudo apt install chromium)";
    return false;
  }
  if (!proxy_.start()) {
    error = "The local connection could not start";
    return false;
  }
  opt_ = o;
  started_ = std::chrono::steady_clock::now();
  first_url_ = url;
  std::error_code ec;
  std::filesystem::remove_all(o.profile_dir, ec);
  std::filesystem::create_directories(o.profile_dir, ec);
  std::filesystem::permissions(o.profile_dir, std::filesystem::perms::owner_all, ec);

  std::vector<std::string> args = {
      exe, "--headless=new", "--remote-debugging-pipe", "--user-data-dir=" + o.profile_dir,
      "--proxy-server=http://127.0.0.1:" + std::to_string(proxy_.port()), "--proxy-bypass-list=<-loopback>",
      // A single throwaway page on a machine with 512 MB.
      "--renderer-process-limit=1", "--in-process-gpu", "--enable-low-end-device-mode", "--disable-site-isolation-trials", "--disable-gpu", "--disable-extensions", "--disable-dev-shm-usage",
      "--disable-background-networking", "--disable-component-update", "--disable-sync", "--disable-default-apps", "--no-first-run",
      "--no-default-browser-check", "--mute-audio", "--password-store=basic", "--disk-cache-size=8000000",
      "--js-flags=--max-old-space-size=96", "--window-size=" + std::to_string(o.width) + "," + std::to_string(o.height),
      // Portals mix http, https, private and public addresses. These checks stop such pages without a word.
      "--disable-features=LocalNetworkAccessChecks,BlockInsecurePrivateNetworkRequests,HttpsUpgrades,HttpsFirstBalancedMode,"
      "HttpsFirstBalancedModeAutoEnable,Translate,MediaRouter,OptimizationHints,IsolateOrigins,site-per-process",
      "--blink-settings=hideScrollbars=true"};
  if (!o.user_agent.empty()) args.push_back("--user-agent=" + o.user_agent);
  if (::geteuid() == 0) args.emplace_back("--no-sandbox");  // Chromium refuses to run as root otherwise
  args.emplace_back("about:blank");
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);

  int to[2], from[2];
  if (::pipe2(to, O_CLOEXEC) != 0) return false;
  if (::pipe2(from, O_CLOEXEC) != 0) {
    ::close(to[0]);
    ::close(to[1]);
    return false;
  }
  const std::string log_path = o.profile_dir + "/chromium.log";
  const pid_t parent = ::getpid();
  pid_ = ::fork();
  if (pid_ == 0) {
    ::setpgid(0, 0);
    ::prctl(PR_SET_PDEATHSIG, SIGKILL);  // never outlive the app, also after a crash
    if (::getppid() != parent) ::_exit(1);
    // DevTools reads fd 3 and writes fd 4. Move ours out of the way first.
    const int r = ::fcntl(to[0], F_DUPFD, 10), w = ::fcntl(from[1], F_DUPFD, 10);
    ::dup2(r, 3);
    ::dup2(w, 4);
    ::close(r);
    ::close(w);
    const int null = ::open("/dev/null", O_RDONLY), lf = ::open(log_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    ::dup2(null, 0);
    ::dup2(lf, 1);
    ::dup2(lf, 2);
    ::execv(argv[0], argv.data());
    ::_exit(127);
  }
  ::close(to[0]);
  ::close(from[1]);
  in_ = from[0];
  out_ = to[1];
  if (pid_ < 0) {
    ::close(in_);
    ::close(out_);
    in_ = out_ = -1;
    error = "Chromium could not start";
    return false;
  }
  ::setpgid(pid_, pid_);
  ::prctl(PR_SET_CHILD_SUBREAPER, 1);  // Chromium's helpers come to us when it ends, see stop()
  running_ = true;
  info_.loading = true;
  add_log("started " + exe + ", memory available: " + memory_available());
  thread_ = std::thread([this] { reader(); });
  send("Target.setDiscoverTargets", {{"discover", true}}, false);
  return true;
}

void Browser::stop() {
  if (pid_ > 0) {
    send("Browser.close", json::object(), false);
    bool gone = false;
    for (int i = 0; i < 30 && !gone; ++i) {
      gone = ::waitpid(pid_, nullptr, WNOHANG) == pid_;
      if (!gone) ::usleep(50000);
    }
    ::kill(-pid_, SIGKILL);  // helpers of our own browser that stayed
    if (!gone) ::waitpid(pid_, nullptr, 0);
    collect_helpers();
    pid_ = -1;
  }
  running_ = false;
  if (thread_.joinable()) thread_.join();
  if (in_ >= 0) ::close(in_);
  if (out_ >= 0) ::close(out_);
  in_ = out_ = -1;
  proxy_.stop();
  // Cookies and cached pages of the portal go with it.
  std::error_code ec;
  if (!opt_.profile_dir.empty()) std::filesystem::remove_all(opt_.profile_dir, ec);
}

int Browser::send(const std::string& method, json params, bool to_page) {
  const int id = next_id_++;
  json m = {{"id", id}, {"method", method}, {"params", std::move(params)}};
  if (to_page) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (session_.empty()) return 0;
    m["sessionId"] = session_;
  }
  std::string s = m.dump(-1, ' ', false, json::error_handler_t::replace);
  s += '\0';
  std::lock_guard<std::mutex> lock(send_mutex_);
  size_t done = 0;
  while (done < s.size() && out_ >= 0) {
    const ssize_t n = ::write(out_, s.data() + done, s.size() - done);
    if (n <= 0) return 0;
    done += static_cast<size_t>(n);
  }
  return id;
}

void Browser::reader() {
  std::string buf;
  char chunk[65536];
  while (running_) {
    pollfd p{in_, POLLIN, 0};
    const int r = ::poll(&p, 1, 300);
    if (r == 0) continue;
    const ssize_t n = r < 0 ? -1 : ::read(in_, chunk, sizeof(chunk));
    if (n <= 0) break;
    size_t from = buf.size();
    buf.append(chunk, static_cast<size_t>(n));
    size_t start = 0, end;
    while ((end = buf.find('\0', std::max(from, start))) != std::string::npos) {
      const json m = json::parse(buf.begin() + static_cast<long>(start), buf.begin() + static_cast<long>(end), nullptr, false);
      start = end + 1;
      if (!m.is_object()) continue;
      try {
        on_message(m);
      } catch (const std::exception& e) {
        log::warn("browser: %s", e.what());
      }
    }
    buf.erase(0, start);
  }
  if (running_) {
    running_ = false;
    trouble("Chromium closed (out of memory?)");
    add_log("Chromium closed by itself");
  }
}

void Browser::add_log(const std::string& line) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (log_.size() > 250) log_.pop_front();
  const auto s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started_).count();
  log_.push_back("+" + std::to_string(s) + "s " + line.substr(0, 400));
}

void Browser::trouble(const std::string& what) {
  std::lock_guard<std::mutex> lock(mutex_);
  info_.trouble = what;
}

std::string Browser::reason(const std::string& host) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = unreachable_.find(host);
  return it == unreachable_.end() ? "" : it->second;
}

void Browser::attach(const std::string& target) {
  const int id = send("Target.attachToTarget", {{"targetId", target}, {"flatten", true}}, false);
  std::lock_guard<std::mutex> lock(mutex_);
  replies_[id] = "attach " + target;
}

void Browser::set_metrics() {
  send("Emulation.setDeviceMetricsOverride", {{"width", static_cast<int>(opt_.width / opt_.zoom)},
                                              {"height", static_cast<int>(opt_.height / opt_.zoom)},
                                              {"deviceScaleFactor", opt_.zoom},
                                              {"mobile", false}});
  send("Page.stopScreencast");
  send("Page.startScreencast", {{"format", "png"}, {"maxWidth", opt_.width}, {"maxHeight", opt_.height}, {"everyNthFrame", 1}});
}

void Browser::on_message(const json& m) {
  if (m.contains("method")) {
    on_event(m["method"].get<std::string>(), m.value("params", json::object()), m.value("sessionId", ""));
    return;
  }
  std::string what;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = replies_.find(m.value("id", 0));
    if (it == replies_.end()) return;
    what = it->second;
    replies_.erase(it);
  }
  if (what.rfind("attach ", 0) != 0 || !m.contains("result")) return;
  std::string open;
  bool ignore;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    session_ = m["result"].value("sessionId", "");
    target_ = what.substr(7);
    open.swap(first_url_);
    ignore = ignore_certs_;
  }
  send("Page.enable");
  send("Network.enable", {{"maxTotalBufferSize", 1000000}, {"maxResourceBufferSize", 500000}});
  send("Runtime.enable");
  send("Log.enable");
  send("Page.addScriptToEvaluateOnNewDocument", {{"source", kPageScript}});
  if (ignore) send("Security.setIgnoreCertificateErrors", {{"ignore", true}});
  set_metrics();
  if (!open.empty()) send("Page.navigate", {{"url", open}});
}

void Browser::on_event(const std::string& method, const json& p, const std::string& session) {
  if (method == "Target.targetCreated") {
    const json& t = p["targetInfo"];
    if (t.value("type", "") != "page") return;
    const std::string id = t.value("targetId", "");
    {
      std::lock_guard<std::mutex> lock(mutex_);
      targets_.push_back(id);
    }
    attach(id);  // a window the page opens comes to the front
    return;
  }
  if (method == "Target.targetDestroyed") {
    std::string next;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const std::string id = p.value("targetId", "");
      targets_.erase(std::remove(targets_.begin(), targets_.end(), id), targets_.end());
      if (id == target_ && !targets_.empty()) next = targets_.back();
    }
    if (!next.empty()) attach(next);
    return;
  }
  if (method == "Target.targetInfoChanged") {
    std::lock_guard<std::mutex> lock(mutex_);
    if (p["targetInfo"].value("targetId", "") == target_) {
      info_.url = p["targetInfo"].value("url", "");
      info_.title = p["targetInfo"].value("title", "");
    }
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (session != session_) return;
  }
  if (method == "Inspector.targetCrashed") {
    add_log("the page crashed, memory available: " + memory_available());
    trouble("The page crashed (out of memory?)");
  } else if (method == "Page.screencastFrame") {
    send("Page.screencastFrameAck", {{"sessionId", p.value("sessionId", 0)}});
    Frame f;
    if (decode_png(base64_decode(p.value("data", "")), f)) {
      std::lock_guard<std::mutex> lock(mutex_);
      frame_ = std::move(f);
      fresh_ = true;
    }
  } else if (method == "Network.requestWillBeSent") {
    const json& r = p["request"];
    const std::string line = r.value("method", "") + " " + r.value("url", "");
    if (line.find(" data:") != std::string::npos) return;
    std::string body;
    // Field names only, never the values.
    if (r.contains("postData") && r["postData"].is_string()) {
      const std::string d = r["postData"].get<std::string>();
      const json j = json::parse(d, nullptr, false);
      if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) body += " " + it.key();
      } else if (d.find('=') != std::string::npos) {
        for (const auto& [k, v] : net::parse_query(d)) body += " " + k + "<" + std::to_string(v.size()) + ">";
      }
      if (!body.empty()) body = "  fields:" + body;
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (requests_.size() > 300) requests_.clear();
      requests_[p.value("requestId", "")] = line;
      ++info_.requests;
      if (p.value("type", "") == "Document") info_.trouble.clear(), info_.certificate = false;
    }
    if (p.contains("redirectResponse")) add_log("  " + std::to_string(p["redirectResponse"].value("status", 0)) + ", to the next address");
    add_log("> " + line + body);
  } else if (method == "Network.responseReceived") {
    const json& r = p["response"];
    const int status = static_cast<int>(r.value("status", 0.0));
    add_log("< " + std::to_string(status) + " " + r.value("mimeType", "") + " " + r.value("url", "").substr(0, 160));
    const std::string host = net::parse_url(r.value("url", "")).host;
    if (status >= 400 && r.value("url", "").find("favicon") == std::string::npos) trouble(status == 502 && !reason(host).empty() ? host + ": " + reason(host) : "Error " + std::to_string(status) + " from " + host);
  } else if (method == "Network.loadingFailed") {
    const std::string why = short_value(p, "errorText"), blocked = short_value(p, "blockedReason");
    const bool canceled = p.value("canceled", false) && blocked.empty();
    std::string line;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      line = requests_[p.value("requestId", "")];
      if (!canceled) ++info_.failed;
    }
    if (canceled) {
      add_log("  given up by the page or the person: " + line);
      return;
    }
    std::string cors;
    if (p.contains("corsErrorStatus")) cors = ", " + short_value(p, "corsErrorStatus", "corsError");
    add_log("! FAILED " + why + (blocked.empty() ? "" : ", blocked: " + blocked) + cors + "  " + line);
    const std::string host = net::parse_url(line.substr(std::min(line.find(' ') + 1, line.size()))).host;
    if (why.find("ERR_CERT") != std::string::npos) {
      std::lock_guard<std::mutex> lock(mutex_);
      info_.certificate = true;
      info_.trouble = host + ": certificate not trusted";
    } else {
      const std::string better = reason(host);
      trouble(host + ": " + (!better.empty() ? better : blocked.empty() ? why : "blocked, " + blocked));
    }
  } else if (method == "Runtime.exceptionThrown") {
    const json& d = p["exceptionDetails"];
    std::string text = d.value("text", "");
    const std::string more = short_value(d, "exception", "description");
    if (!more.empty()) text += " " + more.substr(0, more.find('\n'));
    add_log("script error: " + text + " at " + d.value("url", "").substr(0, 120) + ":" + std::to_string(d.value("lineNumber", 0) + 1));
    std::lock_guard<std::mutex> lock(mutex_);
    if (info_.trouble.empty()) info_.trouble = "Script error: " + text;  // usually follows from a failed request
  } else if (method == "Log.entryAdded") {
    const json& e = p["entry"];
    if (e.value("level", "") == "error") add_log("console: " + e.value("text", "").substr(0, 250));
  } else if (method == "Page.javascriptDialogOpening") {
    // alert() would stop the page for good.
    add_log("message box: " + p.value("message", "").substr(0, 200));
    trouble("Page says: " + p.value("message", "").substr(0, 120));
    send("Page.handleJavaScriptDialog", {{"accept", true}});
  } else if (method == "Page.frameStartedLoading") {
    std::lock_guard<std::mutex> lock(mutex_);
    info_.loading = true;
  } else if (method == "Page.loadEventFired" || method == "Page.frameStoppedLoading") {
    std::lock_guard<std::mutex> lock(mutex_);
    info_.loading = false;
  }
  if (method == "Page.loadEventFired") add_log("page shown");
}

void Browser::key(const std::string& dom_key, const std::string& text, int code, int modifiers) {
  json down = {{"type", text.empty() ? "rawKeyDown" : "keyDown"}, {"key", dom_key}, {"windowsVirtualKeyCode", code}, {"modifiers", modifiers}};
  if (!text.empty()) down["text"] = text;
  send("Input.dispatchKeyEvent", down);
  send("Input.dispatchKeyEvent", {{"type", "keyUp"}, {"key", dom_key}, {"windowsVirtualKeyCode", code}, {"modifiers", modifiers}});
}

void Browser::scroll(int dy) {
  send("Input.dispatchMouseEvent", {{"type", "mouseWheel"}, {"x", opt_.width / opt_.zoom / 2}, {"y", opt_.height / opt_.zoom / 2}, {"deltaX", 0}, {"deltaY", dy}});
}

void Browser::click(int x, int y) {
  json e = {{"x", x / opt_.zoom}, {"y", y / opt_.zoom}, {"button", "left"}, {"clickCount", 1}};
  for (const char* t : {"mouseMoved", "mousePressed", "mouseReleased"}) {
    e["type"] = t;
    send("Input.dispatchMouseEvent", e);
  }
}

void Browser::navigate(const std::string& url) { send("Page.navigate", {{"url", url}}); }
void Browser::reload() { send("Page.reload", {{"ignoreCache", true}}); }
void Browser::back() { send("Runtime.evaluate", {{"expression", "history.back()"}}); }

void Browser::set_zoom(double z) {
  opt_.zoom = std::clamp(z, 0.4, 1.5);
  set_metrics();
}

void Browser::ignore_certificates() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    ignore_certs_ = true;
  }
  add_log("certificate accepted by the person");
  send("Security.setIgnoreCertificateErrors", {{"ignore", true}});
  reload();
}

void Browser::fill(const std::map<std::string, std::string>& by_name, const std::string& user, const std::string& password) {
  const json names = by_name;
  auto dump = [](const json& j) { return j.dump(-1, ' ', true, json::error_handler_t::replace); };
  send("Runtime.evaluate", {{"expression", std::string(kFillScript) + "(" + dump(names) + "," + dump(user) + "," + dump(password) + ")"}});
}

bool Browser::take_frame(Frame& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!fresh_) return false;
  out = frame_;
  fresh_ = false;
  return true;
}

Browser::Info Browser::info() {
  std::lock_guard<std::mutex> lock(mutex_);
  return info_;
}

std::vector<std::string> Browser::log() {
  std::lock_guard<std::mutex> lock(mutex_);
  return {log_.begin(), log_.end()};
}

}  // namespace portalpass::portal
