#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "demo/demo_server.h"
#include "net/http.h"
#include "platform/platform.h"
#include "ui/form.h"
#include "ui/script.h"

namespace proxzero::ui {

// ---------- Screen ----------

Screen::Screen(App& app) : app_(app), root_(make_screen_root(app.nav->parent())), alive_(Worker::make_alive()) {
  lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
}

Screen::~Screen() {
  *alive_ = false;
  if (root_) lv_obj_delete(root_);
}

// ---------- Navigator ----------

Navigator::~Navigator() {
  pending_.clear();
  while (!stack_.empty()) stack_.pop_back();
}

void Navigator::push(std::unique_ptr<Screen> s) { pending_.push_back({Op::Push, std::move(s)}); }
void Navigator::pop() { pending_.push_back({Op::Pop, nullptr}); }
void Navigator::replace(std::unique_ptr<Screen> s) { pending_.push_back({Op::Replace, std::move(s)}); }
void Navigator::reset(std::unique_ptr<Screen> s) { pending_.push_back({Op::Reset, std::move(s)}); }

void Navigator::apply() {
  if (pending_.empty()) return;
  for (int guard = 0; guard < 8 && !pending_.empty(); ++guard) {
    auto ops = std::move(pending_);
    pending_.clear();
    for (auto& p : ops) {
      switch (p.op) {
        case Op::Push:
          if (p.screen) stack_.push_back(std::move(p.screen));
          break;
        case Op::Pop:
          if (stack_.size() > 1) stack_.pop_back();
          break;
        case Op::Replace:
          if (!stack_.empty()) stack_.pop_back();
          if (p.screen) stack_.push_back(std::move(p.screen));
          break;
        case Op::Reset:
          while (!stack_.empty()) stack_.pop_back();
          if (p.screen) stack_.push_back(std::move(p.screen));
          break;
      }
    }
    show_top();
  }
}

void Navigator::show_top() {
  for (size_t i = 0; i < stack_.size(); ++i) {
    if (i + 1 == stack_.size()) lv_obj_remove_flag(stack_[i]->root(), LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(stack_[i]->root(), LV_OBJ_FLAG_HIDDEN);
  }
  if (!stack_.empty()) stack_.back()->on_show();
}

// ---------- TaskWatcher ----------

void TaskWatcher::watch(const std::string& upid, const std::string& label, std::function<void(const pve::Task&)> done) {
  pve::Task t;
  if (!pve::parse_upid(upid, t)) {
    // Some calls finish at once and return no task.
    ++generation_;
    app_.info(label + ": done");
    if (done) done(t);
    return;
  }
  items_.push_back({upid, t.node, label, std::move(done), false});
  next_ = 0;
}

void TaskWatcher::tick(uint32_t now) {
  if (items_.empty() || !app_.client || static_cast<int32_t>(now - next_) < 0) return;
  next_ = now + 1000;
  for (auto& it : items_) {
    if (it.asking) continue;
    it.asking = true;
    auto client = app_.client;
    const std::string upid = it.upid, node = it.node;
    app_.poll->run(
        alive_, [client, node, upid] { return client->task_status(node, upid); },
        [this, upid](pve::Result<pve::Task> r) {
          auto pos = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.upid == upid; });
          if (pos == items_.end()) return;
          pos->asking = false;
          if (!r.ok()) {
            if (r.error.kind == pve::ErrorKind::Auth || r.error.kind == pve::ErrorKind::NotFound) items_.erase(pos);
            return;
          }
          if (r.value.running()) return;
          Item done = std::move(*pos);
          items_.erase(pos);
          ++generation_;
          if (r.value.failed()) app_.toast->show(done.label + " failed: " + r.value.status, Toast::Kind::Error, 5000);
          else if (r.value.status != "OK") app_.toast->show(done.label + ": " + r.value.status, Toast::Kind::Warning, 3500);
          else app_.toast->show(done.label + ": OK", Toast::Kind::Info, 2200);
          if (done.done) done.done(r.value);
        });
  }
}

// ---------- App ----------

void App::save() { store::save(dir, config); }

void App::remember_session() {
  if (!client) return;
  const store::Server s = client->server();
  if (store::Server* mine = config.find(s.id)) {
    mine->ticket = s.ticket;
    mine->csrf = s.csrf;
    mine->ticket_time = s.ticket_time;
    mine->pin = s.pin;
    mine->fingerprint = s.fingerprint;
  }
  save();
}

void App::connect(const store::Server& s) { nav->push(make_connect_screen(*this, s)); }

void App::signed_in() {
  config.last_server = client->server().id;
  remember_session();
  resources.clear();
  resources_at = 0;
  nav->reset(make_home_screen(*this));
}

void App::disconnect() {
  if (client) remember_session();
  client.reset();
  resources.clear();
  config.last_server.clear();
  save();
  nav->reset(make_servers_screen(*this));
}

void App::error(const pve::Error& e) {
  std::string msg = e.message;
  if (e.kind == pve::ErrorKind::Network) msg = "Cannot reach the server (" + e.message + ")";
  toast->show(msg, Toast::Kind::Error, 4000);
}

void App::info(const std::string& text) { toast->show(text, Toast::Kind::Info, 2200); }

void App::run_task(const std::string& label, std::function<pve::Result<std::string>()> work, const std::string& question,
                   bool always_ask, std::function<void()> after) {
  auto go = [this, label, work, after] {
    toast->show(label + "...", Toast::Kind::Info, 1500);
    api->run(
        std::make_shared<bool>(true), work,
        [this, label, after](pve::Result<std::string> r) {
          if (!r.ok()) {
            toast->show(label + ": " + r.error.message, Toast::Kind::Error, 5000);
            return;
          }
          tasks->watch(r.value, label, [after](const pve::Task&) {
            if (after) after();
          });
        });
  };
  if (!question.empty() && (always_ask || config.confirm_actions)) confirm(question, "", go, always_ask);
  else go();
}

void App::confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger) {
  nav->push(make_confirm_screen(*this, question, detail, std::move(yes), danger));
}

void App::pick(const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int selected) {
  nav->push(make_picker_screen(*this, title, std::move(options), std::move(chosen), selected));
}

void App::show_text(const std::string& title, std::vector<std::string> lines, bool mono) {
  nav->push(make_text_screen(*this, title, std::move(lines), mono));
}

std::vector<std::string> App::nodes(bool online_only) const {
  std::vector<std::string> out;
  for (const auto& r : resources) {
    if (r.type != "node") continue;
    if (online_only && r.status != "online") continue;
    out.push_back(r.node);
  }
  std::sort(out.begin(), out.end());
  return out;
}

const pve::Resource* App::guest(int vmid) const {
  for (const auto& r : resources) if (r.is_guest() && r.vmid == vmid) return &r;
  return nullptr;
}

uint32_t status_color(const std::string& status, bool is_template, const std::string& lock) {
  if (is_template) return color::kInfo;
  if (!lock.empty()) return color::kWarn;
  if (status == "running" || status == "online" || status == "available" || status == "OK" || status == "active") return color::kGood;
  if (status == "paused" || status == "suspended" || status == "prelaunch") return color::kWarn;
  if (status == "offline" || status == "unknown" || status == "error" || status == "failed" || status == "internal-error") return color::kBad;
  return color::kStopped;
}

std::string guest_label(const pve::Resource& g) { return std::to_string(g.vmid) + " " + (g.name.empty() ? "?" : g.name); }

// ---------- main loop ----------

namespace {
std::atomic<bool> g_quit{false};
void on_quit_signal(int) { g_quit = true; }
bool env_on(const char* n) {
  const char* v = std::getenv(n);
  return v && *v && std::string(v) != "0";
}
}  // namespace

int run() {
  App app;
  app.dir = store::config_dir();
  log::open(app.dir);
  crash::install(app.dir);
  const bool crashed_before = crash::last_run_crashed(app.dir, true);
  log::info("ProxZero %s starting, data in %s", PROXZERO_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  net::global_init();

  lv_init();
  lv_tick_set_cb(platform::tick_ms);
  auto plat = platform::create_platform();
  if (!plat || !plat->display()) {
    log::error("no display, quitting");
    return 1;
  }
  lv_obj_t* screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(color::kBg), 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

  app.fonts = load_fonts();
  bool damaged = false;
  app.config = store::load(app.dir, &damaged);
  app.demo = env_on("PROXZERO_DEMO");
  std::unique_ptr<net::Http> real = std::make_unique<net::CurlHttp>();
  std::unique_ptr<net::Http> demo = demo::make_demo_server();
  // The demo hosts answer in-process; everything else goes to the network.
  class Router : public net::Http {
   public:
    Router(net::Http& real, net::Http& demo) : real_(real), demo_(demo) {}
    net::HttpResponse send(const net::HttpRequest& q) override {
      return demo::is_demo_url(q.url) ? demo_.send(q) : real_.send(q);
    }

   private:
    net::Http& real_;
    net::Http& demo_;
  } router(*real, *demo);
  app.http = &router;

  {
    Worker api("api");
    Worker poll("poll");
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    TaskWatcher tasks(app);
    app.api = &api;
    app.poll = &poll;
    app.nav = &nav;
    app.toast = &toast;
    app.tasks = &tasks;

    if (app.demo) {
      bool have = false;
      for (const auto& s : app.config.servers) have = have || s.host == "demo.pve";
      if (!have) {
        store::Server s;
        s.id = "demo";
        s.name = "Demo cluster";
        s.host = "demo.pve";
        s.auth = store::Server::Auth::Token;
        s.token_id = "root@pam!proxzero";
        s.token_secret = "00000000-demo-demo-demo-000000000000";
        app.config.servers.insert(app.config.servers.begin(), s);
        store::Server t;
        t.id = "demo-tls";
        t.name = "Lab (self-signed)";
        t.host = "selfsigned.demo";
        t.username = "root";
        t.realm = "pam";
        app.config.servers.push_back(t);
        store::Server u;
        u.id = "demo-tfa";
        u.name = "Office (2FA)";
        u.host = "demo.pve";
        u.username = "tfa";
        u.realm = "pve";
        app.config.servers.push_back(u);
        app.save();
      }
    }

    nav.reset(make_servers_screen(app));
    nav.apply();
    // Open the last server by itself.
    if (const store::Server* last = app.config.find(app.config.last_server); last && !env_on("PROXZERO_NO_AUTOCONNECT")) {
      app.connect(*last);
      nav.apply();
    }

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("ProxZero closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("PROXZERO_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t last_frame = platform::tick_ms();
    while (!g_quit) {
      app.now = platform::tick_ms();
      keys.clear();
      if (!plat->poll(keys)) break;
      if (script && !script->tick(app.now, keys, *plat, api.busy() || poll.busy())) break;

      for (const auto& raw : keys) {
        Screen* top = nav.top();
        if (!top) continue;
        if (top->wants_raw_keys()) {
          top->on_key(raw);
          nav.apply();
          continue;
        }
        if (raw.key == Key::SwitchLanguage) {
          cz::arabic::toggle();
          toast.show(cz::arabic::active() ? "Arabic keyboard  \xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A" : "English keyboard",
                     Toast::Kind::Info, 1200);
          top->on_key(raw);
          continue;
        }
        const KeyEvent k = top->wants_text() ? raw : translate_navigation_key(raw);
        top->on_key(k);
        nav.apply();
      }

      api.pump();
      poll.pump();
      nav.apply();
      tasks.tick(app.now);
      if (Screen* top = nav.top()) top->tick(app.now);
      nav.apply();
      toast.tick(app.now);
      const uint32_t wait = lv_timer_handler();
      const uint32_t frame = std::min<uint32_t>(wait, 16);
      const uint32_t spent = platform::tick_ms() - last_frame;
      if (spent < frame) usleep((frame - spent) * 1000);
      last_frame = platform::tick_ms();
    }
    log::info("quitting");
    if (app.client) app.remember_session();
    app.save();
    nav.reset(nullptr);
    nav.apply();
    app.client.reset();
  }
  net::global_cleanup();
  log::info("bye");
  return 0;
}

}  // namespace proxzero::ui
