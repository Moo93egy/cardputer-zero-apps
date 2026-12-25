// The player: video on the LCD with an info bar (channel, programme now and next, or the film's
// progress), or a remote-control page on the LCD while the video plays on the HDMI monitor.
#include <cstring>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace smartzeros::ui {
namespace {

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

lv_obj_t* make_tag(lv_obj_t* parent, const Fonts& f, const char* text, uint32_t bg) {
  lv_obj_t* b = lv_obj_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, LV_SIZE_CONTENT, 14);
  lv_obj_set_style_pad_hor(b, 4, 0);
  lv_obj_set_style_radius(b, 3, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* l = make_label(b, f.small, 0xFFFFFF, text);
  lv_obj_center(l);
  return b;
}

class PlayerScreen : public Screen {
 public:
  explicit PlayerScreen(App& app) : Screen(app) {
    hdmi_ = app.playback->on_hdmi();
    lv_obj_set_style_bg_color(root_, lv_color_black(), 0);
    if (hdmi_) build_remote();
    else build_video();
    overlay_until_ = app.now + 4500;
    update(app.now, true);
  }

  ~PlayerScreen() override {
    // The canvas points into frame_, which goes away before the base class deletes the objects.
    if (canvas_) lv_obj_delete(canvas_);
    canvas_ = nullptr;
  }

  bool on_key(const KeyEvent& k) override {
    Playback& pb = *app_.playback;
    overlay_until_ = app_.now + 4000;
    const bool live = pb.is_live();
    switch (k.key) {
      case Key::Esc:
        pb.stop();
        app_.nav->pop();
        return true;
      case Key::Enter:
        if (!live) pb.toggle_pause();
        return true;
      case Key::Up:
        if (live) pb.zap(-1);
        else pb.change_volume(5);
        return true;
      case Key::Down:
        if (live) pb.zap(1);
        else pb.change_volume(-5);
        return true;
      case Key::Left:
        if (!live) pb.seek(k.repeat ? -30 : -10);
        return true;
      case Key::Right:
        if (!live) pb.seek(k.repeat ? 30 : 10);
        return true;
      case Key::Backspace: pb.zap_back(); return true;
      case Key::Tab: overlay_until_ = overlay_shown_ ? app_.now : app_.now + 4000; return true;
      case Key::Char:
        switch (k.ch) {
          case ' ': pb.toggle_pause(); break;
          case '=':
          case '+': pb.change_volume(5); break;
          case '-':
          case '_': pb.change_volume(-5); break;
          case 'n': pb.next(); break;
          case 'p': pb.prev(); break;
          case 'o': pb.switch_output(); break;
          case 'h': {
            const bool on = app_.library->toggle_favorite(pb.current());
            app_.toast->show(on ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1500);
            break;
          }
          case 'g':
            if (pb.current().kind == iptv::Kind::Live) {
              std::vector<iptv::Entry> sib;
              app_.nav->push(make_guide_screen(app_, pb.current(), sib));
            }
            break;
          default: break;
        }
        return true;
      default: return false;
    }
  }

  void tick(uint32_t now) override {
    Playback& pb = *app_.playback;
    if (!pb.active()) {
      if (!closing_) {
        closing_ = true;
        app_.nav->pop();
      }
      return;
    }
    if (pb.on_hdmi() != hdmi_) {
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
    if (!hdmi_ && pb.render(frame_.data(), platform::kScreenW, platform::kScreenH, platform::kScreenW * 2)) {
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
    lv_obj_remove_flag(top_, LV_OBJ_FLAG_SCROLLABLE);
    tag_ = make_tag(top_, app_.fonts, "LIVE", color::kLive);
    lv_obj_align(tag_, LV_ALIGN_LEFT_MID, 4, 0);
    title_ = make_label(top_, app_.fonts.bold, color::kText, "");
    lv_obj_set_width(title_, 230);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
    lv_obj_align(title_, LV_ALIGN_LEFT_MID, 40, 0);
    clock_ = make_label(top_, app_.fonts.small, color::kText, "");
    lv_obj_align(clock_, LV_ALIGN_RIGHT_MID, -5, 0);

    bottom_ = lv_obj_create(root_);
    lv_obj_remove_style_all(bottom_);
    lv_obj_set_size(bottom_, platform::kScreenW, 42);
    lv_obj_set_pos(bottom_, 0, platform::kScreenH - 42);
    lv_obj_set_style_bg_color(bottom_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bottom_, LV_OPA_70, 0);
    lv_obj_remove_flag(bottom_, LV_OBJ_FLAG_SCROLLABLE);
    line1_ = make_label(bottom_, app_.fonts.bold, color::kText, "");
    lv_obj_set_width(line1_, 230);
    lv_label_set_long_mode(line1_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(line1_, lv_font_get_line_height(lv_obj_get_style_text_font(line1_, LV_PART_MAIN)));
    lv_obj_set_pos(line1_, 6, 2);
    time_ = make_label(bottom_, app_.fonts.small, color::kDim, "");
    lv_obj_align(time_, LV_ALIGN_TOP_RIGHT, -6, 4);
    bar_ = make_bar(bottom_, 6, 21, 308);
    line2_ = make_label(bottom_, app_.fonts.small, color::kDim, "");
    lv_obj_set_width(line2_, 236);
    lv_label_set_long_mode(line2_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(line2_, lv_font_get_line_height(lv_obj_get_style_text_font(line2_, LV_PART_MAIN)));
    lv_obj_set_pos(line2_, 6, 27);
    status_ = make_label(bottom_, app_.fonts.small, color::kWarn, "");
    lv_obj_align(status_, LV_ALIGN_BOTTOM_RIGHT, -6, -1);

    center_ = make_label(root_, app_.fonts.bold, color::kText, "Tuning in...");
    lv_obj_set_width(center_, 300);
    lv_label_set_long_mode(center_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(center_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(center_, LV_ALIGN_CENTER, 0, 0);
  }

  // The LCD while the video plays on the monitor: the logo or poster, what is on, and the keys.
  void build_remote() {
    lv_obj_set_style_bg_color(root_, lv_color_hex(color::kBg), 0);
    lv_obj_t* wash = lv_obj_create(root_);
    lv_obj_remove_style_all(wash);
    lv_obj_set_size(wash, platform::kScreenW, 100);
    lv_obj_set_style_bg_color(wash, lv_color_hex(0x3A220C), 0);
    lv_obj_set_style_bg_grad_color(wash, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_grad_dir(wash, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(wash, LV_OPA_COVER, 0);

    kicker_ = make_label(root_, app_.fonts.small, color::kAccent, "PLAYING ON THE HDMI MONITOR");
    lv_obj_set_pos(kicker_, 8, 5);
    clock_ = make_label(root_, app_.fonts.small, color::kText, "");
    lv_obj_align(clock_, LV_ALIGN_TOP_RIGHT, -8, 5);
    art_ = std::make_unique<Card>(root_, app_.fonts, 80, 60, 0);
    art_->set_pos(8, 24);
    tag_ = make_tag(root_, app_.fonts, "LIVE", color::kLive);
    lv_obj_set_pos(tag_, 96, 24);
    title_ = make_label(root_, app_.fonts.title, color::kText, "");
    lv_obj_set_width(title_, 214);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
    lv_obj_set_pos(title_, 96, 40);
    line1_ = make_label(root_, app_.fonts.normal, color::kText, "");
    lv_obj_set_width(line1_, 214);
    lv_label_set_long_mode(line1_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(line1_, lv_font_get_line_height(lv_obj_get_style_text_font(line1_, LV_PART_MAIN)));
    lv_obj_set_pos(line1_, 96, 64);
    bar_ = make_bar(root_, 8, 96, 304);
    time_ = make_label(root_, app_.fonts.small, color::kText, "");
    lv_obj_set_pos(time_, 8, 103);
    line2_ = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_set_width(line2_, 304);
    lv_label_set_long_mode(line2_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(line2_, lv_font_get_line_height(lv_obj_get_style_text_font(line2_, LV_PART_MAIN)));
    lv_obj_set_pos(line2_, 8, 120);
    status_ = make_label(root_, app_.fonts.small, color::kWarn, "");
    lv_obj_align(status_, LV_ALIGN_TOP_RIGHT, -8, 103);
    hint_ = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_set_pos(hint_, 8, 150);
  }

  void update(uint32_t now, bool force) {
    last_update_ = now;
    Playback& pb = *app_.playback;
    const iptv::Entry& it = pb.current();
    const player::State& st = pb.state();
    const bool live = pb.is_live();
    const bool catchup = pb.is_catchup();
    const time_t t = std::time(nullptr);
    if (clock_) lv_label_set_text(clock_, app_.clock(t).c_str());

    if (force || it.key() != shown_key_ || catchup != shown_catchup_) {
      shown_key_ = it.key();
      shown_catchup_ = catchup;
      std::string title;
      if (it.kind == iptv::Kind::Live) title = (it.num > 0 ? std::to_string(it.num) + "  " : "") + it.name;
      else if (it.kind == iptv::Kind::Episode) title = it.series_name + "  " + iptv::episode_label(it).substr(0, iptv::episode_label(it).find(" \xC2\xB7"));
      else title = it.name;
      lv_label_set_text(title_, title.c_str());
      if (tag_) {
        lv_obj_t* l = lv_obj_get_child(tag_, 0);
        if (live) {
          lv_label_set_text(l, "LIVE");
          lv_obj_set_style_bg_color(tag_, lv_color_hex(color::kLive), 0);
        } else if (catchup) {
          lv_label_set_text(l, "\xE2\x86\xBA");
          lv_obj_set_style_bg_color(tag_, lv_color_hex(0x2C8C7A), 0);
        } else {
          lv_label_set_text(l, it.kind == iptv::Kind::Episode ? "EP" : "FILM");
          lv_obj_set_style_bg_color(tag_, lv_color_hex(0x5A3A0A), 0);
        }
      }
      if (art_) {
        art_->set(it.name, image_of(it), "", "");
        art_->refresh(*app_.images);
      }
      if (hint_) {
        lv_label_set_text(hint_, live ? "\xE2\x96\xB2\xE2\x96\xBC channel  \xC2\xB7  g guide  \xC2\xB7  o play here  \xC2\xB7  Esc stop"
                                      : "\xE2\x97\x80\xE2\x96\xB6 seek  \xC2\xB7  Space pause  \xC2\xB7  o play here");
      }
    }

    // Programme (live), programme replayed (catch-up), or the film / episode.
    std::string l1, l2, tm;
    int permille = 0;
    if (live) {
      const iptv::Programme* now_p = nullptr;
      const iptv::Programme* next_p = nullptr;
      for (const auto& p : pb.guide()) {
        if (!now_p && p.live_at(t)) now_p = &p;
        else if (p.start >= t && !next_p) next_p = &p;
      }
      if (now_p) {
        l1 = now_p->title;
        tm = app_.clock(now_p->start) + " - " + app_.clock(now_p->end);
        permille = static_cast<int>(1000.0 * (t - now_p->start) / std::max<time_t>(1, now_p->end - now_p->start));
      } else {
        l1 = it.name;
      }
      if (next_p) l2 = "Next " + app_.clock(next_p->start) + "  " + next_p->title;
      else if (pb.count() > 1) l2 = "\xE2\x96\xB2\xE2\x96\xBC channel " + std::to_string(pb.index() + 1) + " of " + std::to_string(pb.count());
    } else {
      const double dur = st.duration_s > 0 ? st.duration_s : it.duration_s;
      permille = dur > 0 ? static_cast<int>(st.position_s * 1000 / dur) : 0;
      tm = iptv::format_time(st.position_s) + (dur > 0 ? " / " + iptv::format_time(dur) : "");
      if (catchup) {
        const auto& p = pb.catchup_programme();
        l1 = p.title;
        l2 = iptv::day_text(p.start, t) + " " + app_.clock(p.start) + " - " + app_.clock(p.end);
      } else {
        l1 = it.kind == iptv::Kind::Episode ? (it.name.empty() ? iptv::episode_label(it) : it.name) : iptv::info_line(it);
        if (it.kind == iptv::Kind::Episode && pb.count() > pb.index() + 1) l2 = "n next episode \xC2\xB7 p previous";
      }
    }
    if (!pb.dead().empty()) {
      if (hdmi_) l1 = "Does not play";
      l2 = hdmi_ ? pb.dead() : "\xE2\x96\xB2\xE2\x96\xBC or n: another channel";
    }
    lv_label_set_text(line1_, l1.c_str());
    lv_label_set_text(line2_, l2.c_str());
    lv_label_set_text(time_, tm.c_str());
    lv_bar_set_value(bar_, std::clamp(permille, 0, 1000), LV_ANIM_OFF);
    const bool dead = !pb.dead().empty();
    const char* s = dead ? "" : !st.started ? "Loading..." : st.buffering ? "Buffering..." : st.paused ? "Paused" : "";
    lv_label_set_text(status_, s);

    if (!hdmi_) {
      const bool waiting = dead || !st.started;
      if (waiting) lv_obj_remove_flag(center_, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(center_, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(center_, dead ? pb.dead().c_str() : live ? "Tuning in..." : "Loading...");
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

  bool hdmi_ = false;
  bool closing_ = false;
  std::unique_ptr<Card> art_;
  std::vector<uint8_t> frame_;
  lv_obj_t* canvas_ = nullptr;
  lv_obj_t* top_ = nullptr;
  lv_obj_t* bottom_ = nullptr;
  lv_obj_t* center_ = nullptr;
  lv_obj_t* tag_ = nullptr;
  lv_obj_t* title_ = nullptr;
  lv_obj_t* clock_ = nullptr;
  lv_obj_t* kicker_ = nullptr;
  lv_obj_t* line1_ = nullptr;
  lv_obj_t* line2_ = nullptr;
  lv_obj_t* bar_ = nullptr;
  lv_obj_t* time_ = nullptr;
  lv_obj_t* status_ = nullptr;
  lv_obj_t* hint_ = nullptr;
  std::string shown_key_;
  bool shown_catchup_ = false;
  uint32_t image_gen_ = 0;
  uint32_t last_update_ = 0;
  uint32_t overlay_until_ = 0;
  bool overlay_shown_ = true;
};

}  // namespace

std::unique_ptr<Screen> make_player_screen(App& app) { return std::make_unique<PlayerScreen>(app); }

}  // namespace smartzeros::ui
