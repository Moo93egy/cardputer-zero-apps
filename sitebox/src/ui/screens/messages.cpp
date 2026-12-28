// What the devices report (syslog), newest first.
#include <algorithm>
#include <cctype>
#include <deque>
#include <filesystem>
#include <set>

#include "box/messages.h"
#include "ui/app.h"
#include "ui/form.h"

namespace sitebox::ui {
namespace {
using nlohmann::json;

uint32_t severity_color(int s) { return s <= 3 ? color::kBad : s == 4 ? color::kWarn : s == 5 ? color::kInfo : color::kStopped; }

// ".21" for a neighbour of the Zero: more room for the text.
std::string short_ip(const std::string& ip, const std::string& own) {
  const size_t dot = ip.rfind('.');
  return !own.empty() && own.compare(0, dot + 1, ip, 0, dot + 1) == 0 ? ip.substr(dot) : ip;
}

class MessagesScreen : public Screen {
 public:
  explicit MessagesScreen(App& app) : Screen(app), header_(root_, app.fonts, "Messages"), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    header_.set_hint("P: problems  D: device  U: to USB");
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot_, 6, 155);
    lv_obj_set_size(foot_, 308, 14);
    lv_label_set_long_mode(foot_, LV_LABEL_LONG_MODE_DOTS);
  }
  void on_show() override { refresh(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i >= shown_.size()) return true;
      const json& m = shown_[i];
      const std::string app = m["app"], host = m["host"];
      app_.show_text(severity_word(m["severity"]), m["text"].get<std::string>() + "\n\nFrom: " + m["from"].get<std::string>() + (host.empty() ? "" : " (" + host + ")") + (app.empty() ? "" : "\nPart: " + app) +
                                                       "\nArrived: " + clock_text(m["time"], "%Y-%m-%d %H:%M:%S"));
      return true;
    }
    if (k.key == Key::Char) {
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 'p': problems_ = !problems_, fill(0); return true;
        case 'd': pick_device(); return true;
        case 'u': save(); return true;
        default: break;
      }
    }
    return list_.handle_key(k);
  }

 private:
  void pick_device() {
    std::set<std::string> from;
    for (const auto& m : items_) from.insert(m["from"].get<std::string>());
    std::vector<std::string> names{"All devices"};
    names.insert(names.end(), from.begin(), from.end());
    const auto at = std::find(names.begin(), names.end(), device_);
    app_.nav->push(make_picker_screen(app_, "Messages from", names, [this, names](int i) {
      device_ = i ? names[static_cast<size_t>(i)] : "";
      fill(0);
    }, at == names.end() ? 0 : static_cast<int>(at - names.begin())));
  }

  void save() {
    std::vector<std::string> files;
    std::error_code ec;
    const std::string dir = std::filesystem::path(app_.status.value("files_dir", "")).parent_path().string() + "/messages";
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) files.push_back(it->path().string());
    if (files.empty()) return app_.error("There are no messages to save");
    copy_to_drive(app_, alive_, std::move(files));
  }

  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.work->run(alive_, [l = app_.link, after = newest_]() mutable {
      json out = json::array(), r;
      do {
        r = l->call({{"do", "messages"}, {"after", after}});
        if (!r.value("ok", false)) break;
        for (auto& m : r["messages"]) after = m["id"], out.push_back(std::move(m));
      } while (r["messages"].size() >= 300);
      return json{{"messages", out}, {"status", l->call({{"do", "status"}})}};
    }, [this](json r) {
      loading_ = false;
      if (!r["status"].value("ok", false)) return app_.error(r["status"].value("error", "The service does not answer"));
      app_.status = r["status"];
      int fresh = 0;
      for (auto& m : r["messages"]) {
        newest_ = m["id"];
        fresh += wanted(m);
        items_.push_front(std::move(m));
      }
      while (items_.size() > 1000) items_.pop_back();
      fill(fresh, r["messages"].empty());
    });
  }

  bool wanted(const json& m) const { return (!problems_ || m["severity"].get<int>() <= 4) && (device_.empty() || m["from"] == device_); }

  // `fresh`: rows that came in at the top. A row the person chose stays chosen.
  void fill(int fresh, bool same = false) {
    const json& s = app_.status["log"];
    const bool on = s.value("on", false);
    list_.set_empty_text(!on ? "Off. Switch it on with Space on the first screen." : items_.empty() ? "No message has arrived yet." : "Nothing matches.");
    const std::string own = app_.status["port"].value("address", ""), text = s.value("text", "");
    std::string foot = !on ? "Off. Earlier messages are still here." : s["state"] != "on" ? text : items_.empty() ? "Devices send them to " + own.substr(0, own.find('/')) + ", port 514" : (device_.empty() ? "All devices" : device_) + std::string(problems_ ? ", only problems" : ", everything") + ". " + text;
    lv_label_set_text(foot_, foot.c_str());
    if (same) return;
    shown_.clear();
    std::vector<ListView::Row> rows;
    for (const auto& m : items_) {
      if (!wanted(m)) continue;
      shown_.push_back(m);
      rows.push_back({clock_text(m["time"], "%H:%M  ") + (m["text"].get<std::string>().empty() ? m["app"] : m["text"]).get<std::string>().substr(0, 80), device_.empty() ? short_ip(m["from"], own) : "", false, severity_color(m["severity"]), 0});
    }
    const int selected = list_.selected();
    list_.set_rows(std::move(rows), true);
    if (selected > 0) list_.select(selected + fresh);
  }

  Header header_;
  ListView list_;
  lv_obj_t* foot_;
  std::deque<json> items_;
  std::vector<json> shown_;
  std::string device_;
  bool problems_ = false;
  uint64_t newest_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_messages_screen(App& app) { return std::make_unique<MessagesScreen>(app); }

}  // namespace sitebox::ui
