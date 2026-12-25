// A running configuration: live values, what happens on the wire, statistics.
#include <cctype>

#include "platform/platform.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

class RunScreen : public Screen {
 public:
  explicit RunScreen(App& app)
      : Screen(app), header_(root_, app.fonts, app.running.profile.name), values_(root_, app.fonts, 0, 38, 320, 114, 19),
        lines_(root_, app.fonts, 0, 38, 320, 114, 14, true) {
    dot_ = lv_obj_create(root_);
    lv_obj_remove_style_all(dot_);
    lv_obj_set_size(dot_, 9, 9);
    lv_obj_set_pos(dot_, 6, 24);
    lv_obj_set_style_radius(dot_, 5, 0);
    lv_obj_set_style_bg_opa(dot_, LV_OPA_COVER, 0);
    status_ = line(20, 20);
    keys_ = line(5, platform::kScreenH - 16);
    lv_obj_set_style_text_color(status_, lv_color_hex(color::kText), 0);
    values_.set_empty_text("No signals. Add some on the configuration's page.");
    lines_.set_visible(false);
  }

  void on_show() override { update(true); }

  void tick(uint32_t now) override {
    if (now - last_ < 200) return;
    last_ = now;
    update(false);
  }

  void update(bool force) {
    if (!app_.engine) return;
    Engine& e = *app_.engine;
    const Status s = e.status();
    lv_obj_set_style_bg_color(dot_, lv_color_hex(level_color(s.level)), 0);
    set(status_, s.text);
    static const char* const pages[] = {"Signals", "Log", "Details"};
    header_.set_title(app_.running.profile.name);
    header_.set_hint(std::string(pages[page_]) + "  Tab: next page");
    const bool master = is_master(app_.running.profile.role);
    set(keys_, std::string("Enter: set  ") + (master ? e.writes_on() ? "W: writing is ON  " : "W: switch writing on  " : "E: faults  ") + "S: stop");
    lv_obj_set_style_text_color(keys_, lv_color_hex(master && e.writes_on() ? color::kWarn : color::kDim), 0);
    if (page_ == 0) {
      const auto v = e.values();
      std::vector<ListView::Row> rows;
      const auto& signals = app_.running.profile.signals;
      for (size_t i = 0; i < v.size() && i < signals.size(); ++i) {
        ListView::Row r;
        r.text = signals[i].name;
        const bool on = signals[i].type == Type::Bool || is_bit_table(signals[i].area);
        r.right = (v[i].good || v[i].error.empty() ? "" : "! ") + value_text(signals[i], v[i].v);
        r.right_color = !v[i].good ? color::kStopped : on ? (v[i].v != 0 ? color::kGood : color::kDim) : e.can_set(i) ? color::kAccent : color::kText;
        r.dim = !v[i].good;
        rows.push_back(std::move(r));
      }
      values_.set_rows(std::move(rows), true);
    } else if (page_ == 1) {
      const uint64_t n = e.log.count();
      if (n == log_seen_ && !force) return;
      log_seen_ = n;
      const bool at_end = lines_.selected() + 1 >= lines_.size();
      std::vector<ListView::Row> rows;
      for (const auto& l : e.log.lines()) rows.push_back({l, ""});
      lines_.set_rows(std::move(rows), true);
      if (at_end || force) lines_.select(lines_.size() - 1);
    } else {
      std::vector<ListView::Row> rows;
      for (const auto& l : s.details) rows.push_back({l, ""});
      lines_.set_rows(std::move(rows), true);
    }
  }

  void show_page(int p) {
    page_ = (p + 3) % 3;
    values_.set_visible(page_ == 0);
    lines_.set_visible(page_ != 0);
    lines_.select(0);
    update(true);
  }

  void set_signal() {
    const auto i = static_cast<size_t>(values_.selected());
    const auto& signals = app_.running.profile.signals;
    Engine& e = *app_.engine;
    if (i >= signals.size()) return;
    const Value v = e.values()[i];
    if (!e.can_set(i)) return app_.info(!v.error.empty() ? v.error : signals[i].wave != Wave::Manual ? "This signal changes by itself" : "The other side sets this value");
    if (!e.writes_on()) return app_.info("Writing is off. W switches it on.");
    if (signals[i].type == Type::Bool || is_bit_table(signals[i].area)) {
      if (const std::string err = e.set_value(i, v.v == 0); !err.empty()) app_.error(err);
      return update(true);
    }
    app_.ask(signals[i].name, signals[i].unit.empty() ? "Value" : signals[i].unit, value_text(signals[i], v.v, false), address_text(signals[i], app_.running.profile.one_based),
             [this, i](const std::string& t) -> std::string {
               double n = 0;
               if (!parse_value(t, n)) return "That isn't a number";
               return app_.engine ? app_.engine->set_value(i, n) : "It isn't running any more";
             });
  }

  void toggle_writes() {
    Engine& e = *app_.engine;
    if (e.writes_on()) return e.set_writes(false), update(true);
    const Profile& p = app_.running.profile;
    const auto level = e.status().level;
    if (level == Status::Level::Waiting || level == Status::Level::Error) return app_.info("Not connected yet");
    std::string detail = p.role == Role::PnController ? "The outputs of \"" + p.peer + "\" get the values in this list at once: "
                                                      : "Values you set, and signals that change by themselves, are written to the slave. ";
    if (p.role == Role::PnController) {
      std::string list;
      const auto v = e.values();
      int n = 0;
      for (size_t i = 0; i < p.signals.size(); ++i)
        if (p.signals[i].area == Area::PnOutput && ++n <= 3) list += (n > 1 ? ", " : "") + p.signals[i].name + " " + value_text(p.signals[i], v[i].v);
      detail += list + (n > 3 ? " and " + std::to_string(n - 3) + " more" : "") + ". ";
    }
    app_.confirm("Switch writing ON?", detail + "Real equipment can move. Make sure nobody is near it.", [this] {
      if (!app_.engine) return;
      app_.engine->set_writes(true);
      if (!app_.engine->writes_on()) app_.error("The connection was lost. Writing stays off.");
      update(true);
    }, true);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc || !app_.engine) return app_.nav->pop(), true;
    if (k.key == Key::Tab) return show_page(page_ + 1), true;
    if (k.key == Key::Enter) {
      if (page_ == 0) set_signal();
      else if (lines_.size()) app_.show_text("Line", {lines_.rows()[static_cast<size_t>(lines_.selected())].text}, false);
      return true;
    }
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      const bool master = is_master(app_.running.profile.role);
      if (c == 's') {
        app_.confirm("Stop \"" + app_.running.profile.name + "\"?", "", [this] {
          app_.stop();
          app_.nav->pop();
        });
        return true;
      }
      if (c == 'w' && master) return toggle_writes(), true;
      if (c == 'e' && !app_.engine->faults().empty()) {
        app_.pick("Simulate a fault", app_.engine->faults(), [this](int i) { if (app_.engine) app_.engine->set_fault(i); }, app_.engine->fault());
        return true;
      }
    }
    return page_ == 0 ? values_.handle_key(k) : lines_.handle_key(k);
  }

 private:
  lv_obj_t* line(int x, int y) {
    lv_obj_t* l = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_set_width(l, platform::kScreenW - x - 5);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(app_.fonts.small));
    lv_obj_set_pos(l, x, y);
    return l;
  }
  // Only changed text is drawn again.
  static void set(lv_obj_t* l, const std::string& t) {
    auto* old = static_cast<std::string*>(lv_obj_get_user_data(l));
    if (!old) {
      old = new std::string("\x01");
      lv_obj_set_user_data(l, old);
      lv_obj_add_event_cb(l, [](lv_event_t* e) { delete static_cast<std::string*>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))); }, LV_EVENT_DELETE, nullptr);
    }
    if (*old == t) return;
    *old = t;
    lv_label_set_text(l, t.c_str());
  }

  Header header_;
  ListView values_, lines_;
  lv_obj_t *dot_, *status_, *keys_;
  int page_ = 0;
  uint32_t last_ = 0;
  uint64_t log_seen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_run_screen(App& app) { return std::make_unique<RunScreen>(app); }

}  // namespace fieldrack::ui
