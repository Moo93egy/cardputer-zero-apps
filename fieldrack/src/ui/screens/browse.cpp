// What an OPC server offers: folders and values. Enter adds a value to the signals or takes it out.
#include <algorithm>

#include "platform/platform.h"
#include "sim/browser.h"
#include "ui/app.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

class BrowseScreen : public Screen {
 public:
  BrowseScreen(App& app, store::Entry e)
      : Screen(app), e_(std::move(e)), browser_(make_browser(e_.profile)), header_(root_, app.fonts, "Browse"), list_(root_, app.fonts, 0, 23, 320, 110, 22), keys_(root_, app.fonts) {
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(status_, platform::kScreenW - 16);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(status_, 8, platform::kScreenH - kKeyBarH - 17);
    open({"", "Server"});
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (path_.size() < 2) return app_.nav->pop(), true;
      if (busy_) return true;
      path_.pop_back();
      const Place back = path_.back();
      path_.pop_back();
      return open(back), true;
    }
    if (busy_) return true;
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(list_.selected());
      if (i >= items_.size()) {
        if (!failed_.empty()) again();
        return true;
      }
      if (!items_[i].value) {
        path_.back().row = static_cast<int>(i);
        return open({items_[i].id, items_[i].name}), true;
      }
      return toggle(items_[i]), true;
    }
    if (k.key == Key::Char && (k.ch == 'a' || k.ch == 'A')) return add_all(), true;
    const bool used = list_.handle_key(k);
    describe();
    return used;
  }

 private:
  struct Place {
    std::string id, name;
    int row = 0;
  };

  void again() {
    const Place p = path_.back();
    path_.pop_back();
    open(p);
  }

  void open(const Place& p) {
    path_.push_back(p);
    busy_ = true;
    items_.clear();
    list_.set_empty_text(path_.size() == 1 ? "Connecting..." : "Reading...");
    list_.set_rows({});
    header_.set_title(p.name);
    header_.set_hint("");
    keys_.set({{"Esc", "back"}});
    describe();
    struct Result {
      std::string error;
      std::vector<BrowseItem> items;
    };
    app_.io->run(alive_, [b = browser_, id = p.id] {
      Result r;
      r.error = b->open(id, r.items);
      return r;
    }, [this](Result r) {
      busy_ = false;
      items_ = std::move(r.items);
      failed_ = r.error;
      list_.set_empty_text(r.error.empty() ? "Nothing in here" : r.error);
      const bool values = std::any_of(items_.begin(), items_.end(), [](const BrowseItem& i) { return i.value; });
      if (!r.error.empty()) keys_.set({{"Enter", "try again"}, {"Esc", "back"}});
      else if (values) keys_.set({{"Enter", "add or remove"}, {"A", "add all here"}, {"Esc", "back"}});
      else keys_.set({{"Enter", "open"}, {"Esc", "back"}});
      refresh();
      list_.select(path_.back().row);
      describe();
    });
  }

  const Profile& p() const { return app_.runs(e_) ? app_.running.profile : e_.profile; }
  int position(const std::string& id) const {
    for (size_t i = 0; i < p().signals.size(); ++i) if (p().signals[i].node == id) return static_cast<int>(i);
    return -1;
  }

  void refresh() {
    std::vector<ListView::Row> rows;
    for (const auto& i : items_) {
      ListView::Row r;
      const bool in = i.value && position(i.id) >= 0;
      r.text = i.name;
      r.icon = !i.value ? LV_SYMBOL_DIRECTORY : in ? LV_SYMBOL_OK : LV_SYMBOL_PLUS;
      r.icon_color = !i.value ? color::kWarn : in ? color::kGood : color::kDim;
      r.right = i.value ? i.text : LV_SYMBOL_RIGHT;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows), true);
    header_.set_hint(std::to_string(p().signals.size()) + " signals");
  }

  void describe() {
    std::string t;
    const auto i = static_cast<size_t>(list_.selected());
    if (!busy_ && i < items_.size() && items_[i].value) t = items_[i].id + (items_[i].writable ? "  can be written" : "  read only");
    lv_label_set_text(status_, t.c_str());
  }

  Signal signal_from(const BrowseItem& i, const std::vector<Signal>& all) const {
    Signal s;
    s.name = i.name;
    s.node = i.id;
    s.area = i.writable ? Area::OpcWrite : Area::OpcRead;
    s.type = i.type;
    const auto taken = [&](const std::string& n) { return std::any_of(all.begin(), all.end(), [&](const Signal& o) { return o.name == n; }); };
    if (taken(s.name) && path_.size() > 1) s.name = path_.back().name + "." + s.name;  // two tanks both have a "Level"
    const std::string base = s.name;
    for (int n = 2; taken(s.name); ++n) s.name = base + " " + std::to_string(n);
    return s;
  }

  void keep(const std::vector<Signal>& s, const std::vector<int>& from) {
    app_.change_signals(e_, s, from);
    refresh();
  }
  void lists(std::vector<Signal>& s, std::vector<int>& from) const {
    s = p().signals;
    for (size_t i = 0; i < s.size(); ++i) from.push_back(static_cast<int>(i));
  }

  void toggle(const BrowseItem& i) {
    std::vector<Signal> s;
    std::vector<int> from;
    lists(s, from);
    if (const int at = position(i.id); at >= 0) {
      s.erase(s.begin() + at);
      from.erase(from.begin() + at);
    } else {
      s.push_back(signal_from(i, s));
      from.push_back(-1);
    }
    keep(s, from);
  }

  void add_all() {
    std::vector<Signal> s;
    std::vector<int> from;
    lists(s, from);
    const size_t before = s.size();
    for (const auto& i : items_) {
      if (!i.value || position(i.id) >= 0 || s.size() >= 2000) continue;
      s.push_back(signal_from(i, s));
      from.push_back(-1);
    }
    if (s.size() == before) return app_.info("No other values here");
    keep(s, from);
    app_.info(std::to_string(s.size() - before) + " added to the signals");
  }

  store::Entry e_;
  std::shared_ptr<Browser> browser_;
  Header header_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t* status_;
  std::vector<Place> path_;
  std::vector<BrowseItem> items_;
  std::string failed_;
  bool busy_ = false;
};

}  // namespace

std::unique_ptr<Screen> make_browse_screen(App& app, const store::Entry& e) { return std::make_unique<BrowseScreen>(app, e); }

}  // namespace fieldrack::ui
