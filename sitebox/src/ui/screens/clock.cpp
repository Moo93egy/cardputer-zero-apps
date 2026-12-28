// The Zero's clock, how good it is, and which devices asked for it.
#include <algorithm>
#include <cctype>
#include <ctime>

#include "ui/app.h"
#include "ui/form.h"

namespace sitebox::ui {
namespace {
using nlohmann::json;

std::unique_ptr<Screen> make_clock_form(App& app) {
  const auto now = static_cast<int64_t>(std::time(nullptr));
  return std::make_unique<FormScreen>(app, "Set the clock", std::vector<Field>{
      text_field("date", "Date", clock_text(now, "%Y-%m-%d"), "Year-month-day"), text_field("time", "Time", clock_text(now, "%H:%M:%S"), "The local time"),
      button_field("set", "Set it now"), note_field("Type a time just ahead and press at that moment."), note_field("With internet the Zero sets it by itself again.")},
      [&app](FormScreen& fs, const std::string&) {
    std::tm tm{};
    const std::string text = fs.value("date") + " " + fs.value("time") + (std::count(fs.value("time").begin(), fs.value("time").end(), ':') == 1 ? ":00" : "");
    const char* end = strptime(text.c_str(), "%Y-%m-%d %H:%M:%S", &tm);
    if (!end || *end) return fs.set_status("It must look like 2026-12-28 and 14:05:00", true);
    tm.tm_isdst = -1;
    const auto to = static_cast<int64_t>(std::mktime(&tm));
    fs.set_busy(true, "Setting...");
    app.ask(fs.alive(), {{"do", "clock"}, {"time", to}}, [&app, &fs](json r) {
      fs.set_busy(false);
      if (!r.value("ok", false)) return fs.set_status(r.value("error", ""), true);
      app.info("The clock is set");
      app.nav->pop();
    });
  });
}

class ClockScreen : public Screen {
 public:
  explicit ClockScreen(App& app) : Screen(app), header_(root_, app.fonts, "Time"), list_(root_, app.fonts, 4, 94, 312, 76, 19) {
    header_.set_hint("S: set the clock");
    time_ = make_label(root_, app.fonts.huge, color::kText, "");
    lv_obj_set_pos(time_, 10, 19);
    date_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(date_, 180, 28);
    quality_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(quality_, 10, 61);
    lv_obj_set_width(quality_, 302);
    lv_label_set_long_mode(quality_, LV_LABEL_LONG_MODE_WRAP);
    list_.set_empty_text("");
  }
  void on_show() override {
    refresh();
    draw_clock();
  }
  void tick(uint32_t now) override {
    draw_clock();
    if (now - last_ >= 1000) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) app_.nav->pop();
    else if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 's') app_.nav->push(make_clock_form(app_));
    else return list_.handle_key(k);
    return true;
  }

 private:
  void draw_clock() {
    const auto now = static_cast<int64_t>(std::time(nullptr));
    if (now == shown_) return;
    shown_ = now;
    lv_label_set_text(time_, clock_text(now, "%H:%M:%S").c_str());
    std::string zone = clock_text(now, "%z");
    if (zone.size() == 5) zone = "UTC" + zone.substr(0, 3) + ":" + zone.substr(3);
    lv_label_set_text(date_, (clock_text(now, "%a %e %b %Y") + "\n" + zone).c_str());
  }
  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.work->run(alive_, [l = app_.link] { return json{{"status", l->call({{"do", "status"}})}, {"askers", l->call({{"do", "askers"}})}}; }, [this](json r) {
      loading_ = false;
      if (!r["status"].value("ok", false)) return app_.error(r["status"].value("error", "The service does not answer"));
      app_.status = r["status"];
      const json& c = app_.status["clock"];
      const std::string source = c["source"];
      const int64_t since = c["since"], now = c["now"], age = now - since;
      // A crystal is off by up to about 4 seconds a day.
      const std::string off = age < 21600 ? "Right to about a second." : "It may be off by about " + std::to_string(age / 21600 + 1) + " s.";
      std::string text;
      uint32_t col = color::kDim;
      if (source == "internet") text = "Set from the internet " + ago(since, now) + ". " + off, col = color::kGood;
      else if (source == "hand") text = "Set by hand " + ago(since, now) + ", so only as good as that.", col = color::kWarn;
      else if (source == "wrong") text = "The clock is wrong. Press S to set it; until then devices are told not to use it.", col = color::kBad;
      else text = "Not checked since the Zero was switched on: it may be far off. Compare it, and press S to set it.", col = color::kWarn;
      lv_label_set_text(quality_, text.c_str());
      lv_obj_set_style_text_color(quality_, lv_color_hex(col), 0);
      const json& s = app_.status["time"];
      list_.set_empty_text(!s.value("on", false) ? "Off. Switch it on with Space on the first screen." : s["state"] == "on" ? "No device has asked for the time yet." : s.value("text", ""));
      std::vector<ListView::Row> rows;
      for (const auto& a : r["askers"].value("askers", json::array()))
        rows.push_back({a["ip"].get<std::string>(), "asked " + std::to_string(a["count"].get<uint64_t>()) + "x, " + ago(a["last"], now), false, a["set"] ? color::kGood : color::kBad, 0});
      list_.set_rows(std::move(rows), true);
    });
  }
  Header header_;
  ListView list_;
  lv_obj_t *time_, *date_, *quality_;
  int64_t shown_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_clock_screen(App& app) { return std::make_unique<ClockScreen>(app); }

}  // namespace sitebox::ui
