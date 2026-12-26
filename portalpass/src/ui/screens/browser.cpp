// The full browser: Chromium's picture on our screen.
#include <algorithm>
#include <cstring>
#include <fstream>

#include "platform/platform.h"
#include "portal/browser.h"
#include "ui/app.h"
#include "ui/form.h"

namespace portalpass::ui {
namespace {

constexpr int kViewH = platform::kScreenH - 16;
// Not https and not the 204 address: the portal must be able to answer in its place with a page.
constexpr const char* kStartPage = "http://detectportal.firefox.com/success.txt";

int free_memory_mb() {
  std::ifstream f("/proc/meminfo");
  std::string k;
  long v = 0;
  while (f >> k >> v) {
    if (k == "MemAvailable:") return static_cast<int>(v / 1024);
    f.ignore(100, '\n');
  }
  return 9999;
}

class BrowserScreen : public Screen {
 public:
  BrowserScreen(App& app, std::function<void()> closed) : Screen(app), closed_(std::move(closed)), browser_(app.dns) {
    buf_.assign(static_cast<size_t>(platform::kScreenW * kViewH), 0);
    canvas_ = lv_canvas_create(root_);
    lv_canvas_set_buffer(canvas_, buf_.data(), platform::kScreenW, kViewH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(canvas_, 0, 0);
    pointer_ = lv_obj_create(root_);
    lv_obj_remove_style_all(pointer_);
    lv_obj_set_size(pointer_, 11, 11);
    lv_obj_set_style_radius(pointer_, 6, 0);
    lv_obj_set_style_border_width(pointer_, 3, 0);
    lv_obj_set_style_border_color(pointer_, lv_color_hex(0xFF2D6B), 0);
    lv_obj_add_flag(pointer_, LV_OBJ_FLAG_HIDDEN);
    hello_ = make_label(root_, app.fonts.normal, color::kText, "Starting Chromium...\nThis can take half a minute on the Zero.\n\nTab: next field   Enter: press\nUp/Down: scroll   Esc: menu");
    lv_obj_set_pos(hello_, 14, 28);
    bar_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_size(bar_, 262, 15);
    lv_obj_set_pos(bar_, 4, kViewH + 1);
    lv_label_set_long_mode(bar_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t* menu = make_label(root_, app.fonts.small, color::kAccent, "Esc: menu");
    lv_obj_align(menu, LV_ALIGN_BOTTOM_RIGHT, -4, 0);

    portal::Browser::Options o;
    o.profile_dir = app.dir + "/browser";
    o.width = platform::kScreenW;
    o.height = kViewH;
    o.zoom = app.config.zoom / 100.0;
    if (app.config.phone_page) o.user_agent = "Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Mobile Safari/537.36";
    std::string error;
    if (!browser_.start(kStartPage, o, error)) {
      lv_label_set_text(hello_, error.c_str());
    } else if (free_memory_mb() < 90) {
      app.toast->show("Little memory left. Close other apps if the page does not come.", Toast::Kind::Warning, 5000);
    }
    next_check_ = app.now + 8000;
  }

  ~BrowserScreen() override { keep_log(); }

  bool wants_text() const override { return true; }

  void tick(uint32_t now) override {
    if (browser_.take_frame(frame_)) {
      const int w = std::min(frame_.w, platform::kScreenW), h = std::min(frame_.h, kViewH);
      std::fill(buf_.begin(), buf_.end(), 0);
      for (int y = 0; y < h; ++y) {
        std::memcpy(&buf_[static_cast<size_t>(y * platform::kScreenW)], &frame_.rgb565[static_cast<size_t>(y * frame_.w)], static_cast<size_t>(w) * 2);
      }
      lv_obj_invalidate(canvas_);
      lv_obj_add_flag(hello_, LV_OBJ_FLAG_HIDDEN);
    }
    const auto i = browser_.info();
    if (i.certificate && !asked_certificate_) {
      asked_certificate_ = true;
      app_.confirm("Trust this portal's certificate?", i.trouble + ".\n\nOnly on a Wi-Fi you know: your password goes to this server. This counts until you close the page.",
                   [this] { browser_.ignore_certificates(); }, true);
    }
    std::string text = i.trouble;
    if (text.empty()) text = (i.loading ? "Loading  " : "") + (i.title.empty() || i.title.find('?') != std::string::npos ? net::parse_url(i.url).host : i.title);
    if (text != shown_) {
      shown_ = text;
      lv_label_set_text(bar_, text.c_str());
      lv_obj_set_style_text_color(bar_, lv_color_hex(i.trouble.empty() ? color::kDim : color::kBad), 0);
    }
    // The portal says little when it opens the network, so look for ourselves.
    if (static_cast<int32_t>(now - next_check_) >= 0 && !checking_ && i.requests > 0) {
      checking_ = true;
      auto e = app_.engine;
      app_.work->run(alive_, [e] { return e->online(true); }, [this](bool online) {
        checking_ = false;
        next_check_ = app_.now + 8000;
        if (online && !was_online_) app_.toast->show("You are online. Esc, then Close.", Toast::Kind::Info, 4000);
        was_online_ = online;
      });
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      menu();
      return true;
    }
    if (pointer_on_) {
      const int step = k.repeat ? 12 : 6;
      switch (k.key) {
        case Key::Up: move(0, -step); return true;
        case Key::Down: move(0, step); return true;
        case Key::Left: move(-step, 0); return true;
        case Key::Right: move(step, 0); return true;
        case Key::Enter: browser_.click(px_, py_); return true;
        default: break;
      }
    }
    switch (k.key) {
      case Key::Up: browser_.scroll(-90); break;
      case Key::Down: browser_.scroll(90); break;
      case Key::PageUp: browser_.scroll(-180); break;
      case Key::PageDown: browser_.scroll(180); break;
      case Key::Left: browser_.key("ArrowLeft", "", 37); break;
      case Key::Right: browser_.key("ArrowRight", "", 39); break;
      case Key::Tab: browser_.key("Tab", "", 9); break;
      case Key::Enter: browser_.key("Enter", "\r", 13); break;
      case Key::Backspace: browser_.key("Backspace", "", 8); break;
      case Key::Delete: browser_.key("Delete", "", 46); break;
      case Key::Char: browser_.key(std::string(1, k.ch), std::string(1, k.ch), k.ch == ' ' ? 32 : 0); break;
      default: return false;
    }
    return true;
  }

 private:
  void move(int dx, int dy) {
    px_ += dx;
    py_ += dy;
    if (py_ < 0 || py_ >= kViewH) browser_.scroll(dy * 6);
    px_ = std::clamp(px_, 0, platform::kScreenW - 1);
    py_ = std::clamp(py_, 0, kViewH - 1);
    lv_obj_set_pos(pointer_, px_ - 5, py_ - 5);
  }

  void menu() {
    std::vector<std::string> names = {"Back to the page"};
    std::vector<std::function<void()>> go = {[] {}};
    auto add = [&](const std::string& n, std::function<void()> f) {
      names.push_back(n);
      go.push_back(std::move(f));
    };
    add("Fill in my sign-in", [this] { fill_form(); });
    add(pointer_on_ ? "Pointer: off" : "Pointer: arrows move it, Enter clicks", [this] {
      pointer_on_ = !pointer_on_;
      if (pointer_on_) lv_obj_remove_flag(pointer_, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(pointer_, LV_OBJ_FLAG_HIDDEN);
      move(0, 0);
    });
    add("Bigger text", [this] { zoom(15); });
    add("Smaller text", [this] { zoom(-15); });
    add("Load the page again", [this] { browser_.navigate(kStartPage); });
    add("Previous page", [this] { browser_.back(); });
    add("Close and check the network", [this] {
      keep_log();
      auto closed = closed_;
      app_.nav->pop();
      closed();
    });
    app_.nav->push(make_picker_screen(app_, "Page menu", names, [go](int i) { go[static_cast<size_t>(i)](); }, 0));
  }

  void zoom(int by) {
    app_.config.zoom = std::clamp(app_.config.zoom + by, 40, 150);
    app_.save();
    browser_.set_zoom(app_.config.zoom / 100.0);
  }

  // Asks for the values here, not in the page: they stay out of the report, and can be kept.
  void fill_form() {
    const std::string origin = net::parse_url(browser_.info().url).origin(), network = app_.state.net.ssid;
    const store::Login* l = app_.config.find(network, origin);
    auto value = [&](const char* k) { return l && l->values.count(k) ? l->values.at(k) : std::string(); };
    std::vector<Field> f = {note_field("For " + net::parse_url(origin).host), text_field("user", "User", value("user"), "The first box on the page"),
                            password_field("id", "Password or ID", "The second box on the page"),
                            toggle_field("remember", "Remember", l != nullptr, "Keep it on this device for " + network), button_field("ok", "Fill in")};
    f[2].value = value("id");
    auto form = std::make_unique<FormScreen>(app_, "Fill in the page", std::move(f), [this, origin, network](FormScreen& fs, const std::string&) {
      const std::string user = fs.value("user"), id = fs.value("id");
      app_.engine->redactor().add_secret(user);
      app_.engine->redactor().add_secret(id);
      auto& all = app_.config.logins;
      all.erase(std::remove_if(all.begin(), all.end(), [&](const store::Login& x) { return x.network == network && x.origin == origin; }), all.end());
      if (fs.on("remember")) all.push_back({network, origin, {{"user", user}, {"id", id}}, false});
      app_.save();
      browser_.fill({}, user, id);
      app_.nav->pop();
    });
    app_.nav->push(std::move(form));
  }

  void keep_log() {
    app_.browser_log = browser_.log();
    app_.write_report();
  }

  std::function<void()> closed_;
  portal::Browser browser_;
  portal::Frame frame_;
  std::vector<uint16_t> buf_;
  lv_obj_t *canvas_, *pointer_, *hello_, *bar_;
  std::string shown_ = "?";
  bool pointer_on_ = false, asked_certificate_ = false, checking_ = false, was_online_ = false;
  int px_ = platform::kScreenW / 2, py_ = kViewH / 2;
  uint32_t next_check_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_browser_screen(App& app, std::function<void()> closed) {
  return std::make_unique<BrowserScreen>(app, std::move(closed));
}

}  // namespace portalpass::ui
