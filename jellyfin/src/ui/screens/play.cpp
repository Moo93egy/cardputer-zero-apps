// Item details (videos) and the player.
#include <cstring>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace finch::ui {
namespace {

// ---------- Details ----------

class DetailScreen : public Screen {
 public:
  DetailScreen(App& app, jf::Item item) : Screen(app), header_(root_, app.fonts, item.name), item_(std::move(item)) {
    sub_ = make_label(root_, app.fonts.small, color::kAccent2, jf::subtitle_line(item_));
    lv_obj_set_pos(sub_, 6, 21);
    lv_obj_set_width(sub_, 308);
    lv_label_set_long_mode(sub_, LV_LABEL_LONG_MODE_DOTS);

    overview_ = make_label(root_, app.fonts.small, color::kText, item_.overview);
    lv_obj_set_pos(overview_, 6, 37);
    lv_obj_set_size(overview_, 308, 56);
    lv_label_set_long_mode(overview_, LV_LABEL_LONG_MODE_DOTS);

    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 95, 316, 75);
    build_actions();
    load();
  }

  void on_show() override {
    if (shown_) load();  // after playing: new resume point
    shown_ = true;
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    const bool cycle = k.key == Key::Left || k.key == Key::Right;
    if (k.key == Key::Enter || cycle) {
      const int i = list_->selected();
      if (i < 0 || i >= static_cast<int>(actions_.size())) return true;
      const int dir = k.key == Key::Left ? -1 : 1;
      switch (actions_[static_cast<size_t>(i)]) {
        case Action::Resume:
          if (!cycle) play(item_.user.position_ticks);
          break;
        case Action::Play:
          if (!cycle) play(0);
          break;
        case Action::Audio:
          if (!info_.audio.empty()) audio_sel_ = (audio_sel_ + dir + static_cast<int>(info_.audio.size())) % static_cast<int>(info_.audio.size());
          build_actions();
          break;
        case Action::Subs: {
          const int n = static_cast<int>(info_.subtitles.size()) + 1;  // + Off
          sub_sel_ = ((sub_sel_ + 1 + dir) % n + n) % n - 1;
          build_actions();
          break;
        }
        case Action::Played:
          if (!cycle) toggle_played();
          break;
        case Action::Favorite:
          if (!cycle) toggle_favorite();
          break;
        case Action::Series:
          if (!cycle && !item_.series_id.empty()) {
            jf::Item s;
            s.id = item_.series_id;
            s.name = item_.series_name;
            s.type = "Series";
            s.is_folder = true;
            open_item(app_, s, {}, 0);
          }
          break;
      }
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  enum class Action { Resume, Play, Audio, Subs, Played, Favorite, Series };

  void load() {
    auto client = app_.client;
    const std::string id = item_.id;
    struct Loaded {
      jf::Result<jf::Item> item;
      jf::Result<jf::PlaybackInfo> info;
    };
    const bool need_info = !info_loaded_;
    app_.api->run(
        alive_,
        [client, id, need_info] {
          Loaded l;
          l.item = client->item(id);
          if (need_info) l.info = client->playback_info(id);
          return l;
        },
        [this, need_info](Loaded l) {
          if (l.item.ok()) {
            item_ = l.item.value;
            lv_label_set_text(overview_, item_.overview.empty() ? "No description." : item_.overview.c_str());
            lv_label_set_text(sub_, jf::subtitle_line(item_).c_str());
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
          build_actions();
        });
  }

  void build_actions() {
    actions_.clear();
    std::vector<ListView::Row> rows;
    if (item_.user.position_ticks > 0) {
      actions_.push_back(Action::Resume);
      rows.push_back({"▶ Resume from " + jf::format_ticks(item_.user.position_ticks), "", false});
      actions_.push_back(Action::Play);
      rows.push_back({"Play from the start", "", false});
    } else {
      actions_.push_back(Action::Play);
      rows.push_back({"▶ Play", item_.runtime_ticks > 0 ? jf::format_ticks(item_.runtime_ticks) : "", false});
    }
    if (info_.audio.size() > 1) {
      actions_.push_back(Action::Audio);
      rows.push_back({"Audio", "◀ " + info_.audio[static_cast<size_t>(audio_sel_)].label + " ▶", false});
    }
    if (!info_.subtitles.empty()) {
      actions_.push_back(Action::Subs);
      rows.push_back({"Subtitles", "◀ " + (sub_sel_ < 0 ? std::string("Off") : info_.subtitles[static_cast<size_t>(sub_sel_)].label) + " ▶", false});
    }
    if (item_.type == "Episode" && !item_.series_id.empty()) {
      actions_.push_back(Action::Series);
      rows.push_back({"Go to " + item_.series_name, "", false});
    }
    actions_.push_back(Action::Played);
    rows.push_back({item_.user.played ? "Mark as not watched" : "Mark as watched", "", false});
    actions_.push_back(Action::Favorite);
    rows.push_back({item_.user.favorite ? "Remove from favorites" : "Add to favorites", "", false});
    list_->set_rows(rows, true);
  }

  void play(int64_t start) {
    const int a = info_.audio.size() > 1 ? info_.audio[static_cast<size_t>(audio_sel_)].index : -1;
    const int s = sub_sel_ < 0 ? -1 : info_.subtitles[static_cast<size_t>(sub_sel_)].index;
    app_.playback->play({item_}, 0, start, a, s);
    app_.nav->push(make_player_screen(app_));
  }

  void toggle_played() {
    item_.user.played = !item_.user.played;
    if (item_.user.played) item_.user.position_ticks = 0;
    auto client = app_.client;
    const std::string id = item_.id;
    const bool v = item_.user.played;
    app_.reports->post_job([client, id, v] { client->set_played(id, v); });
    build_actions();
  }

  void toggle_favorite() {
    item_.user.favorite = !item_.user.favorite;
    auto client = app_.client;
    const std::string id = item_.id;
    const bool v = item_.user.favorite;
    app_.reports->post_job([client, id, v] { client->set_favorite(id, v); });
    app_.toast->show(v ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1200);
    build_actions();
  }

  Header header_;
  jf::Item item_;
  jf::PlaybackInfo info_;
  bool info_loaded_ = false;
  int audio_sel_ = 0;
  int sub_sel_ = -1;  // -1: off
  lv_obj_t* sub_;
  lv_obj_t* overview_;
  std::unique_ptr<ListView> list_;
  std::vector<Action> actions_;
  bool shown_ = false;
};

// ---------- Player ----------

class PlayerScreen : public Screen {
 public:
  explicit PlayerScreen(App& app) : Screen(app) {
    video_ = app.playback->is_video();
    lv_obj_set_style_bg_color(root_, lv_color_black(), 0);
    if (video_) build_video();
    else build_audio();
    overlay_until_ = app.now + 4000;  // show the title and time when the video starts
    update(app.now, true);
  }

  ~PlayerScreen() override {
    // The canvas points into frame_, which goes away before the base class deletes the objects.
    if (canvas_) lv_obj_delete(canvas_);
    canvas_ = nullptr;
  }

  bool on_key(const KeyEvent& k) override {
    Playback& pb = *app_.playback;
    overlay_until_ = app_.now + 3500;
    switch (k.key) {
      case Key::Esc:
        if (video_) pb.stop();  // audio keeps playing in the background
        app_.nav->pop();
        return true;
      case Key::Enter: pb.toggle_pause(); return true;
      case Key::Char:
        if (k.ch == ' ' || k.ch == 'q' || k.ch == 'k') pb.toggle_pause();
        else if (k.ch == 'n') pb.next();
        else if (k.ch == 'p') pb.prev();
        else if (k.ch == 's') {
          pb.stop();
          app_.nav->pop();
        } else if (k.ch == 'w') pb.seek(-15);
        else if (k.ch == 'e') pb.seek(15);
        return true;
      case Key::Left: pb.seek(k.repeat ? -30 : -10); return true;
      case Key::Right: pb.seek(k.repeat ? 30 : 10); return true;
      case Key::Up: pb.change_volume(5); return true;
      case Key::Down: pb.change_volume(-5); return true;
      case Key::Tab: overlay_until_ = overlay_shown_ ? app_.now : app_.now + 3500; return true;
      default: return false;
    }
  }

  void tick(uint32_t now) override {
    Playback& pb = *app_.playback;
    if (!pb.active()) {
      // The queue ended or playback failed: go back to where the person was.
      if (!closing_) {
        closing_ = true;
        app_.nav->pop();
      }
      return;
    }
    if (video_ && pb.render(frame_.data(), platform::kScreenW, platform::kScreenH, platform::kScreenW * 2)) {
      lv_obj_invalidate(canvas_);
    }
    if (now - last_update_ >= 250) update(now, false);
  }

 private:
  void build_video() {
    frame_.assign(static_cast<size_t>(platform::kScreenW) * platform::kScreenH * 2, 0);
    canvas_ = lv_canvas_create(root_);
    lv_canvas_set_buffer(canvas_, frame_.data(), platform::kScreenW, platform::kScreenH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(canvas_, 0, 0);

    top_ = lv_obj_create(root_);
    lv_obj_remove_style_all(top_);
    lv_obj_set_size(top_, platform::kScreenW, 20);
    lv_obj_set_style_bg_color(top_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(top_, LV_OPA_70, 0);
    title_ = make_label(top_, app_.fonts.bold, color::kText, "");
    lv_obj_set_width(title_, 300);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(title_, LV_ALIGN_LEFT_MID, 6, 0);

    bottom_ = lv_obj_create(root_);
    lv_obj_remove_style_all(bottom_);
    lv_obj_set_size(bottom_, platform::kScreenW, 26);
    lv_obj_set_pos(bottom_, 0, platform::kScreenH - 26);
    lv_obj_set_style_bg_color(bottom_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bottom_, LV_OPA_70, 0);
    bar_ = make_bar(bottom_, 6, 4, 308);
    time_ = make_label(bottom_, app_.fonts.small, color::kText, "");
    lv_obj_set_pos(time_, 6, 10);
    status_ = make_label(bottom_, app_.fonts.small, color::kWarn, "");
    lv_obj_align(status_, LV_ALIGN_BOTTOM_RIGHT, -6, -1);

    center_ = make_label(root_, app_.fonts.bold, color::kText, "Loading...");
    lv_obj_align(center_, LV_ALIGN_CENTER, 0, 0);
  }

  void build_audio() {
    lv_obj_set_style_bg_color(root_, lv_color_hex(color::kBg), 0);
    Header* h = new Header(root_, app_.fonts, "Now playing");
    header_.reset(h);
    title_ = make_label(root_, app_.fonts.title, color::kText, "");
    lv_obj_set_width(title_, 304);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(title_, 8, 30);
    artist_ = make_label(root_, app_.fonts.normal, color::kAccent2, "");
    lv_obj_set_width(artist_, 304);
    lv_label_set_long_mode(artist_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(artist_, 8, 56);
    album_ = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_set_width(album_, 304);
    lv_label_set_long_mode(album_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(album_, 8, 76);
    bar_ = make_bar(root_, 8, 104, 304);
    time_ = make_label(root_, app_.fonts.small, color::kText, "");
    lv_obj_set_pos(time_, 8, 112);
    status_ = make_label(root_, app_.fonts.small, color::kWarn, "");
    lv_obj_align(status_, LV_ALIGN_TOP_RIGHT, -8, 112);
    hint_ = make_label(root_, app_.fonts.small, color::kDim, "Enter pause  ◀▶ seek  ▲▼ volume  n/p track  Esc back");
    lv_obj_set_pos(hint_, 8, 150);
  }

  lv_obj_t* make_bar(lv_obj_t* parent, int x, int y, int w) {
    lv_obj_t* b = lv_bar_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, 4);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A4350), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(color::kAccent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, 2, LV_PART_INDICATOR);
    lv_bar_set_range(b, 0, 1000);
    return b;
  }

  void update(uint32_t now, bool force) {
    last_update_ = now;
    Playback& pb = *app_.playback;
    const jf::Item& it = pb.current();
    const player::State& st = pb.state();
    if (force || it.id != shown_id_) {
      shown_id_ = it.id;
      lv_label_set_text(title_, it.name.c_str());
      if (!video_) {
        lv_label_set_text(artist_, it.artists.empty() ? it.album_artist.c_str() : it.artists.front().c_str());
        std::string album = it.album;
        if (pb.count() > 1) album += (album.empty() ? "" : "  ·  ") + std::string("Track ") + std::to_string(pb.index() + 1) + " of " + std::to_string(pb.count());
        lv_label_set_text(album_, album.c_str());
      }
    }
    const double dur = st.duration_s > 0 ? st.duration_s : it.runtime_ticks / 1e7;
    const int permille = dur > 0 ? static_cast<int>(st.position_s * 1000 / dur) : 0;
    lv_bar_set_value(bar_, std::max(0, std::min(1000, permille)), LV_ANIM_OFF);
    const std::string t = jf::format_ticks(static_cast<int64_t>(st.position_s * 1e7)) + " / " +
                          jf::format_ticks(static_cast<int64_t>(dur * 1e7));
    lv_label_set_text(time_, t.c_str());
    const char* s = pb.loading() ? "Loading..." : st.buffering ? "Buffering..." : st.paused ? "Paused" : "";
    lv_label_set_text(status_, s);

    if (video_) {
      const bool waiting = pb.loading() || !st.started;
      if (waiting) lv_obj_remove_flag(center_, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(center_, LV_OBJ_FLAG_HIDDEN);
      const bool show = waiting || st.paused || st.buffering || static_cast<int32_t>(overlay_until_ - now) > 0;
      if (show != overlay_shown_ || force) {
        overlay_shown_ = show;
        for (lv_obj_t* o : {top_, bottom_}) {
          if (show) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
          else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
      }
    }
  }

  bool video_ = false;
  bool closing_ = false;
  std::vector<uint8_t> frame_;
  std::unique_ptr<Header> header_;
  lv_obj_t* canvas_ = nullptr;
  lv_obj_t* top_ = nullptr;
  lv_obj_t* bottom_ = nullptr;
  lv_obj_t* center_ = nullptr;
  lv_obj_t* title_ = nullptr;
  lv_obj_t* artist_ = nullptr;
  lv_obj_t* album_ = nullptr;
  lv_obj_t* bar_ = nullptr;
  lv_obj_t* time_ = nullptr;
  lv_obj_t* status_ = nullptr;
  lv_obj_t* hint_ = nullptr;
  std::string shown_id_;
  uint32_t last_update_ = 0;
  uint32_t overlay_until_ = 0;
  bool overlay_shown_ = true;
};

}  // namespace

std::unique_ptr<Screen> make_detail_screen(App& app, const jf::Item& item) { return std::make_unique<DetailScreen>(app, item); }
std::unique_ptr<Screen> make_player_screen(App& app) { return std::make_unique<PlayerScreen>(app); }

}  // namespace finch::ui
