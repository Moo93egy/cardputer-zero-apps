// The player: video on the LCD, a remote control while the video plays on the HDMI monitor, and
// the Now Playing page for music.
#include <cstring>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"
#include "ui/rows.h"

namespace finch::ui {
namespace {

// ---------- Player ----------

class PlayerScreen : public Screen {
 public:
  explicit PlayerScreen(App& app) : Screen(app) {
    video_ = app.playback->is_video();
    hdmi_ = app.playback->on_hdmi();
    lv_obj_set_style_bg_color(root_, lv_color_black(), 0);
    if (hdmi_) build_remote();
    else if (video_) build_video();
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
        if (video_) pb.stop();  // audio keeps playing in the background; video (LCD or HDMI) stops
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
    if (video_ && !pb.loading() && pb.on_hdmi() != hdmi_) {
      // The video moved between the LCD and the monitor: rebuild this page for the new place.
      if (!closing_) {
        closing_ = true;
        app_.nav->replace(make_player_screen(app_));
      }
      return;
    }
    if (art_ && app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      art_->refresh(*app_.images);
    }
    if (video_ && !hdmi_ && pb.render(frame_.data(), platform::kScreenW, platform::kScreenH, platform::kScreenW * 2)) {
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

  // Big artwork on the left, the text on the right, a progress bar and transport buttons below.
  void build_now_playing(bool remote) {
    lv_obj_set_style_bg_color(root_, lv_color_hex(color::kBg), 0);
    // A soft gradient wash at the top, like Jellyfin's now-playing page.
    lv_obj_t* wash = lv_obj_create(root_);
    lv_obj_remove_style_all(wash);
    lv_obj_set_size(wash, platform::kScreenW, 110);
    lv_obj_set_style_bg_color(wash, lv_color_hex(0x2A1F38), 0);
    lv_obj_set_style_bg_grad_color(wash, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_grad_dir(wash, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(wash, LV_OPA_COVER, 0);

    const jf::Item& it = app_.playback->current();
    const int aw = remote ? 96 : 92, ah = remote ? 54 : 92;
    art_ = std::make_unique<Card>(root_, app_.fonts, aw, ah, 0);
    art_->set_pos(8, remote ? 26 : 8);
    art_->set(it, remote ? jf::landscape_ref(it) : jf::poster_ref(it), "", "");
    art_->refresh(*app_.images);
    const int tx = 8 + aw + 10, tw = platform::kScreenW - tx - 8;

    kicker_ = make_label(root_, app_.fonts.small, color::kAccent, remote ? "PLAYING ON THE HDMI MONITOR" : "NOW PLAYING");
    lv_obj_set_pos(kicker_, remote ? 8 : tx, remote ? 6 : 10);
    lv_obj_set_width(kicker_, remote ? 304 : tw);
    lv_label_set_long_mode(kicker_, LV_LABEL_LONG_MODE_DOTS);
    title_ = make_label(root_, app_.fonts.title, color::kText, "");
    lv_obj_set_width(title_, tw);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_height(title_, 44, 0);
    lv_obj_set_pos(title_, tx, remote ? 26 : 26);
    artist_ = make_label(root_, app_.fonts.normal, 0xD0D0D0, "");
    lv_obj_set_width(artist_, tw);
    lv_label_set_long_mode(artist_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(artist_, tx, 72);
    album_ = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_set_width(album_, tw);
    lv_label_set_long_mode(album_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(album_, tx, 90);

    bar_ = make_bar(root_, 8, 112, 304);
    time_ = make_label(root_, app_.fonts.small, color::kText, "");
    lv_obj_set_pos(time_, 8, 118);
    dur_ = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_align(dur_, LV_ALIGN_TOP_RIGHT, -8, 118);

    // Transport: previous, play/pause (accent circle), next.
    auto round = [this](int x, int size, bool accent, const char* sym) {
      lv_obj_t* b = lv_obj_create(root_);
      lv_obj_remove_style_all(b);
      lv_obj_set_size(b, size, size);
      lv_obj_set_pos(b, x, 146 - size / 2);
      lv_obj_set_style_radius(b, size / 2, 0);
      if (accent) style_gradient(b);
      lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* l = make_label(b, app_.fonts.bold, 0xFFFFFF, sym);
      lv_obj_center(l);
      return l;
    };
    round(118, 22, false, LV_SYMBOL_PREV);
    play_icon_ = round(146, 28, true, LV_SYMBOL_PAUSE);
    round(180, 22, false, LV_SYMBOL_NEXT);
    status_ = make_label(root_, app_.fonts.small, color::kWarn, "");
    lv_obj_set_pos(status_, 8, 140);
    hint_ = make_label(root_, app_.fonts.small, color::kDim, remote ? "o: play here" : "\xE2\x96\xB2\xE2\x96\xBC vol");
    lv_obj_align(hint_, LV_ALIGN_TOP_RIGHT, -8, 140);
  }

  void build_audio() { build_now_playing(false); }
  void build_remote() { build_now_playing(true); }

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
      if (art_) {
        art_->set(it, hdmi_ ? jf::landscape_ref(it) : jf::poster_ref(it), "", "");
        art_->refresh(*app_.images);
      }
      if (hdmi_) {
        lv_label_set_text(artist_, it.series_name.c_str());
        std::string sub = jf::info_line(it);
        lv_label_set_text(album_, sub.c_str());
        const std::string k = std::string("ON THE HDMI MONITOR  \xC2\xB7  ") +
                              (app_.config.hdmi_quality == store::HdmiQuality::P1080 ? "1080p" : "720p");
        lv_label_set_text(kicker_, k.c_str());
      } else if (!video_) {
        lv_label_set_text(artist_, it.artists.empty() ? it.album_artist.c_str() : it.artists.front().c_str());
        std::string album = it.album;
        if (pb.count() > 1) album += (album.empty() ? "" : "  \xC2\xB7  ") + std::string("Track ") + std::to_string(pb.index() + 1) + " of " + std::to_string(pb.count());
        lv_label_set_text(album_, album.c_str());
      }
    }
    const double dur = st.duration_s > 0 ? st.duration_s : it.runtime_ticks / 1e7;
    const int permille = dur > 0 ? static_cast<int>(st.position_s * 1000 / dur) : 0;
    lv_bar_set_value(bar_, std::max(0, std::min(1000, permille)), LV_ANIM_OFF);
    if (dur_) {
      lv_label_set_text(time_, jf::format_ticks(static_cast<int64_t>(st.position_s * 1e7)).c_str());
      lv_label_set_text(dur_, ("-" + jf::format_ticks(static_cast<int64_t>(std::max(0.0, dur - st.position_s) * 1e7))).c_str());
    } else {
      const std::string t = jf::format_ticks(static_cast<int64_t>(st.position_s * 1e7)) + " / " +
                            jf::format_ticks(static_cast<int64_t>(dur * 1e7));
      lv_label_set_text(time_, t.c_str());
    }
    if (play_icon_) lv_label_set_text(play_icon_, st.paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    const char* s = pb.loading() ? "Loading..." : st.buffering ? "Buffering..." : st.paused ? "Paused" : "";
    lv_label_set_text(status_, s);

    if (video_ && !hdmi_) {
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
  bool hdmi_ = false;
  bool closing_ = false;
  std::unique_ptr<Card> art_;
  lv_obj_t* kicker_ = nullptr;
  lv_obj_t* dur_ = nullptr;
  lv_obj_t* play_icon_ = nullptr;
  uint32_t image_gen_ = 0;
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

std::unique_ptr<Screen> make_player_screen(App& app) { return std::make_unique<PlayerScreen>(app); }

}  // namespace finch::ui
