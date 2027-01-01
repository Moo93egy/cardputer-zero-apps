// Network tap: pick the two ports, start / stop the bridge, see what passes through.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "platform/platform.h"
#include "ui/app.h"

namespace zeroshark::ui {

namespace {

const char* const kPlay = "\xE2\x96\xB6  ";  // ▶
const char* const kStop = "\xE2\x96\xA0  ";  // ■
const char* const kArrow = " \xE2\x86\x92 ";  // →

class TapScreen : public Screen {
 public:
  explicit TapScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "Network tap"), list_(root_, app.fonts, 0, 19, 320, 76, 19) {
    header_.set_hint("Enter pick  \xE2\x86\x90\xE2\x86\x92 port  Esc back");
    detail_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_width(detail_, platform::kScreenW - 10);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(detail_, 5, 99);
    list_.on_change = [this](int) { show(); };
  }

  void on_show() override {
    load_ports();
    show();
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000) return;
    last_ = now;
    if (!app_.tap.busy()) load_ports();
    show();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return leave(), true;
    if (k.key == Key::Enter) return activate(), true;
    const int r = list_.selected();
    const bool port_row = !app_.tap.busy() && (r == 1 || r == 2);
    if (port_row && (k.key == Key::Left || k.key == Key::Right)) {
      cycle(r == 1, k.key == Key::Right ? 1 : -1);
      return true;
    }
    if (k.key == Key::Char && (k.ch == 'r' || k.ch == 'R')) return on_show(), true;
    const bool used = list_.handle_key(k);
    if (used) show();
    return used;
  }

 private:
  std::string& side(bool a) { return a ? app_.config.tap_a : app_.config.tap_b; }

  void load_ports() {
    ports_ = cap::list_tap_ports("/sys/class/net", "/proc/net/route", std::getenv("ZEROSHARK_TAP_VIRTUAL") != nullptr);
    const auto known = [this](const std::string& n) {
      return std::any_of(ports_.begin(), ports_.end(), [&](const cap::TapPort& p) { return p.name == n; });
    };
    // Keep the chosen pair while both ports are there; else the usual pair.
    if (!known(app_.config.tap_a) || !known(app_.config.tap_b) || app_.config.tap_a == app_.config.tap_b)
      cap::default_tap_pair(ports_, app_.config.tap_a, app_.config.tap_b);
  }

  const cap::TapPort* port(const std::string& n) const {
    for (const auto& p : ports_)
      if (p.name == n) return &p;
    return nullptr;
  }

  void cycle(bool a, int dir) {
    if (ports_.size() < 2) return;
    std::string& mine = side(a);
    const std::string& other = side(!a);
    int i = 0;
    for (size_t n = 0; n < ports_.size(); ++n)
      if (ports_[n].name == mine) i = static_cast<int>(n);
    const int count = static_cast<int>(ports_.size());
    for (int step = 0; step < count; ++step) {
      i = (i + dir + count) % count;
      if (ports_[static_cast<size_t>(i)].name != other) break;
    }
    mine = ports_[static_cast<size_t>(i)].name;
    app_.save();
    show();
  }

  ListView::Row port_row(const char* title, const std::string& name, bool locked) const {
    ListView::Row r;
    r.text = title;
    const cap::TapPort* p = port(name);
    if (!p) {
      r.right = name.empty() ? "none" : name + "  not there";
      r.dot = color::kBad;
      return r;
    }
    r.right = p->name + "  " + p->kind_label() + "  " + p->link_label();
    r.dot = p->carrier ? color::kGood : color::kWarn;
    if (p->default_route) r.dot = color::kBad;
    r.dim = locked;
    return r;
  }

  void show() {
    const auto st = app_.tap.status();
    const bool busy = app_.tap.busy();
    std::vector<ListView::Row> rows;
    ListView::Row first;
    first.bg = color::kStartRow;
    if (st.phase == cap::Tap::Phase::Preparing || st.phase == cap::Tap::Phase::Checking) {
      first.text = "Checking the ports for a loop...";
      first.dim = true;
    } else if (st.phase == cap::Tap::Phase::Running) {
      first.text = std::string(kPlay) + (app_.tap_capture && app_.capture.running() ? "Back to the packet list" : "Capture on the tap");
    } else {
      first.text = std::string(kPlay) + "Start the tap";
    }
    rows.push_back(first);
    rows.push_back(port_row("Port A", busy ? st.a : app_.config.tap_a, busy));
    rows.push_back(port_row("Port B", busy ? st.b : app_.config.tap_b, busy));
    if (st.phase == cap::Tap::Phase::Running) {
      ListView::Row stop;
      stop.text = std::string(kStop) + "Stop the tap";
      rows.push_back(stop);
    }
    list_.set_rows(rows, true);

    std::string s;
    uint32_t c = color::kText;
    if (st.phase == cap::Tap::Phase::Running) {
      const auto pk = [](uint64_t p, uint64_t b) { return cap::human_count(p) + " packets, " + cap::human_bytes(b); };
      // What came in on A went out on B, and the other way round.
      s = st.a + kArrow + st.b + ":  " + pk(st.side_a.rx_packets, st.side_a.rx_bytes) + "\n" + st.b + kArrow + st.a + ":  " +
          pk(st.side_b.rx_packets, st.side_b.rx_bytes);
      const uint64_t drops = st.side_a.dropped + st.side_b.dropped;
      char t[32];
      std::snprintf(t, sizeof t, "%02lld:%02lld", static_cast<long long>(st.running_s / 60), static_cast<long long>(st.running_s % 60));
      s += "\nDropped by the Zero: " + cap::human_count(drops) + "    running " + t;
      for (const auto& w : st.warnings) s += "\n" + w;
      if (st.warnings.empty()) s += "\nWireshark on a PC: Start page > Live view (L)";
      if (drops) c = color::kWarn;
    } else if (busy) {
      s = "Listening on both ports for a moment. The Zero sends nothing while it listens.";
    } else {
      if (st.phase == cap::Tap::Phase::Failed && !st.error.empty()) {
        s = st.error;
        c = color::kBad;
      } else {
        const auto w = cap::tap_pair_warnings(ports_, app_.config.tap_a, app_.config.tap_b);
        if (!w.empty()) {
          s = w.front();
          if (w.size() > 1) s += "\n" + w[1];
          c = (s.find("carries") != std::string::npos || s.find("needs two") != std::string::npos ||
               s.find("not there") != std::string::npos) ? color::kBad : color::kWarn;
        } else {
          s = "Put the Zero between two devices, one cable to each port. Their traffic passes through and "
              "is captured. They lose their connection when the tap stops or the Zero is off.";
        }
      }
    }
    lv_label_set_text(detail_, s.c_str());
    lv_obj_set_style_text_color(detail_, lv_color_hex(c), 0);
  }

  void activate() {
    const int r = list_.selected();
    const auto phase = app_.tap.status().phase;
    if (phase == cap::Tap::Phase::Preparing || phase == cap::Tap::Phase::Checking) return;
    if (phase == cap::Tap::Phase::Running) {
      if (r == 0) {
        if (!(app_.tap_capture && app_.capture.running())) {
          if (app_.capture.running()) app_.stop_capture();
          if (!app_.start_tap_capture().empty()) return;
        }
        app_.nav->push(make_capture_screen(app_));
      } else if (r == 3) {
        ask_stop();
      }
      return;
    }
    if (r == 1 || r == 2) {
      pick_port(r == 1);
      return;
    }
    start();
  }

  void pick_port(bool a) {
    std::vector<std::string> labels;
    int sel = 0;
    for (size_t n = 0; n < ports_.size(); ++n) {
      const auto& p = ports_[n];
      std::string l = p.name + "  " + p.kind_label() + "  " + p.link_label();
      if (!p.product.empty() && !p.builtin) l += "  " + p.product;
      labels.push_back(l);
      if (p.name == side(a)) sel = static_cast<int>(n);
    }
    if (labels.empty()) {
      app_.error("No Ethernet port found. Plug in a USB Ethernet adapter.");
      return;
    }
    std::vector<std::string> names;
    for (const auto& p : ports_) names.push_back(p.name);
    App& app = app_;
    app_.pick(a ? "Port A" : "Port B", labels, [&app, a, names](int i) {
      if (i < 0 || i >= static_cast<int>(names.size())) return;
      std::string& mine = a ? app.config.tap_a : app.config.tap_b;
      std::string& other = a ? app.config.tap_b : app.config.tap_a;
      if (names[static_cast<size_t>(i)] == other) other = mine;  // picking the other side's port swaps them
      mine = names[static_cast<size_t>(i)];
      app.save();
    }, sel);
  }

  void start() {
    const auto w = cap::tap_pair_warnings(ports_, app_.config.tap_a, app_.config.tap_b);
    for (const auto& x : w)
      if (x.find("needs two") != std::string::npos || x.find("different") != std::string::npos ||
          x.find("not there") != std::string::npos || x.find("already in bridge") != std::string::npos) {
        app_.error(x);
        return;
      }
    const bool takes_network = std::any_of(w.begin(), w.end(), [](const std::string& x) { return x.find("carries") != std::string::npos; });
    App& app = app_;
    const auto go = [&app] {
      if (std::string e = app.tap.start(app.config.tap_a, app.config.tap_b); !e.empty()) app.error(e);
    };
    if (takes_network) {
      app_.confirm("Take over the Zero's network port?",
                   "The Zero's own network connection goes through this port. It drops while the tap runs.", go, true);
      return;
    }
    app_.confirm("Start the tap?",
                 app_.config.tap_a + " and " + app_.config.tap_b +
                     " are joined. While it runs they have no address and send nothing. Devices on them lose their "
                     "connection when the tap stops or the Zero is off.",
                 go);
  }

  void ask_stop() {
    App& app = app_;
    app_.confirm("Stop the tap?", "The two devices lose their connection to each other until they are cabled directly.",
                 [&app] {
                   app.stop_tap();
                   app.info("Tap stopped, ports back as they were");
                 },
                 true);
  }

  void leave() {
    if (!app_.tap.busy()) {
      app_.nav->pop();
      return;
    }
    App& app = app_;
    app_.pick("The tap is running", {"Keep it running", "Stop the tap", "Stay here"}, [&app](int i) {
      if (i == 0) {
        app.nav->pop();
      } else if (i == 1) {
        app.stop_tap();
        app.nav->pop();
      }
    });
  }

  Header header_;
  ListView list_;
  lv_obj_t* detail_;
  std::vector<cap::TapPort> ports_;
  uint32_t last_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_tap_screen(App& app) { return std::make_unique<TapScreen>(app); }

}  // namespace zeroshark::ui
