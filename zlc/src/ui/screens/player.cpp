// The player: the video with bars that hide themselves, or a page with the cover for music and for what plays on the
// monitor.
#include <algorithm>
#include <ctime>

#include "platform/platform.h"
#include "ui/app.h"

namespace zlc::ui {
namespace {

using media::Kind;
constexpr int kW = platform::kScreenW, kH = platform::kScreenH;

class PlayerScreen : public Screen {
 public:
  explicit PlayerScreen(App& app) : Screen(app) {
    lv_obj_set_style_bg_color(root_, lv_color_black(), 0);
    build_video();
    build_page();
    menu_ = std::make_unique<MenuView>(root_, app.fonts, 96, 6, 220, 158);
    show_bars(4500);
    update(app.now);
  }

  ~PlayerScreen() override {
    // The canvas points into frame_, which goes away before the base class deletes the objects.
    if (canvas_) lv_obj_delete(canvas_);
  }

  // Letters are VLC's here; the lower-case f x z c stay arrows, as in every app on the Zero, and get Shift instead.
  bool on_key(const KeyEvent& k) override {
    Playback& pb = *app_.playback;
    if (menu_->is_open()) {
      if (k.key == Key::Esc || k.key == Key::Backspace) menu_->close();
      else if (k.key == Key::Tab) menu_->close_all();
      else menu_->on_key(k);
      return true;
    }
    if (k.key == Key::Char && k.ctrl) return with_ctrl(k.ch);
    const bool channels = pb.live() && pb.count() > 1;
    switch (k.key) {
      case Key::Esc:
        // Music goes on while you look around; a video stops.
        if (pb.active() && pb.state().loaded && !pb.state().has_video) app_.info("Plays on. s stops it, Space brings you back.");
        else pb.stop();
        app_.nav->pop();
        return true;
      case Key::Enter: pause(); return true;
      case Key::Tab: menu_->open(player_menu(app_, *menu_)); return true;
      case Key::Backspace: pb.seek_to(0); show_bars(); return true;
      case Key::Home: pb.seek_to(0); show_bars(); return true;
      case Key::Up:
        if (channels && !k.ctrl) pb.prev();
        else pb.change_volume(5);
        return true;
      case Key::Down:
        if (channels && !k.ctrl) pb.next();
        else pb.change_volume(-5);
        return true;
      case Key::Left:
      case Key::Right: {
        const double by = k.ctrl ? 60 : k.shift ? 3 : k.repeat ? 30 : 10;
        pb.seek(k.key == Key::Left ? -by : by);
        show_bars();
        return true;
      }
      case Key::PageUp: pb.chapter(1); return true;
      case Key::PageDown: pb.chapter(-1); return true;
      case Key::Char: return letter(k.ch);
      default: return false;
    }
  }

  bool shows_video() const override { return !page_shown_; }

  void tick(uint32_t now) override {
    Playback& pb = *app_.playback;
    if (!pb.active()) {
      if (!closing_) app_.nav->pop();
      closing_ = true;
      return;
    }
    art_->refresh(*app_.images);
    if (pb.on_hdmi() != hdmi_) {
      hdmi_ = pb.on_hdmi();
      std::fill(frame_.begin(), frame_.end(), 0);
      show_bars();
    }
    if (pb.current().url != shown_) {
      std::fill(frame_.begin(), frame_.end(), 0);
      lv_obj_invalidate(canvas_);
      show_bars();
      update(now);
    }
    if (!hdmi_ && pb.render(frame_.data(), kW, kH, kW * 2)) lv_obj_invalidate(canvas_);
    if (now - last_update_ >= 250) update(now);
  }

 private:
  void show_bars(uint32_t for_ms = 3500) {
    bars_until_ = app_.now + for_ms;
    last_update_ = app_.now - 250;
  }

  void pause() {
    app_.playback->toggle_pause();
    show_bars();
  }

  bool with_ctrl(char c) {
    switch (c) {
      case 't': if (!app_.playback->live()) app_.nav->push(make_time_screen(app_)); return true;
      case 'l': app_.nav->push(make_queue_screen(app_)); return true;
      case 'e': menu_->open(equalizer_menu(app_)); return true;
      case 'i': menu_->open(info_menu(app_)); return true;
      case 'p': app_.nav->push(make_settings_screen(app_)); return true;
      default: return false;
    }
  }

  bool letter(char c) {
    Playback& pb = *app_.playback;
    const bool channel = pb.live();
    switch (c) {
      case ' ': pause(); break;
      case 's':
        pb.stop();
        app_.nav->pop();
        break;
      case 'n': pb.next(); break;
      case 'p': pb.prev(); break;
      case 'N': pb.chapter(1); break;
      case 'P': pb.chapter(-1); break;
      case 'm': pb.toggle_mute(); break;
      case 'F':
      case 'o': pb.switch_output(); break;
      case 'i':
      case 't': bars_shown_ && !page_shown_ ? show_bars(0) : show_bars(6000); break;
      case 'v': pb.cycle_track("sub", 1); break;
      case 'V': pb.toggle_subtitles(); break;
      case 'b': pb.cycle_track("audio", 1); break;
      case 'g': pb.change_sub_delay(-0.05); break;
      case 'H': pb.change_sub_delay(0.05); break;
      case 'G': pb.change_sub_delay(-0.05); break;
      case 'j': pb.change_audio_delay(-0.05); break;
      case 'k': pb.change_audio_delay(0.05); break;
      // A channel has no speed; there these are the volume, as Up and Down change the channel.
      case '+': channel ? pb.change_volume(5) : pb.step_speed(1, false); break;
      case '-': channel ? pb.change_volume(-5) : pb.step_speed(-1, false); break;
      case ']': if (!channel) pb.step_speed(1, true); break;
      case '[': if (!channel) pb.step_speed(-1, true); break;
      case '=': pb.set_speed(1); break;
      case 'e': pb.frame_step(); break;
      case 'a': pb.set_aspect(pb.aspect() + 1); break;
      case 'C': pb.set_crop(pb.crop() + 1); break;
      case 'Z': pb.set_zoom(pb.zoom() + 0.25); break;
      case 'X': pb.set_zoom(pb.zoom() - 0.25); break;
      case 'd': pb.toggle_deinterlace(); break;
      case 'l': pb.cycle_repeat(); break;
      case 'L': pb.loop_ab(); break;
      case 'r': pb.toggle_shuffle(); break;
      case 'R': pb.toggle_record(); break;
      case 'S': pb.snapshot(); break;
      case 'q': app_.nav->push(make_queue_screen(app_)); break;
      case 'u': menu_->open(equalizer_menu(app_)); break;
      case 'h': app_.info(app_.library->toggle_favorite(pb.current()) ? "Added to favorites" : "Removed from favorites"); break;
      case '?': app_.nav->push(make_help_screen(app_)); break;
      default: return false;
    }
    return true;
  }

  lv_obj_t* shade(int y, int h) {
    lv_obj_t* o = lv_obj_create(root_);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, y);
    lv_obj_set_size(o, kW, h);
    lv_obj_set_style_bg_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_70, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
  }

  void build_video() {
    frame_.assign(static_cast<size_t>(kW) * kH * 2, 0);
    canvas_ = lv_canvas_create(root_);
    lv_canvas_set_buffer(canvas_, frame_.data(), kW, kH, LV_COLOR_FORMAT_RGB565);
    const Fonts& f = app_.fonts;
    top_ = shade(0, 20);
    video_title_ = make_line(top_, f.bold, color::kText, 6, 2, 262);
    clock_ = make_label(top_, f.small, color::kText, "");
    lv_obj_align(clock_, LV_ALIGN_RIGHT_MID, -5, 0);
    bottom_ = shade(kH - 30, 30);
    video_icon_ = make_label(bottom_, f.icons, color::kText, LV_SYMBOL_PLAY);
    lv_obj_set_pos(video_icon_, 6, 12);
    video_bar_ = make_bar(bottom_, 6, 4, kW - 12, 4);
    video_time_ = make_label(bottom_, f.small, color::kText, "");
    lv_obj_set_pos(video_time_, 24, 12);
    video_status_ = make_label(bottom_, f.small, color::kDim, "");
    waiting_ = make_label(root_, f.bold, color::kText, "Opening...");
    lv_obj_center(waiting_);
  }

  void build_page() {
    const Fonts& f = app_.fonts;
    page_ = lv_obj_create(root_);
    lv_obj_remove_style_all(page_);
    lv_obj_set_size(page_, kW, kH);
    lv_obj_set_style_bg_color(page_, lv_color_hex(0x3A1C06), 0);
    lv_obj_set_style_bg_grad_color(page_, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_grad_dir(page_, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(page_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(page_, LV_OBJ_FLAG_SCROLLABLE);
    where_ = make_label(page_, f.small, color::kAccent, "");
    lv_obj_set_pos(where_, 8, 4);
    page_clock_ = make_label(page_, f.small, color::kDim, "");
    lv_obj_align(page_clock_, LV_ALIGN_TOP_RIGHT, -8, 4);
    art_ = std::make_unique<Art>(page_, f, 8, 22, 92);
    title_ = make_label(page_, f.title, color::kText, "");
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_pos(title_, 110, 24);
    lv_obj_set_width(title_, 202);
    sub_ = make_line(page_, f.normal, 0xD0D3D8, 110, 49, 202);
    next_ = make_line(page_, f.small, color::kDim, 110, 70, 202);
    modes_ = make_label(page_, f.icons, color::kAccent, "");
    lv_obj_set_pos(modes_, 110, 94);
    status_ = make_label(page_, f.small, color::kDim, "");
    bar_ = make_bar(page_, 8, 123, 304, 5);
    time_ = make_label(page_, f.small, color::kText, "");
    lv_obj_set_pos(time_, 8, 132);
    hint_ = make_label(page_, f.small, color::kDim, "Space pause  \xC2\xB7  \xE2\x97\x80\xE2\x96\xB6 seek  \xC2\xB7  n next  \xC2\xB7  Tab menu  \xC2\xB7  ? keys");
    lv_obj_set_pos(hint_, 8, 152);
  }

  void update(uint32_t now) {
    last_update_ = now;
    Playback& pb = *app_.playback;
    const player::State& st = pb.state();
    const media::Item& it = pb.current();
    hdmi_ = pb.on_hdmi();
    const bool page = hdmi_ || it.kind == Kind::Audio || (st.loaded && st.started && !st.has_video);
    const std::string title = pb.title();
    const auto set = [](lv_obj_t* l, const std::string& t) {
      if (t != lv_label_get_text(l)) lv_label_set_text(l, t.c_str());  // the same text again would start a moving title over
    };
    char clock[16];
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(clock, sizeof(clock), "%H:%M", &tm);

    if (it.url != shown_) {
      shown_ = it.url;
      ImageRef ref = image_of(it);
      // Reading a picture from a film next to playing it is too much. Its own, when it is known already, costs nothing.
      ref.urgent = it.kind == Kind::Audio || media::known_facts(it.url, store::cache_dir() + "/files").known;
      art_->set(ref, icon_of(it.kind));
    }

    const double length = pb.live() ? 0 : st.duration_s;
    std::string time = media::time_text(st.position_s);
    if (length > 0) time += " / " + media::time_text(length);
    const int permille = length > 0 ? static_cast<int>(std::clamp(st.position_s / length, 0.0, 1.0) * 1000) : 0;
    std::string state = !st.started ? "Opening..." : st.buffering ? "Buffering..." : st.paused ? "Paused" : "";
    if (state.empty()) {
      if (pb.recording()) state = "REC";
      else if (pb.live()) state = "LIVE";
      else if (st.duration_s > 0) {
        // When it is over, at this speed.
        const std::time_t end = t + static_cast<std::time_t>((st.duration_s - st.position_s) / pb.speed());
        localtime_r(&end, &tm);
        char text[24];
        std::strftime(text, sizeof(text), "until %H:%M", &tm);
        state = text;
      }
    }
    if (std::abs(pb.speed() - 1) > 0.005) {
      char s[16];
      std::snprintf(s, sizeof(s), "%.2fx  ", pb.speed());
      state = s + state;
    }

    if (page != page_shown_ || !laid_out_) {
      page_shown_ = page;
      laid_out_ = true;
      show(page_, page);
      show(canvas_, !page);
    }
    if (page) {
      set(where_, hdmi_ ? "PLAYS ON THE HDMI MONITOR" : it.kind == Kind::Stream ? "STREAM" : it.local() && !app_.is_sd(it.url) ? "FROM THE USB DRIVE" : "FROM THE SD CARD");
      set(page_clock_, clock);
      if (title != lv_label_get_text(title_)) {
        // A smaller font before it has to move.
        lv_point_t size;
        lv_text_get_size(&size, title.c_str(), app_.fonts.title, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_set_style_text_font(title_, size.x > 202 ? app_.fonts.bold : app_.fonts.title, 0);
        lv_label_set_text(title_, title.c_str());
      }
      set(sub_, pb.subtitle());
      set(next_, pb.place() + 1 < pb.count() ? "Next: " + pb.at(pb.place() + 1).title : pb.count() > 1 ? "The last of " + std::to_string(pb.count()) : "");
      std::string modes;
      if (st.paused) modes += LV_SYMBOL_PAUSE "  ";
      if (app_.config.shuffle) modes += LV_SYMBOL_SHUFFLE "  ";
      if (app_.config.repeat != store::Repeat::Off) modes += app_.config.repeat == store::Repeat::One ? LV_SYMBOL_LOOP " 1" : LV_SYMBOL_LOOP;
      set(modes_, modes);
      set(time_, time);
      set(status_, state);
      lv_obj_align(status_, LV_ALIGN_TOP_RIGHT, -8, 132);
      lv_bar_set_value(bar_, permille, LV_ANIM_OFF);
      show(bar_, length > 0);
    }
    const bool bars = !page && (st.paused || !st.started || static_cast<int32_t>(bars_until_ - now) > 0);
    if (bars != bars_shown_ || !st.started) pb.lift_subtitles(bars);
    bars_shown_ = bars;
    show(top_, bars);
    show(bottom_, bars);
    show(waiting_, !page && (!st.started || st.buffering));
    if (!page) set(waiting_, st.buffering ? "Buffering..." : it.local() ? "Opening..." : pb.count() > 1 ? "Connecting...\nn: the next one" : "Connecting...");
    if (bars) {
      set(video_title_, title);
      set(clock_, clock);
      set(video_time_, time);
      set(video_icon_, st.paused ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
      set(video_status_, state);
      lv_obj_align(video_status_, LV_ALIGN_TOP_RIGHT, -6, 12);
      lv_bar_set_value(video_bar_, permille, LV_ANIM_OFF);
      show(video_bar_, length > 0);
    }
    if (menu_->is_open() && now - menu_at_ >= 1000) {
      menu_at_ = now;
      menu_->refresh();
    }
  }

  std::vector<uint8_t> frame_;
  lv_obj_t* canvas_ = nullptr;
  lv_obj_t *top_, *bottom_, *video_title_, *clock_, *video_icon_, *video_bar_, *video_time_, *video_status_, *waiting_;
  lv_obj_t *page_, *where_, *page_clock_, *title_, *sub_, *next_, *modes_, *status_, *bar_, *time_, *hint_;
  std::unique_ptr<Art> art_;
  std::unique_ptr<MenuView> menu_;
  bool hdmi_ = false;
  bool closing_ = false;
  bool page_shown_ = false;
  bool laid_out_ = false;
  bool bars_shown_ = true;
  std::string shown_;
  uint32_t last_update_ = 0;
  uint32_t bars_until_ = 0;
  uint32_t menu_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_player_screen(App& app) { return std::make_unique<PlayerScreen>(app); }

}  // namespace zlc::ui
