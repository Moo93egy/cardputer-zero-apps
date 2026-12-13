// Item details, Jellyfin style: the backdrop behind everything, the poster on the left, title and
// facts, a row of round action buttons, the overview, and below it the show's seasons or the
// season's other episodes.
#include <ctime>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"
#include "ui/rows.h"

namespace finch::ui {
namespace {

constexpr int kButtons = 8;
constexpr int kRowsY = 172;  // the rows start just under the first screen

class DetailScreen : public Screen {
 public:
  DetailScreen(App& app, jf::Item item) : Screen(app), item_(std::move(item)) {
    series_ = item_.type == "Series";
    episode_ = item_.type == "Episode";

    backdrop_ = lv_image_create(root_);
    lv_obj_set_pos(backdrop_, 0, 0);
    lv_obj_add_flag(backdrop_, LV_OBJ_FLAG_HIDDEN);
    shade_ = lv_obj_create(root_);
    lv_obj_remove_style_all(shade_);
    lv_obj_set_size(shade_, platform::kScreenW, platform::kScreenH);
    lv_obj_set_style_bg_color(shade_, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_opa(shade_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(shade_, LV_OBJ_FLAG_SCROLLABLE);

    content_ = lv_obj_create(root_);
    lv_obj_remove_style_all(content_);
    lv_obj_set_size(content_, platform::kScreenW, 300);
    lv_obj_set_pos(content_, 0, 0);
    lv_obj_remove_flag(content_, LV_OBJ_FLAG_SCROLLABLE);

    // Poster (2:3) for films and shows, the still (16:9) for episodes.
    const int pw = episode_ ? 96 : 48, ph = episode_ ? 54 : 72;
    poster_ = std::make_unique<Card>(content_, app.fonts, pw, ph, 0);
    poster_->set_pos(8, 8);
    const int tx = 8 + pw + 8, tw = platform::kScreenW - tx - 6;

    kicker_ = make_label(content_, app.fonts.small, color::kAccent, "");
    lv_obj_set_pos(kicker_, tx, 6);
    lv_obj_set_width(kicker_, tw);
    lv_label_set_long_mode(kicker_, LV_LABEL_LONG_MODE_DOTS);
    title_ = make_label(content_, app.fonts.title, color::kText, item_.name);
    lv_obj_set_pos(title_, tx, 20);
    lv_obj_set_width(title_, tw);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    facts_ = make_label(content_, app.fonts.small, 0xC8C8C8, "");
    lv_obj_set_pos(facts_, tx, 43);
    lv_obj_set_width(facts_, tw);
    lv_label_set_long_mode(facts_, LV_LABEL_LONG_MODE_DOTS);
    extra_ = make_label(content_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(extra_, tx, 58);
    lv_obj_set_width(extra_, tw);
    lv_label_set_long_mode(extra_, LV_LABEL_LONG_MODE_DOTS);

    for (int i = 0; i < kButtons; ++i) {
      Button b;
      b.obj = lv_obj_create(content_);
      lv_obj_remove_style_all(b.obj);
      lv_obj_set_size(b.obj, 26, 26);
      lv_obj_set_pos(b.obj, 8 + i * 32, 84);
      lv_obj_set_style_radius(b.obj, 13, 0);
      lv_obj_set_style_bg_opa(b.obj, LV_OPA_COVER, 0);
      lv_obj_remove_flag(b.obj, LV_OBJ_FLAG_SCROLLABLE);
      b.icon = make_label(b.obj, app.fonts.bold, 0xFFFFFF, "");
      lv_obj_center(b.icon);
      buttons_.push_back(b);
    }
    action_label_ = make_label(content_, app.fonts.small, color::kText, "");
    lv_obj_set_pos(action_label_, 8, 113);
    lv_obj_set_width(action_label_, 304);
    lv_label_set_long_mode(action_label_, LV_LABEL_LONG_MODE_DOTS);

    overview_ = make_label(content_, app.fonts.small, 0xB0B0B0, "");
    lv_obj_set_pos(overview_, 8, 130);
    lv_obj_set_width(overview_, 304);
    lv_label_set_long_mode(overview_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(overview_, 38);

    if (series_ || episode_) {
      row_ = std::make_unique<CardRow>(content_, app.fonts, series_ ? "Seasons" : season_title(),
                                       series_ ? Shape::Portrait : Shape::Landscape, series_ ? 1 : 2,
                                       series_ ? 54 : 96, series_ ? 81 : 54);
      row_->set_y(kRowsY);
      if (series_) row_->captions = [](const jf::Item& it) { return std::make_pair(it.name, std::string()); };
      else row_->captions = [](const jf::Item& it) { return std::make_pair(jf::list_label(it), jf::runtime_text(it.runtime_ticks)); };
      lv_obj_set_height(content_, kRowsY + row_->height());
    }

    show_item();
    load();
  }

  void on_show() override {
    if (shown_) load();  // after playing: new resume point, watched marks
    shown_ = true;
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (in_row_) {
        focus_row(false);
        return true;
      }
      app_.nav->pop();
      return true;
    }
    if (in_row_) {
      if (k.key == Key::Up) {
        focus_row(false);
        return true;
      }
      if (k.key == Key::Enter && row_->current()) {
        const jf::Item it = *row_->current();
        if (series_) app_.nav->push(make_episodes_screen(app_, it));
        else app_.nav->push(make_detail_screen(app_, it));
        return true;
      }
      const bool used = row_->handle_key(k);
      if (used) row_->refresh(*app_.images);
      return used;
    }
    const int n = static_cast<int>(actions_.size());
    switch (k.key) {
      case Key::Left: if (sel_ > 0) --sel_; draw_buttons(); return true;
      case Key::Right: if (sel_ + 1 < n) ++sel_; draw_buttons(); return true;
      case Key::Down:
        if (row_ && !row_->empty()) focus_row(true);
        return true;
      case Key::Enter: activate(); return true;
      default: return false;
    }
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      refresh_images();
    }
  }

 private:
  enum class Action { Resume, Play, Restart, Audio, Subs, Played, Favorite, Series, Output };
  struct Button {
    lv_obj_t* obj = nullptr;
    lv_obj_t* icon = nullptr;
  };

  std::string season_title() const {
    if (item_.parent_index_number >= 0) return "More from Season " + std::to_string(item_.parent_index_number);
    return "More episodes";
  }

  void refresh_images() {
    poster_->refresh(*app_.images);
    if (row_) row_->refresh(*app_.images);
    if (!backdrop_pic_) {
      const jf::ImageRef ref = jf::backdrop_ref(item_);
      if (ref.valid()) {
        backdrop_pic_ = app_.images->get(ref, platform::kScreenW, platform::kScreenH);
        if (backdrop_pic_) {
          lv_image_set_src(backdrop_, &backdrop_pic_->dsc);
          lv_obj_remove_flag(backdrop_, LV_OBJ_FLAG_HIDDEN);
          lv_obj_set_style_bg_opa(shade_, LV_OPA_70, 0);  // the art shows through, dimmed for the text
        }
      }
    }
  }

  void show_item() {
    poster_->set(item_, episode_ ? jf::landscape_ref(item_) : jf::poster_ref(item_), "", "");
    std::string kicker;
    if (episode_) {
      kicker = item_.series_name;
    } else {
      for (size_t i = 0; i < item_.genres.size() && i < 3; ++i) kicker += (i ? ", " : "") + item_.genres[i];
    }
    lv_label_set_text(kicker_, kicker.c_str());
    lv_label_set_text(title_, item_.name.c_str());
    lv_label_set_text(facts_, jf::info_line(item_).c_str());
    std::string extra;
    if (item_.playable() && item_.runtime_ticks > 0) {
      const int64_t left = item_.runtime_ticks - (item_.user.played ? 0 : item_.user.position_ticks);
      const std::time_t end = std::time(nullptr) + static_cast<std::time_t>(left / 10000000);
      std::tm tm{};
      localtime_r(&end, &tm);
      char buf[32];
      std::strftime(buf, sizeof(buf), "Ends at %H:%M", &tm);
      extra = buf;
    }
    if (series_ && item_.user.unplayed_count > 0) extra = std::to_string(item_.user.unplayed_count) + " episodes to watch";
    if (episode_ && !item_.genres.empty()) extra += (extra.empty() ? "" : "  \xC2\xB7  ") + item_.genres.front();
    lv_label_set_text(extra_, extra.c_str());
    lv_label_set_text(overview_, item_.overview.empty() ? "No description." : item_.overview.c_str());
    build_actions();
    refresh_images();
  }

  void load() {
    auto client = app_.client;
    const jf::Item item = item_;
    const bool need_info = item_.playable() && !info_loaded_;
    struct Loaded {
      jf::Result<jf::Item> item;
      jf::Result<jf::PlaybackInfo> info;
      jf::Result<jf::ItemPage> row;
      jf::Result<jf::ItemPage> next;
    };
    app_.api->run(
        alive_,
        [client, item, need_info, series = series_, episode = episode_] {
          Loaded l;
          l.item = client->item(item.id);
          if (need_info) l.info = client->playback_info(item.id);
          if (series) {
            jf::ItemQuery q;
            q.parent_id = item.id;
            q.include_types = "Season";
            q.sort_by = "IndexNumber,SortName";
            l.row = client->items(q);
            l.next = client->next_up(1, item.id);
          } else if (episode && !item.season_id.empty()) {
            jf::ItemQuery q;
            q.parent_id = item.season_id;
            q.sort_by = "ParentIndexNumber,IndexNumber,SortName";
            q.limit = 200;
            l.row = client->items(q);
          }
          return l;
        },
        [this, need_info](Loaded l) {
          if (l.item.ok()) {
            item_ = l.item.value;
          } else if (l.item.error.kind == jf::ErrorKind::Unauthorized) {
            app_.error(l.item.error);
            return;
          }
          if (need_info && l.info.ok()) {
            info_ = l.info.value;
            info_loaded_ = true;
            audio_sel_ = 0;
            for (size_t i = 0; i < info_.audio.size(); ++i) {
              if (info_.audio[i].is_default) audio_sel_ = static_cast<int>(i);
            }
          }
          if (row_ && l.row.ok()) {
            std::vector<jf::Item> items = l.row.value.items;
            int at = 0;
            if (episode_) {
              for (int i = 0; i < static_cast<int>(items.size()); ++i) {
                if (items[static_cast<size_t>(i)].id == item_.id) at = i;
              }
              season_eps_ = items;
            }
            row_->set_items(std::move(items), row_loaded_);
            if (!row_loaded_ && episode_) row_->select(std::min(at + 1, static_cast<int>(row_->items().size()) - 1));
            row_loaded_ = true;
          }
          if (series_) {
            next_up_ = (l.next.ok() && !l.next.value.items.empty()) ? l.next.value.items.front() : jf::Item{};
          }
          show_item();
        });
  }

  void build_actions() {
    actions_.clear();
    if (series_) {
      if (!next_up_.id.empty()) actions_.push_back(Action::Play);
    } else if (item_.playable()) {
      if (item_.user.position_ticks > 0) {
        actions_.push_back(Action::Resume);
        actions_.push_back(Action::Restart);
      } else {
        actions_.push_back(Action::Play);
      }
      if (info_.audio.size() > 1) actions_.push_back(Action::Audio);
      if (!info_.subtitles.empty()) actions_.push_back(Action::Subs);
      if (app_.monitor_connected()) actions_.push_back(Action::Output);
    }
    actions_.push_back(Action::Played);
    actions_.push_back(Action::Favorite);
    if (episode_ && !item_.series_id.empty()) actions_.push_back(Action::Series);
    sel_ = std::clamp(sel_, 0, static_cast<int>(actions_.size()) - 1);
    draw_buttons();
  }

  bool hdmi_choice() const {
    const auto out = app_.video_out();
    return out.hdmi;
  }

  void draw_buttons() {
    for (int i = 0; i < kButtons; ++i) {
      Button& b = buttons_[static_cast<size_t>(i)];
      if (i >= static_cast<int>(actions_.size())) {
        lv_obj_add_flag(b.obj, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(b.obj, LV_OBJ_FLAG_HIDDEN);
      const Action a = actions_[static_cast<size_t>(i)];
      const bool sel = !in_row_ && i == sel_;
      const char* icon = "";
      uint32_t icon_color = 0xFFFFFF;
      switch (a) {
        case Action::Resume:
        case Action::Play: icon = LV_SYMBOL_PLAY; break;
        case Action::Restart: icon = "\xE2\x86\xBA"; break;  // anticlockwise arrow
        case Action::Audio: icon = LV_SYMBOL_AUDIO; break;
        case Action::Subs: icon = "CC"; break;
        case Action::Played:
          icon = "\xE2\x9C\x93";
          if (item_.user.played && !sel) icon_color = color::kAccent;
          break;
        case Action::Favorite:
          icon = "\xE2\x99\xA5";
          if (item_.user.favorite && !sel) icon_color = 0xE0475F;
          break;
        case Action::Series: icon = LV_SYMBOL_LIST; break;
        case Action::Output: icon = hdmi_choice() ? "TV" : LV_SYMBOL_VIDEO; break;
      }
      const bool primary = a == Action::Play || a == Action::Resume;
      lv_label_set_text(b.icon, icon);
      lv_obj_set_style_text_font(b.icon, (a == Action::Subs || a == Action::Output) ? app_.fonts.small : app_.fonts.bold, 0);
      lv_obj_set_style_text_color(b.icon, lv_color_hex(icon_color), 0);
      lv_obj_set_style_bg_color(b.obj, lv_color_hex(sel ? color::kAccent : primary ? 0x404040 : 0x2E2E2E), 0);
      lv_obj_set_style_outline_width(b.obj, sel ? 2 : 0, 0);
      lv_obj_set_style_outline_color(b.obj, lv_color_white(), 0);
      lv_obj_set_style_outline_pad(b.obj, 1, 0);
    }
    lv_label_set_text(action_label_, in_row_ ? "" : describe(sel_).c_str());
  }

  std::string describe(int i) const {
    if (i < 0 || i >= static_cast<int>(actions_.size())) return {};
    switch (actions_[static_cast<size_t>(i)]) {
      case Action::Resume: return "Resume from " + jf::format_ticks(item_.user.position_ticks);
      case Action::Restart: return "Play from the beginning";
      case Action::Play:
        if (series_) {
          std::string se;
          if (next_up_.parent_index_number >= 0) se = "S" + std::to_string(next_up_.parent_index_number) + ":E" + std::to_string(next_up_.index_number) + " - ";
          return "Play " + se + next_up_.name;
        }
        return "Play" + (item_.runtime_ticks > 0 ? "  \xC2\xB7  " + jf::runtime_text(item_.runtime_ticks) : std::string());
      case Action::Audio:
        return "Audio: " + info_.audio[static_cast<size_t>(audio_sel_)].label + "   (Enter: next)";
      case Action::Subs:
        return "Subtitles: " + (sub_sel_ < 0 ? std::string("Off") : info_.subtitles[static_cast<size_t>(sub_sel_)].label) + "   (Enter: next)";
      case Action::Played: return item_.user.played ? "Watched  (Enter: mark as not watched)" : "Mark as watched";
      case Action::Favorite: return item_.user.favorite ? "Favorite  (Enter: remove)" : "Add to favorites";
      case Action::Series: return "Go to " + item_.series_name;
      case Action::Output:
        return hdmi_choice() ? "Plays on the HDMI monitor, " + app_.hdmi_description() + "  (Enter: here)"
                             : "Plays on the Cardputer screen  (Enter: HDMI monitor)";
    }
    return {};
  }

  void activate() {
    if (sel_ < 0 || sel_ >= static_cast<int>(actions_.size())) return;
    switch (actions_[static_cast<size_t>(sel_)]) {
      case Action::Resume: play(item_.user.position_ticks); break;
      case Action::Play:
        if (series_) play_episode(next_up_);
        else play(0);
        break;
      case Action::Restart: play(0); break;
      case Action::Audio:
        audio_sel_ = (audio_sel_ + 1) % static_cast<int>(info_.audio.size());
        draw_buttons();
        break;
      case Action::Subs: {
        const int n = static_cast<int>(info_.subtitles.size()) + 1;  // + Off
        sub_sel_ = (sub_sel_ + 2) % n - 1;
        draw_buttons();
        break;
      }
      case Action::Played: toggle_played(); break;
      case Action::Favorite: toggle_favorite(); break;
      case Action::Series: {
        jf::Item s;
        s.id = item_.series_id;
        s.name = item_.series_name;
        s.type = "Series";
        s.is_folder = true;
        app_.nav->push(make_detail_screen(app_, s));
        break;
      }
      case Action::Output: {
        const bool to_hdmi = !hdmi_choice();
        app_.config.output = to_hdmi ? store::Output::Hdmi : store::Output::Lcd;
        app_.save();
        draw_buttons();
        break;
      }
    }
  }

  void play(int64_t start) {
    const int a = info_.audio.size() > 1 ? info_.audio[static_cast<size_t>(audio_sel_)].index : -1;
    const int s = sub_sel_ < 0 ? -1 : info_.subtitles[static_cast<size_t>(sub_sel_)].index;
    // Episodes: the rest of the season follows, like Jellyfin's "Up next".
    std::vector<jf::Item> queue{item_};
    if (episode_) {
      bool after = false;
      for (const auto& e : season_eps_) {
        if (after) queue.push_back(e);
        if (e.id == item_.id) after = true;
      }
    }
    app_.playback->play(std::move(queue), 0, start, a, s);
    app_.nav->push(make_player_screen(app_));
  }

  void play_episode(const jf::Item& ep) {
    if (ep.id.empty()) return;
    app_.playback->play({ep}, 0, ep.user.position_ticks);
    app_.nav->push(make_player_screen(app_));
  }

  void toggle_played() {
    item_.user.played = !item_.user.played;
    if (item_.user.played) item_.user.position_ticks = 0;
    auto client = app_.client;
    const std::string id = item_.id;
    const bool v = item_.user.played;
    app_.reports->post_job([client, id, v] { client->set_played(id, v); });
    show_item();
  }

  void toggle_favorite() {
    item_.user.favorite = !item_.user.favorite;
    auto client = app_.client;
    const std::string id = item_.id;
    const bool v = item_.user.favorite;
    app_.reports->post_job([client, id, v] { client->set_favorite(id, v); });
    app_.toast->show(v ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1200);
    draw_buttons();
  }

  void focus_row(bool on) {
    in_row_ = on;
    row_->set_focused(on);
    // Slide the page up so the row sits under the top edge; back down for the buttons.
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, content_);
    lv_anim_set_exec_cb(&a, [](void* o, int32_t v) { lv_obj_set_y(static_cast<lv_obj_t*>(o), v); });
    lv_anim_set_values(&a, lv_obj_get_y(content_), on ? -(kRowsY - 6) : 0);
    lv_anim_set_duration(&a, 160);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    draw_buttons();
    row_->refresh(*app_.images);
  }

  jf::Item item_;
  jf::Item next_up_;
  std::vector<jf::Item> season_eps_;
  jf::PlaybackInfo info_;
  bool info_loaded_ = false;
  bool series_ = false, episode_ = false;
  int audio_sel_ = 0;
  int sub_sel_ = -1;  // -1: off
  lv_obj_t* backdrop_;
  lv_obj_t* shade_;
  lv_obj_t* content_;
  PicturePtr backdrop_pic_;
  std::unique_ptr<Card> poster_;
  lv_obj_t* kicker_;
  lv_obj_t* title_;
  lv_obj_t* facts_;
  lv_obj_t* extra_;
  lv_obj_t* action_label_;
  lv_obj_t* overview_;
  std::vector<Button> buttons_;
  std::vector<Action> actions_;
  std::unique_ptr<CardRow> row_;
  int sel_ = 0;
  bool in_row_ = false;
  bool row_loaded_ = false;
  bool shown_ = false;
  uint32_t image_gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_detail_screen(App& app, const jf::Item& item) { return std::make_unique<DetailScreen>(app, item); }

}  // namespace finch::ui
