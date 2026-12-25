// The page of a title: a film with its buttons, or a show with its episodes.
#include <algorithm>

#include "ui/tabs.h"

namespace zerostream::ui {
namespace {

class DetailsScreen : public Screen {
 public:
  DetailsScreen(App& app, const media::Entry& e) : Screen(app) {
    d_.entry = e;
    load();
  }

  void on_show() override {
    if (loaded_) build();  // progress may have changed in the player
  }

  void tick(uint32_t) override {
    if (!poster_ || app_.images->generation() == image_gen_) return;
    image_gen_ = app_.images->generation();
    poster_->refresh(*app_.images);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Char) {
      switch (k.ch) {
        case 'h': act(Act::Keep); return true;
        case 'i': act(Act::Story); return true;
        case 'm': act(Act::Similar); return true;
        case 'r': if (!loaded_ && !loading_) load(); return true;
        default: break;
      }
    }
    if (!loaded_) return true;
    if (list_) return series_key(k);
    const int n = static_cast<int>(acts_.size());
    switch (k.key) {
      case Key::Left: at_ = std::max(0, at_ - 1); break;
      case Key::Right:
      case Key::Tab: at_ = k.key == Key::Tab ? (at_ + 1) % std::max(1, n) : std::min(n - 1, at_ + 1); break;
      case Key::Down: act(Act::Story); return true;
      case Key::Enter:
        if (at_ >= 0 && at_ < n) act(acts_[static_cast<size_t>(at_)]);
        return true;
      default: return false;
    }
    light();
    return true;
  }

 private:
  enum class Act { Play, Restart, Keep, Story, Similar };

  void load() {
    loading_ = true;
    status_ = "Loading...";
    build();
    if (!app_.catalog->has(d_.entry.source)) {
      loading_ = false;
      status_ = "The extension this came from is not installed.";
      build();
      return;
    }
    auto src = app_.catalog->find(d_.entry.source);
    const media::Entry e = d_.entry;
    app_.api->run(
        alive_, [src, e] { return src->open(e); },
        [this](media::Result<media::Details> r) {
          loading_ = false;
          if (!r.ok()) {
            status_ = r.error.message + "\nr  try again";
            build();
            return;
          }
          d_ = std::move(r.value);
          loaded_ = true;
          status_.clear();
          pick_episode();
          build();
        });
  }

  // The show opens where the person is: the episode begun last, or the one after it.
  void pick_episode() {
    season_ = episode_ = 0;
    const store::HistoryItem* h = app_.library->last_episode(d_.entry.source, d_.entry.id);
    if (!h) return;
    for (size_t s = 0; s < d_.seasons.size(); ++s) {
      const auto& list = d_.seasons[s].episodes;
      for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].key() != h->entry.key()) continue;
        season_ = static_cast<int>(s);
        episode_ = static_cast<int>(i);
        if (!h->finished()) return;
        if (i + 1 < list.size()) ++episode_;
        else if (s + 1 < d_.seasons.size()) ++season_, episode_ = 0;
        return;
      }
    }
  }

  double resume_at(const media::Entry& e) const {
    const store::HistoryItem* h = app_.library->find(e.key());
    return h && !h->finished() && h->position_s > 30 ? h->position_s - 5 : 0;
  }

  void act(Act a) {
    if (!loaded_ && a != Act::Keep) return;
    switch (a) {
      case Act::Play: play_entry(app_, {d_.entry}, 0, resume_at(d_.entry)); break;
      case Act::Restart: play_entry(app_, {d_.entry}, 0, 0); break;
      case Act::Keep:
        app_.toggle_favorite(d_.entry);
        build();
        break;
      case Act::Story: {
        std::string t = media::info_line(d_.entry);
        for (const std::string& part : {d_.entry.genre, d_.entry.cast, d_.entry.plot}) if (!part.empty()) t += (t.empty() ? "" : "\n\n") + part;
        app_.nav->push(make_text_screen(app_, d_.entry.name, t.empty() ? "The source says nothing about this title." : t));
        break;
      }
      case Act::Similar:
        if (d_.similar.empty()) app_.toast->show("The source has nothing similar", Toast::Kind::Info, 1500);
        else app_.nav->push(make_rows_screen(app_, "More like this", {{d_.entry.name, d_.similar}}));
        break;
    }
  }

  bool series_key(const KeyEvent& k) {
    const int seasons = static_cast<int>(d_.seasons.size());
    if ((k.key == Key::Left || k.key == Key::Right || k.key == Key::Tab) && seasons > 1) {
      season_ = (season_ + (k.key == Key::Left ? seasons - 1 : 1)) % seasons;
      episode_ = 0;
      fill_episodes();
      return true;
    }
    if (k.key == Key::Enter && seasons > 0) {
      const auto& eps = d_.seasons[static_cast<size_t>(season_)].episodes;
      episode_ = list_->selected();
      if (episode_ < static_cast<int>(eps.size())) play_entry(app_, eps, episode_, resume_at(eps[static_cast<size_t>(episode_)]));
      return true;
    }
    if (k.key == Key::Left || k.key == Key::Right) return true;
    const bool used = list_->handle_key(k);
    if (used) episode_ = list_->selected();
    return used;
  }

  void clear() {
    // The card first: its picture belongs to an object that goes with the box.
    poster_.reset();
    list_.reset();
    buttons_.clear();
    acts_.clear();
    if (box_) lv_obj_delete(box_);
    box_ = make_screen_root(root_);
  }

  void build() {
    clear();
    const bool show = loaded_ && d_.entry.kind == media::Kind::Series;
    const int pw = show ? 56 : 92, ph = show ? 80 : 130;
    const int x = 8 + pw + 9, w = 320 - x - 6;
    poster_ = std::make_unique<Card>(box_, app_.fonts, pw, ph, 0);
    poster_->set_pos(8, 7);
    poster_->set(d_.entry.name, image_of(d_.entry), "", "", show ? 0 : app_.progress(d_.entry), app_.library->is_favorite(d_.entry) ? "\xE2\x99\xA5" : "");
    poster_->refresh(*app_.images);

    lv_label_set_text(make_line(box_, show ? app_.fonts.bold : app_.fonts.title, color::kText, x, show ? 4 : 5, w), d_.entry.name.c_str());
    std::string info = media::info_line(d_.entry);
    if (info.empty() && app_.catalog->has(d_.entry.source)) info = app_.catalog->find(d_.entry.source)->name();
    lv_label_set_text(make_line(box_, app_.fonts.small, color::kAccent, x, show ? 20 : 29, w), info.c_str());

    if (!loaded_) {
      lv_obj_t* l = make_label(box_, app_.fonts.normal, color::kDim, status_);
      lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
      lv_obj_set_width(l, w);
      lv_obj_set_pos(l, x, 52);
      return;
    }
    if (show) {
      season_line_ = make_line(box_, app_.fonts.small, color::kText, x, 35, w);
      list_ = std::make_unique<ListView>(box_, app_.fonts, x - 3, 51, 320 - x + 1, 118);
      list_->set_empty_text("No episodes yet");
      lv_obj_t* keys = make_label(box_, app_.fonts.small, color::kDim, d_.similar.empty() ? "h  keep\ni  story" : "h  keep\ni  story\nm  similar");
      lv_obj_set_pos(keys, 8, 94);
      fill_episodes();
      return;
    }
    std::string text = d_.entry.plot;
    if (text.empty()) text = d_.entry.cast;
    if (text.empty()) text = "No description.";
    lv_obj_t* plot = make_label(box_, app_.fonts.small, color::kText, text);
    lv_label_set_long_mode(plot, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(plot, w);
    lv_obj_set_height(plot, 6 * lv_font_get_line_height(app_.fonts.small));
    lv_obj_set_pos(plot, x, 46);

    const double at = resume_at(d_.entry);
    if (d_.coming_soon) button(Act::Story, "Not out yet");
    else button(Act::Play, at > 0 ? "\xE2\x96\xB6 Resume " + media::format_time(at) : d_.entry.kind == media::Kind::Live ? "\xE2\x96\xB6 Watch live" : "\xE2\x96\xB6 Play");
    if (at > 0) button(Act::Restart, "Restart");
    button(Act::Keep, app_.library->is_favorite(d_.entry) ? "\xE2\x99\xA5 Kept" : "\xE2\x99\xA5 Keep");
    button(Act::Story, "Story");
    if (!d_.similar.empty()) button(Act::Similar, "Similar");
    at_ = std::clamp(at_, 0, static_cast<int>(acts_.size()) - 1);
    light();
  }

  void button(Act a, const std::string& text) {
    int x = 8;
    if (!buttons_.empty()) x = lv_obj_get_x(buttons_.back()) + lv_obj_get_width(buttons_.back()) + 5;
    lv_obj_t* b = lv_obj_create(box_);
    lv_obj_remove_style_all(b);
    lv_obj_set_style_radius(b, 5, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* l = make_label(b, a == Act::Play ? app_.fonts.bold : app_.fonts.small, color::kText, text);
    lv_obj_update_layout(l);
    lv_obj_set_size(b, lv_obj_get_width(l) + (a == Act::Play ? 20 : 14), 22);
    lv_obj_set_pos(b, x, 143);
    lv_obj_center(l);
    lv_obj_update_layout(b);
    buttons_.push_back(b);
    acts_.push_back(a);
  }

  void light() {
    // More buttons than fit: the chosen one stays on the screen.
    if (at_ < static_cast<int>(buttons_.size()) && !buttons_.empty()) {
      const int over = lv_obj_get_x(buttons_[static_cast<size_t>(at_)]) + lv_obj_get_width(buttons_[static_cast<size_t>(at_)]) - 314;
      const int left = 8 - lv_obj_get_x(buttons_[static_cast<size_t>(at_)]);
      const int first = lv_obj_get_x(buttons_.front());
      const int by = over > 0 ? -over : left > 0 ? left : at_ == 0 ? 8 - first : 0;
      if (by != 0) for (lv_obj_t* b : buttons_) lv_obj_set_x(b, lv_obj_get_x(b) + by);
      lv_obj_update_layout(box_);
    }
    for (size_t i = 0; i < buttons_.size(); ++i) {
      if (static_cast<int>(i) == at_) {
        style_gradient(buttons_[i], true);
      } else {
        lv_obj_set_style_bg_grad_dir(buttons_[i], LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_bg_color(buttons_[i], lv_color_hex(color::kCard), 0);
        lv_obj_set_style_bg_opa(buttons_[i], LV_OPA_COVER, 0);
      }
    }
  }

  void fill_episodes() {
    if (d_.seasons.empty()) return;
    const auto& s = d_.seasons[static_cast<size_t>(season_)];
    std::string line = s.name + "  \xC2\xB7  " + std::to_string(s.episodes.size()) + (s.episodes.size() == 1 ? " episode" : " episodes");
    if (d_.seasons.size() > 1) line = "\xE2\x97\x80 " + line + " \xE2\x96\xB6";
    lv_label_set_text(season_line_, line.c_str());
    std::vector<ListView::Row> rows;
    for (size_t i = 0; i < s.episodes.size(); ++i) {
      const media::Entry& e = s.episodes[i];
      const int number = e.episode > 0 ? e.episode : static_cast<int>(i) + 1;
      const store::HistoryItem* h = app_.library->find(e.key());
      std::string right = media::duration_text(e.duration_s);
      if (h && h->finished()) right = "\xE2\x9C\x93";
      else if (h && h->percent() > 0) right = std::to_string(h->percent()) + "%";
      rows.push_back({std::to_string(number) + ".  " + (e.name.empty() ? "Episode " + std::to_string(number) : e.name), right, h && h->finished()});
    }
    list_->set_rows(std::move(rows));
    list_->select(episode_);
  }

  media::Details d_;
  bool loading_ = false, loaded_ = false;
  std::string status_;
  int season_ = 0, episode_ = 0, at_ = 0;
  lv_obj_t* box_ = nullptr;
  lv_obj_t* season_line_ = nullptr;
  std::unique_ptr<Card> poster_;
  std::unique_ptr<ListView> list_;
  std::vector<lv_obj_t*> buttons_;
  std::vector<Act> acts_;
  uint32_t image_gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_details_screen(App& app, const media::Entry& e) { return std::make_unique<DetailsScreen>(app, e); }

}  // namespace zerostream::ui
