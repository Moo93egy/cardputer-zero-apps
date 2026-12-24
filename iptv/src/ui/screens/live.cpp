// Live TV: categories on the left, channels with logos on the right, now/next from the guide
// underneath. The guide page of one channel (with catch-up), and the catch-up channel list.
#include <algorithm>
#include <cctype>
#include <memory>
#include <set>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace smartzeros::ui {
namespace {

constexpr int kCatW = 96;
constexpr int kRowH = 21;
constexpr int kRows = 5;
constexpr int kListTop = 19;
constexpr int kStripTop = kListTop + kRows * kRowH + 1;  // 125

const char* kFavorites = "#fav";
const char* kRecent = "#recent";
const char* kRefresh = "#refresh";
constexpr size_t kFixedRows = 4;  // "All" and the three above

std::string time_range(const App& app, const iptv::Programme& p) { return app.clock(p.start) + " - " + app.clock(p.end); }

int progress_of(const iptv::Programme& p, time_t now) {
  if (p.end <= p.start) return 0;
  return static_cast<int>(std::clamp<double>(100.0 * (now - p.start) / (p.end - p.start), 0, 100));
}

lv_obj_t* make_bar(lv_obj_t* parent, int x, int y, int w) {
  lv_obj_t* b = lv_bar_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, w, 3);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x2C3440), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(b, lv_color_hex(color::kAccent), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_bar_set_range(b, 0, 100);
  return b;
}

// Channel rows with logos. Only the rows on screen exist.
class ChannelList {
 public:
  ChannelList(lv_obj_t* parent, App& app, int x, int y, int w) : app_(app) {
    for (int i = 0; i < kRows; ++i) {
      Row r;
      r.box = lv_obj_create(parent);
      lv_obj_remove_style_all(r.box);
      lv_obj_set_size(r.box, w, kRowH - 1);
      lv_obj_set_pos(r.box, x, y + i * kRowH);
      lv_obj_set_style_radius(r.box, 3, 0);
      lv_obj_set_style_bg_opa(r.box, LV_OPA_COVER, 0);
      lv_obj_remove_flag(r.box, LV_OBJ_FLAG_SCROLLABLE);
      r.logo = std::make_unique<Card>(r.box, app.fonts, 30, 18, 0);
      r.logo->set_pos(2, 1);
      r.num = make_label(r.box, app.fonts.small, color::kDim, "");
      lv_obj_set_pos(r.num, 36, 3);
      r.name = make_label(r.box, app.fonts.normal, color::kText, "");
      lv_obj_set_width(r.name, w - 80);
      lv_label_set_long_mode(r.name, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_height(r.name, lv_font_get_line_height(lv_obj_get_style_text_font(r.name, LV_PART_MAIN)));
      lv_obj_set_pos(r.name, 62, 2);
      r.mark = make_label(r.box, app.fonts.small, color::kAccent, "");
      lv_obj_align(r.mark, LV_ALIGN_RIGHT_MID, -4, 0);
      rows_.push_back(std::move(r));
    }
    empty_ = make_label(parent, app.fonts.normal, color::kDim, "");
    lv_obj_set_pos(empty_, x + 10, y + 30);
  }

  void set(std::vector<iptv::Entry> items) {
    items_ = std::move(items);
    sel_ = top_ = 0;
    redraw();
  }
  const std::vector<iptv::Entry>& items() const { return items_; }
  int selected() const { return sel_; }
  const iptv::Entry* current() const { return items_.empty() ? nullptr : &items_[static_cast<size_t>(sel_)]; }
  void set_empty_text(const std::string& t) { lv_label_set_text(empty_, t.c_str()); }
  void set_focused(bool f) {
    focused_ = f;
    redraw();
  }
  void select(int i) {
    if (items_.empty()) return;
    sel_ = std::clamp(i, 0, static_cast<int>(items_.size()) - 1);
    redraw();
  }

  bool handle_key(const KeyEvent& k) {
    const int n = static_cast<int>(items_.size());
    if (n == 0) return false;
    switch (k.key) {
      case Key::Up: select(sel_ == 0 ? n - 1 : sel_ - 1); return true;
      case Key::Down: select(sel_ == n - 1 ? 0 : sel_ + 1); return true;
      case Key::PageUp: select(sel_ - kRows); return true;
      case Key::PageDown: select(sel_ + kRows); return true;
      case Key::Home: select(0); return true;
      case Key::End: select(n - 1); return true;
      case Key::Char:
        if (std::isdigit(static_cast<unsigned char>(k.ch))) return type_number(k.ch);
        if (std::isalpha(static_cast<unsigned char>(k.ch))) return jump(k.ch);
        return false;
      default: return false;
    }
  }

  void refresh_images() {
    for (auto& r : rows_) r.logo->refresh(*app_.images);
  }

  void redraw() {
    const int n = static_cast<int>(items_.size());
    if (sel_ < top_) top_ = sel_;
    if (sel_ >= top_ + kRows) top_ = sel_ - kRows + 1;
    top_ = std::clamp(top_, 0, std::max(0, n - kRows));
    for (int i = 0; i < kRows; ++i) {
      Row& r = rows_[static_cast<size_t>(i)];
      const int idx = top_ + i;
      if (idx >= n) {
        lv_obj_add_flag(r.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(r.box, LV_OBJ_FLAG_HIDDEN);
      const iptv::Entry& e = items_[static_cast<size_t>(idx)];
      const bool on = idx == sel_;
      lv_obj_set_style_bg_color(r.box, lv_color_hex(on ? (focused_ ? color::kSelect : 0x262D38) : color::kBg), 0);
      lv_obj_set_style_border_width(r.box, on && focused_ ? 1 : 0, 0);
      lv_obj_set_style_border_color(r.box, lv_color_hex(color::kAccent), 0);
      r.logo->set(e.name, image_of(e), "", "");
      r.logo->refresh(*app_.images);
      lv_label_set_text(r.num, e.num > 0 ? std::to_string(e.num).c_str() : "");
      lv_label_set_text(r.name, e.name.c_str());
      std::string mark;
      if (app_.library && app_.library->is_favorite(e)) mark += "\xE2\x99\xA5";
      if (e.archive) mark += mark.empty() ? "\xE2\x86\xBA" : " \xE2\x86\xBA";
      lv_label_set_text(r.mark, mark.c_str());
    }
    if (n == 0) lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
  }

 private:
  bool jump(char c) {
    const char want = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const int n = static_cast<int>(items_.size());
    for (int step = 1; step <= n; ++step) {
      const int i = (sel_ + step) % n;
      const std::string& t = items_[static_cast<size_t>(i)].name;
      size_t p = 0;
      while (p < t.size() && !std::isalnum(static_cast<unsigned char>(t[p]))) ++p;
      if (p < t.size() && std::tolower(static_cast<unsigned char>(t[p])) == want) {
        select(i);
        return true;
      }
    }
    return true;
  }

  // Typing a channel number jumps to it (digits typed within 1.5 s add up).
  bool type_number(char c) {
    if (app_.now - typed_at_ > 1500) typed_.clear();
    typed_at_ = app_.now;
    typed_ += c;
    const int want = std::atoi(typed_.c_str());
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
      if (items_[static_cast<size_t>(i)].num == want) {
        select(i);
        break;
      }
    }
    app_.toast->show("Channel " + typed_, Toast::Kind::Info, 900);
    return true;
  }

  struct Row {
    lv_obj_t* box;
    std::unique_ptr<Card> logo;
    lv_obj_t* num;
    lv_obj_t* name;
    lv_obj_t* mark;
  };
  App& app_;
  std::vector<Row> rows_;
  std::vector<iptv::Entry> items_;
  lv_obj_t* empty_;
  int sel_ = 0, top_ = 0;
  bool focused_ = false;
  std::string typed_;
  uint32_t typed_at_ = 0;
};

// Now / next for one channel.
class NowNext {
 public:
  NowNext(lv_obj_t* parent, App& app, int x, int y, int w) : app_(app) {
    box_ = lv_obj_create(parent);
    lv_obj_remove_style_all(box_);
    lv_obj_set_size(box_, w, platform::kScreenH - y);
    lv_obj_set_pos(box_, x, y);
    lv_obj_set_style_bg_color(box_, lv_color_hex(color::kPanel), 0);
    lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(box_, LV_OBJ_FLAG_SCROLLABLE);
    now_tag_ = make_label(box_, app.fonts.small, color::kLive, "NOW");
    lv_obj_set_pos(now_tag_, 4, 2);
    now_ = make_label(box_, app.fonts.bold, color::kText, "");
    lv_obj_set_width(now_, w - 46);
    lv_label_set_long_mode(now_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(now_, lv_font_get_line_height(lv_obj_get_style_text_font(now_, LV_PART_MAIN)));
    lv_obj_set_pos(now_, 40, 1);
    now_time_ = make_label(box_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(now_time_, 40, 17);
    bar_ = make_bar(box_, 120, 23, w - 126);
    next_tag_ = make_label(box_, app.fonts.small, color::kDim, "NEXT");
    lv_obj_set_pos(next_tag_, 4, 30);
    next_ = make_label(box_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(next_, w - 46);
    lv_label_set_long_mode(next_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(next_, lv_font_get_line_height(lv_obj_get_style_text_font(next_, LV_PART_MAIN)));
    lv_obj_set_pos(next_, 40, 30);
    show({}, false);
  }

  void set_visible(bool v) {
    if (v) lv_obj_remove_flag(box_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(box_, LV_OBJ_FLAG_HIDDEN);
  }

  void show(const std::vector<iptv::Programme>& list, bool loading) {
    const time_t t = std::time(nullptr);
    const iptv::Programme* now = nullptr;
    const iptv::Programme* next = nullptr;
    for (const auto& p : list) {
      if (!now && p.live_at(t)) now = &p;
      else if (p.start >= t && !next) next = &p;
    }
    if (!now && !list.empty() && list.front().start > t) next = &list.front();
    if (now) {
      lv_label_set_text(now_, now->title.c_str());
      lv_label_set_text(now_time_, time_range(app_, *now).c_str());
      lv_bar_set_value(bar_, progress_of(*now, t), LV_ANIM_OFF);
      lv_obj_remove_flag(bar_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_label_set_text(now_, loading ? "Loading the guide..." : "No guide for this channel");
      lv_label_set_text(now_time_, "");
      lv_obj_add_flag(bar_, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(next_, next ? (app_.clock(next->start) + "  " + next->title).c_str() : "");
  }

 private:
  App& app_;
  lv_obj_t* box_;
  lv_obj_t* now_tag_;
  lv_obj_t* now_;
  lv_obj_t* now_time_;
  lv_obj_t* bar_;
  lv_obj_t* next_tag_;
  lv_obj_t* next_;
};

// ---------- Live TV ----------

class LiveScreen : public Screen {
 public:
  LiveScreen(App& app, std::string start_category) : Screen(app), header_(root_, app.fonts, "Live TV"), wanted_(std::move(start_category)) {
    cats_ = std::make_unique<ListView>(root_, app.fonts, 0, kListTop, kCatW, platform::kScreenH - kListTop);
    cats_->set_empty_text("Loading...");
    channels_ = std::make_unique<ChannelList>(root_, app, kCatW + 2, kListTop, platform::kScreenW - kCatW - 4);
    channels_->set_empty_text("Loading...");
    strip_ = std::make_unique<NowNext>(root_, app, kCatW + 2, kStripTop, platform::kScreenW - kCatW - 2);
    // Over the guide strip while searching.
    field_ = std::make_unique<TextField>(root_, app.fonts, kCatW + 6, kStripTop + 1, platform::kScreenW - kCatW - 12, "");
    field_->set_visible(false);
    load_categories();
    focus(false);
  }

  void on_show() override {
    channels_->redraw();  // favorites may have changed
  }

  bool wants_text() const override { return in_field_; }

  bool on_key(const KeyEvent& k) override {
    if (in_field_) {
      if (k.key == Key::Esc) {
        close_search();
      } else if (k.key == Key::Enter || k.key == Key::Tab || k.key == Key::Down || k.key == Key::Up) {
        if (!channels_->items().empty()) leave_field();
      } else if (field_->handle_key(k)) {
        filter();
      }
      return true;
    }
    if (k.key == Key::Char && k.ch == 'r') {
      refresh();
      return true;
    }
    if (k.key == Key::Tab || (k.key == Key::Char && k.ch == '/')) {
      if (!in_channels_) {
        if (on_refresh_row()) select_category(current_cat_);
        open_category(cats_->selected());
      }
      open_search();
      return true;
    }
    if (k.key == Key::Esc) {
      if (searching_) close_search();
      else if (in_channels_) focus(false);
      else app_.nav->pop();
      return true;
    }
    if (!in_channels_) {
      switch (k.key) {
        case Key::Right:
        case Key::Enter:
          open_category(cats_->selected());
          return true;
        default:
          if (cats_->handle_key(k)) return true;
          if (k.key == Key::Char && std::isalpha(static_cast<unsigned char>(k.ch))) return cats_->jump_to_letter(k.ch);
          return true;
      }
    }
    const iptv::Entry* cur = channels_->current();
    switch (k.key) {
      case Key::Left: focus(false); return true;
      case Key::Enter:
        if (cur) open_entry(app_, *cur, channels_->items(), channels_->selected());
        return true;
      case Key::Char:
        if (cur && k.ch == 'h') {
          const bool on = app_.library->toggle_favorite(*cur);
          app_.toast->show(on ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1500);
          channels_->redraw();
          return true;
        }
        if (cur && k.ch == 'g') {
          app_.nav->push(make_guide_screen(app_, *cur, channels_->items()));
          return true;
        }
        if (k.ch == ' ' && app_.playback->active()) {
          app_.nav->push(make_player_screen(app_));
          return true;
        }
        break;
      default: break;
    }
    if (channels_->handle_key(k)) {
      selection_changed();
      return true;
    }
    return true;
  }

  void tick(uint32_t now) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      channels_->refresh_images();
    }
    // Ask for the guide once the selection rests for a moment (scrolling stays quick).
    if (guide_due_ && now >= guide_due_) {
      guide_due_ = 0;
      fetch_guide();
    }
    if (now - last_strip_ > 30000) {
      last_strip_ = now;
      if (channels_->current()) fetch_guide();
    }
  }

 private:
  bool on_refresh_row() const {
    const int i = cats_->selected();
    return i >= 0 && i < static_cast<int>(ids_.size()) && ids_[static_cast<size_t>(i)] == kRefresh;
  }

  void select_category(const std::string& id) {
    const auto it = std::find(ids_.begin(), ids_.end(), id);
    if (it != ids_.end()) cats_->select(static_cast<int>(it - ids_.begin()));
  }

  void show_hint() {
    header_.set_hint(refreshing_   ? "Refreshing..."
                     : in_channels_ ? "/ search \xC2\xB7 h \xE2\x99\xA5 \xC2\xB7 g guide"
                                    : "/ search \xC2\xB7 r refresh");
  }

  // Categories and channels from the server again; the category, the channel and a search stay.
  void refresh() {
    if (refreshing_ || ids_.empty()) return;
    refreshing_ = true;
    show_hint();
    auto src = app_.source;
    const std::string cat = is_server_category(current_cat_) ? current_cat_ : "";
    app_.api->run(
        alive_, [src, cat] { return src->refresh(iptv::Kind::Live, cat); },
        [this](iptv::Result<bool> r) {
          refreshing_ = false;
          show_hint();
          if (!r.ok()) {
            app_.error(r.error);
            return;
          }
          app_.toast->show("Channels refreshed", Toast::Kind::Info, 1500);
          reload_categories();
        });
  }

  static bool is_server_category(const std::string& id) { return !id.empty() && id != kFavorites && id != kRecent; }

  // After a refresh: the new categories, then the open one again.
  void reload_categories() {
    auto src = app_.source;
    app_.api->run(
        alive_, [src] { return src->categories(iptv::Kind::Live); },
        [this](iptv::Result<std::vector<iptv::Category>> r) {
          if (!r.ok()) {
            app_.error(r.error);
            return;
          }
          const int at = cats_->selected();
          const std::string row = at >= 0 && at < static_cast<int>(ids_.size()) ? ids_[static_cast<size_t>(at)] : "";
          set_categories(r.value);
          select_category(row);
          if (!is_server_category(current_cat_)) return;
          if (std::find(ids_.begin(), ids_.end(), current_cat_) == ids_.end()) {
            focus(false);
            open_category(first_category(), false);  // the server took the open category away
            cats_->select(first_category());
          } else {
            load_channels(current_cat_);
          }
        });
  }

  void set_categories(const std::vector<iptv::Category>& list) {
    ids_ = {iptv::kAllCategory, kFavorites, kRecent, kRefresh};
    std::vector<ListView::Row> rows = {
        {"All", "", false}, {"\xE2\x99\xA5 Favorites", "", false}, {"Recent", "", false}, {"\xE2\x86\xBB Refresh", "", false}};
    for (const auto& c : list) {
      if (app_.hidden_category(c.name)) continue;
      ids_.push_back(c.id);
      rows.push_back({c.name, c.count > 0 ? std::to_string(c.count) : "", false});
    }
    cats_->set_rows(std::move(rows));
  }

  // The first real category (as the TV apps do), or "All" when there is none.
  int first_category() const { return ids_.size() > kFixedRows ? static_cast<int>(kFixedRows) : 0; }

  void load_categories() {
    auto src = app_.source;
    app_.api->run(
        alive_, [src] { return src->categories(iptv::Kind::Live); },
        [this](iptv::Result<std::vector<iptv::Category>> r) {
          if (!r.ok()) {
            app_.error(r.error);
            cats_->set_empty_text("Could not load");
          }
          set_categories(r.value);
          const auto it = std::find(ids_.begin(), ids_.end(), wanted_);
          const int start = it != ids_.end() ? static_cast<int>(it - ids_.begin()) : first_category();
          cats_->select(start);
          open_category(start, false);
        });
  }

  void open_category(int i, bool move_focus = true) {
    if (i < 0 || i >= static_cast<int>(ids_.size())) return;
    const std::string id = ids_[static_cast<size_t>(i)];
    if (id == kRefresh) return refresh();
    header_.set_title("Live TV \xC2\xB7 " + cats_->rows()[static_cast<size_t>(i)].text);
    if (move_focus) focus(true);
    if (id == current_cat_) return;
    current_cat_ = id;
    if (searching_) close_search();
    set_channels({});
    ++gen_;
    if (!is_server_category(id)) {
      std::vector<iptv::Entry> list;
      if (id == kFavorites) list = app_.library->favorites(iptv::Kind::Live);
      else
        for (const auto& h : app_.library->history())
          if (h.entry.kind == iptv::Kind::Live) list.push_back(h.entry);
      channels_->set_empty_text(id == kFavorites ? "No favorites yet (press h)" : "Nothing watched yet");
      set_channels(std::move(list));
      return;
    }
    channels_->set_empty_text("Loading...");
    load_channels(id);
  }

  void load_channels(const std::string& id) {
    auto src = app_.source;
    const int gen = ++gen_;
    const bool hide = app_.config.hide_adult;
    app_.api->run(
        alive_,
        [src, id, hide] {
          auto r = src->entries(iptv::Kind::Live, id);
          if (r.ok() && hide && id == iptv::kAllCategory) {
            // "All" without the hidden categories.
            auto cats = src->categories(iptv::Kind::Live);
            if (cats.ok()) {
              std::set<std::string> adult;
              for (const auto& c : cats.value) if (iptv::looks_adult(c.name)) adult.insert(c.id);
              r.value.erase(std::remove_if(r.value.begin(), r.value.end(), [&adult](const iptv::Entry& e) { return adult.count(e.category_id) > 0; }),
                            r.value.end());
            }
          }
          return r;
        },
        [this, gen](iptv::Result<std::vector<iptv::Entry>> r) {
          if (gen != gen_) return;
          if (!r.ok()) {
            channels_->set_empty_text("Could not load the channels");
            app_.error(r.error);
            return;
          }
          channels_->set_empty_text("No channels here");
          set_channels(std::move(r.value));
          if (in_channels_ && !searching_) focus(true);  // back to the categories when nothing is left
        });
  }

  void set_channels(std::vector<iptv::Entry> list) {
    all_ = std::move(list);
    folded_.clear();
    const std::string key = channels_->current() ? channels_->current()->key() : "";
    if (searching_) filter();
    else channels_->set(all_);
    select_channel(key);
    if (!in_field_) selection_changed();
  }

  void open_search() {
    if (!searching_) search_label_ = "Search in " + cats_->rows()[static_cast<size_t>(std::max(0, cats_->selected()))].text;
    searching_ = in_field_ = true;
    field_->set_label(search_label_);
    field_->set_visible(true);
    field_->set_focused(true);
    strip_->set_visible(false);
    cats_->set_focused(false);
    channels_->set_focused(false);
  }

  // To the channels found; the guide is back for the selected one.
  void leave_field() {
    in_field_ = false;
    field_->set_focused(false);
    field_->set_visible(false);
    strip_->set_visible(true);
    focus(true);
    selection_changed();
  }

  // The whole category again, on the channel that was found.
  void close_search() {
    const std::string key = channels_->current() ? channels_->current()->key() : "";
    searching_ = false;
    field_->set_text("");
    channels_->set(all_);
    select_channel(key);
    leave_field();
  }

  void select_channel(const std::string& key) {
    const auto& items = channels_->items();
    for (size_t i = 0; i < items.size(); ++i) {
      if (items[i].key() != key) continue;
      channels_->select(static_cast<int>(i));
      break;
    }
  }

  void filter() {
    if (folded_.size() != all_.size()) {
      folded_.clear();
      for (const auto& e : all_) folded_.push_back(iptv::fold(e.name));
    }
    std::vector<iptv::Entry> found;
    for (const int i : iptv::search_titles(folded_, field_->text())) found.push_back(all_[static_cast<size_t>(i)]);
    field_->set_label(search_label_ + " \xC2\xB7 " + std::to_string(found.size()) + " found");
    channels_->set_empty_text("Nothing found");
    channels_->set(std::move(found));
  }

  void focus(bool channels) {
    in_channels_ = channels && !channels_->items().empty();
    cats_->set_focused(!in_channels_);
    channels_->set_focused(in_channels_);
    show_hint();
  }

  void selection_changed() {
    strip_->show({}, channels_->current() != nullptr);
    const iptv::Entry* cur = channels_->current();
    if (!cur) return;
    std::vector<iptv::Programme> cached;
    if (app_.source->cached_epg(*cur, cached)) strip_->show(cached, false);
    guide_due_ = app_.now + 350;
  }

  void fetch_guide() {
    const iptv::Entry* cur = channels_->current();
    if (!cur) return;
    auto src = app_.source;
    const iptv::Entry ch = *cur;
    const std::string key = ch.key();
    app_.guide->run(
        alive_, [src, ch] { return src->epg(ch, 4); },
        [this, key](iptv::Result<std::vector<iptv::Programme>> r) {
          const iptv::Entry* now = channels_->current();
          if (!now || now->key() != key) return;
          strip_->show(r.ok() ? r.value : std::vector<iptv::Programme>{}, false);
        });
  }

  Header header_;
  std::unique_ptr<ListView> cats_;
  std::unique_ptr<ChannelList> channels_;
  std::unique_ptr<NowNext> strip_;
  std::vector<std::string> ids_;
  std::string wanted_;
  std::string current_cat_;
  std::vector<iptv::Entry> all_;     // the open category; the list shows the ones found while searching
  std::vector<std::string> folded_;  // their names for the search
  std::unique_ptr<TextField> field_;
  std::string search_label_;
  bool searching_ = false;
  bool refreshing_ = false;
  bool in_field_ = false;
  bool in_channels_ = false;
  int gen_ = 0;
  uint32_t guide_due_ = 0;
  uint32_t last_strip_ = 0;
  uint32_t image_gen_ = 0;
};

// ---------- Guide of one channel (and catch-up) ----------

class GuideScreen : public Screen {
 public:
  GuideScreen(App& app, iptv::Entry channel, std::vector<iptv::Entry> siblings)
      : Screen(app), header_(root_, app.fonts, channel.name), channel_(std::move(channel)), siblings_(std::move(siblings)) {
    header_.set_hint(channel_.archive ? "\xE2\x86\xBA catch-up" : "guide");
    list_ = std::make_unique<ListView>(root_, app.fonts, 0, 19, platform::kScreenW, 100);
    list_->set_empty_text("Loading the guide...");
    list_->on_change = [this](int) { describe(); };
    desc_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(desc_, platform::kScreenW - 10);
    lv_label_set_long_mode(desc_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_height(desc_, 48, 0);
    lv_obj_set_pos(desc_, 5, 121);
    auto src = app.source;
    const iptv::Entry ch = channel_;
    app.guide->run(
        alive_, [src, ch] { return src->archive(ch); },
        [this](iptv::Result<std::vector<iptv::Programme>> r) {
          if (!r.ok()) {
            list_->set_empty_text("No guide for this channel");
            app_.error(r.error);
            return;
          }
          progs_ = std::move(r.value);
          build();
        });
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      play();
      return true;
    }
    const bool used = list_->handle_key(k);
    if (used) describe();
    return true;
  }

 private:
  void build() {
    const time_t t = std::time(nullptr);
    std::vector<ListView::Row> rows;
    int now_row = -1;
    std::string last_day;
    for (size_t i = 0; i < progs_.size(); ++i) {
      const auto& p = progs_[i];
      const std::string day = iptv::day_text(p.start, t);
      std::string right;
      if (p.live_at(t)) {
        right = "LIVE";
        now_row = static_cast<int>(i);
      } else if (p.end <= t) {
        right = playable(p) ? "\xE2\x86\xBA " + day : day;
      } else {
        right = day;
      }
      rows.push_back({app_.clock(p.start) + "  " + p.title, right, p.end <= t && !playable(p)});
    }
    list_->set_empty_text("No guide for this channel");
    list_->set_rows(std::move(rows));
    if (now_row >= 0) list_->select(now_row);
    else if (!progs_.empty()) list_->select(static_cast<int>(progs_.size()) - 1);
    describe();
  }

  bool playable(const iptv::Programme& p) const { return channel_.archive && (p.has_archive || !app_.source->is_xtream()); }

  void describe() {
    const int i = list_->selected();
    if (i < 0 || i >= static_cast<int>(progs_.size())) {
      lv_label_set_text(desc_, "");
      return;
    }
    const auto& p = progs_[static_cast<size_t>(i)];
    const std::string line = time_range(app_, p) + "  " + iptv::day_text(p.start, std::time(nullptr)) + "\n" +
                             (p.description.empty() ? p.title : p.description);
    lv_label_set_text(desc_, line.c_str());
  }

  void play() {
    const int i = list_->selected();
    if (i < 0 || i >= static_cast<int>(progs_.size())) return;
    const auto& p = progs_[static_cast<size_t>(i)];
    const time_t t = std::time(nullptr);
    if (p.live_at(t)) {
      int at = 0;
      for (int j = 0; j < static_cast<int>(siblings_.size()); ++j)
        if (siblings_[static_cast<size_t>(j)].key() == channel_.key()) at = j;
      if (siblings_.empty()) siblings_.push_back(channel_);
      open_entry(app_, channel_, siblings_, at);
      return;
    }
    if (p.start > t) {
      app_.toast->show("Not on yet: starts " + iptv::day_text(p.start, t) + " " + app_.clock(p.start), Toast::Kind::Info);
      return;
    }
    if (!playable(p)) {
      app_.toast->show(channel_.archive ? "This programme is not in the archive" : "This channel has no catch-up", Toast::Kind::Warning);
      return;
    }
    app_.playback->play_catchup(channel_, p);
    app_.nav->push(make_player_screen(app_));
  }

  Header header_;
  iptv::Entry channel_;
  std::vector<iptv::Entry> siblings_;
  std::vector<iptv::Programme> progs_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* desc_;
};

// ---------- Catch-up channels ----------

class CatchupScreen : public Screen {
 public:
  explicit CatchupScreen(App& app) : Screen(app), header_(root_, app.fonts, "Catch-up") {
    header_.set_hint("channels with an archive");
    list_ = std::make_unique<ChannelList>(root_, app, 2, kListTop, platform::kScreenW - 4);
    list_->set_empty_text("Loading...");
    strip_ = std::make_unique<NowNext>(root_, app, 0, kStripTop, platform::kScreenW);
    list_->set_focused(true);
    auto src = app.source;
    const bool hide = app.config.hide_adult;
    app.api->run(
        alive_,
        [src, hide] {
          auto r = src->all(iptv::Kind::Live);
          if (!r.ok()) return r;
          std::set<std::string> adult;
          if (hide) {
            auto cats = src->categories(iptv::Kind::Live);
            if (cats.ok())
              for (const auto& c : cats.value) if (iptv::looks_adult(c.name)) adult.insert(c.id);
          }
          std::vector<iptv::Entry> out;
          for (auto& e : r.value) if (e.archive && !adult.count(e.category_id)) out.push_back(std::move(e));
          r.value = std::move(out);
          return r;
        },
        [this](iptv::Result<std::vector<iptv::Entry>> r) {
          if (!r.ok()) {
            app_.error(r.error);
            list_->set_empty_text("Could not load the channels");
            return;
          }
          list_->set_empty_text("No channel offers catch-up");
          list_->set(std::move(r.value));
          changed();
        });
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      if (const iptv::Entry* c = list_->current()) app_.nav->push(make_guide_screen(app_, *c, list_->items()));
      return true;
    }
    if (list_->handle_key(k)) changed();
    return true;
  }

  void tick(uint32_t now) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      list_->refresh_images();
    }
    if (due_ && now >= due_) {
      due_ = 0;
      const iptv::Entry* cur = list_->current();
      if (!cur) return;
      auto src = app_.source;
      const iptv::Entry ch = *cur;
      app_.guide->run(
          alive_, [src, ch] { return src->epg(ch, 3); },
          [this, key = ch.key()](iptv::Result<std::vector<iptv::Programme>> r) {
            const iptv::Entry* c = list_->current();
            if (c && c->key() == key) strip_->show(r.ok() ? r.value : std::vector<iptv::Programme>{}, false);
          });
    }
  }

 private:
  void changed() {
    strip_->show({}, list_->current() != nullptr);
    due_ = app_.now + 350;
  }

  Header header_;
  std::unique_ptr<ChannelList> list_;
  std::unique_ptr<NowNext> strip_;
  uint32_t due_ = 0;
  uint32_t image_gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_live_screen(App& app, const std::string& category_id) {
  return std::make_unique<LiveScreen>(app, category_id);
}
std::unique_ptr<Screen> make_guide_screen(App& app, const iptv::Entry& channel, std::vector<iptv::Entry> siblings) {
  return std::make_unique<GuideScreen>(app, channel, std::move(siblings));
}
std::unique_ptr<Screen> make_catchup_screen(App& app) { return std::make_unique<CatchupScreen>(app); }

}  // namespace smartzeros::ui
