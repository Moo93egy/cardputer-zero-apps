#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core/text.h"
#include "platform/platform.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Now playing ---

lv_obj_t* NowPlayingScreen::make_button(lv_obj_t* root, int x, int w, const std::string& keycap,
                                        const std::string& text) {
  lv_obj_t* b = lv_obj_create(root);
  make_plain(b);
  lv_obj_set_size(b, w, 28);
  lv_obj_set_pos(b, x, 118);
  lv_obj_set_style_radius(b, 6, 0);
  lv_obj_set_style_bg_color(b, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_t* cap = make_keycap(app_, b, keycap);
  lv_obj_align(cap, LV_ALIGN_LEFT_MID, 4, 0);
  lv_obj_t* l = make_label(b, app_.fonts().bold, color::kText, text);
  lv_obj_align(l, LV_ALIGN_RIGHT_MID, -6, 0);
  return b;
}

void NowPlayingScreen::build(lv_obj_t* root) {
  const bool abs = app_.now().item.source == PlayItem::Source::Abs;
  accent_ = abs ? color::kAccent2 : color::kAccent;
  header_ = std::make_unique<Header>(app_, root, "Now playing", accent_);

  const std::string& sub = app_.now().item.subtitle;
  tile_ = make_tile(app_, root, sub.empty() ? app_.now().item.title : sub, 52, app_.fonts().title);
  lv_obj_set_pos(tile_, 10, kHeaderH + 6);
  lv_obj_set_size(tile_, 54, 54);

  constexpr int kTextX = 72;
  // Up to two lines of title, then the show or author and the chapter.
  title_ = make_label(root, app_.fonts().bold, color::kText, "");
  lv_obj_set_size(title_, kScreenW - kTextX - 8, 34);
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(title_, kTextX, kHeaderH + 4);

  subtitle_ = make_label(root, app_.fonts().small, color::kDim, "");
  lv_obj_set_width(subtitle_, kScreenW - kTextX - 8);
  lv_label_set_long_mode(subtitle_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(subtitle_, kTextX, kHeaderH + 38);

  chapter_ = make_label(root, app_.fonts().small, accent_, "");
  lv_obj_set_width(chapter_, kScreenW - kTextX - 8);
  lv_label_set_long_mode(chapter_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(chapter_, kTextX, kHeaderH + 52);

  bar_ = lv_bar_create(root);
  lv_obj_set_size(bar_, kScreenW - 20, 6);
  lv_obj_set_pos(bar_, 10, kHeaderH + 68);
  lv_bar_set_range(bar_, 0, 1000);
  lv_obj_set_style_radius(bar_, 3, 0);
  lv_obj_set_style_radius(bar_, 3, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(bar_, rgb(color::kTrack), 0);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(bar_, rgb(accent_), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);

  elapsed_ = make_label(root, app_.fonts().small, color::kText, "0:00");
  lv_obj_set_pos(elapsed_, 10, kHeaderH + 77);
  remaining_ = make_label(root, app_.fonts().small, color::kText, "");
  lv_obj_set_width(remaining_, 100);
  lv_obj_set_style_text_align(remaining_, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(remaining_, kScreenW - 110, kHeaderH + 77);

  // Controls, each with the key that works it.
  const Settings& set = app_.state().settings();
  buttons_[kBack] = make_button(root, 8, 62, "Z", LV_SYMBOL_PREV " " + std::to_string(set.skip_back));
  buttons_[kPrevChapter] = make_button(root, 74, 44, "B", LV_SYMBOL_LEFT);
  buttons_[kPlay] = make_button(root, 122, 76, "Spc", LV_SYMBOL_PLAY);
  buttons_[kNextChapter] = make_button(root, 202, 44, "N", LV_SYMBOL_RIGHT);
  buttons_[kForward] = make_button(root, 250, 62, "C", std::to_string(set.skip_forward) + " " LV_SYMBOL_NEXT);
  lv_obj_set_style_bg_color(buttons_[kPlay], rgb(accent_), 0);
  play_icon_ = lv_obj_get_child(buttons_[kPlay], 1);
  lv_obj_set_style_text_font(play_icon_, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(play_icon_, rgb(color::kBg), 0);
  lv_obj_align(play_icon_, LV_ALIGN_RIGHT_MID, -14, 0);

  footer_ = make_footer(app_, root, "");

  help_ = lv_obj_create(root);
  make_plain(help_);
  lv_obj_set_size(help_, kScreenW, kScreenH - kHeaderH);
  lv_obj_set_pos(help_, 0, kHeaderH);
  lv_obj_set_style_bg_color(help_, rgb(color::kBg), 0);
  lv_obj_set_style_bg_opa(help_, LV_OPA_COVER, 0);
  const std::string keys = "Space, Enter\nZ / C\nF / X\nB / N\nK\nP / T\nO\nEsc";
  const std::string what = "Play or pause\nBack " + std::to_string(set.skip_back) + " s / forward " +
                           std::to_string(set.skip_forward) + " s\nVolume up / down\nPrevious / next chapter\n"
                           "Chapter list\nSpeed / sleep timer\nStop\nBack (keeps playing)";
  lv_obj_t* k = make_label(help_, app_.fonts().small, accent_, keys);
  lv_obj_set_pos(k, 10, 5);
  lv_obj_t* w = make_label(help_, app_.fonts().small, color::kText, what);
  lv_obj_set_pos(w, 92, 5);
  lv_obj_add_flag(help_, LV_OBJ_FLAG_HIDDEN);
  tick();
}

void NowPlayingScreen::flash(int button) {
  if (button < 0 || button >= kButtonCount) return;
  flash_until_[button] = platform::tick_ms() + 160;
  if (button != kPlay) lv_obj_set_style_bg_color(buttons_[button], rgb(color::kSelected), 0);
  lv_obj_set_style_border_width(buttons_[button], 1, 0);
  lv_obj_set_style_border_color(buttons_[button], rgb(accent_), 0);
}

void NowPlayingScreen::tick() {
  header_->tick();
  const NowPlaying& now = app_.now();
  const PlayerStatus st = app_.player().status();
  if (now.item.title != last_title_) {
    last_title_ = now.item.title;
    lv_label_set_text(title_, now.item.title.empty() ? "Nothing playing" : now.item.title.c_str());
    lv_label_set_text(subtitle_, now.item.subtitle.c_str());
    // Keep the show and chapter right under the title, whether it takes one line or two.
    lv_point_t size;
    lv_text_get_size(&size, lv_label_get_text(title_), app_.fonts().bold, 0, 0, kScreenW - 80,
                     LV_TEXT_FLAG_NONE);
    const int line_h = lv_font_get_line_height(app_.fonts().bold);
    const int title_h = size.y > line_h + line_h / 2 ? 34 : line_h;
    lv_obj_set_y(subtitle_, kHeaderH + 6 + title_h);
    lv_obj_set_y(chapter_, kHeaderH + 20 + title_h);
    set_tile(tile_, now.item.subtitle.empty() ? now.item.title : now.item.subtitle);
  }

  const int ch = app_.current_chapter();
  std::string line;
  if (st.buffering && now.active) {
    line = "Buffering...";
  } else if (ch >= 0) {
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s  (%d/%zu)", now.chapters[ch].title.c_str(), ch + 1, now.chapters.size());
    line = buf;
  }
  lv_label_set_text(chapter_, line.c_str());

  // Chapter buttons only matter when there are chapters.
  const bool has_chapters = !now.chapters.empty();
  if (has_chapters != last_chapters_) {
    last_chapters_ = has_chapters;
    for (int b : {kPrevChapter, kNextChapter}) lv_obj_set_style_opa(buttons_[b], has_chapters ? LV_OPA_COVER : LV_OPA_40, 0);
  }

  std::string icon = LV_SYMBOL_PLAY;
  if (now.active && st.loaded) icon = st.buffering ? LV_SYMBOL_REFRESH : (st.paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
  if (icon != last_icon_) {
    last_icon_ = icon;
    lv_label_set_text(play_icon_, icon.c_str());
  }

  const uint32_t t = platform::tick_ms();
  for (int b = 0; b < kButtonCount; ++b) {
    if (flash_until_[b] && t > flash_until_[b]) {
      flash_until_[b] = 0;
      if (b != kPlay) lv_obj_set_style_bg_color(buttons_[b], rgb(color::kSurface), 0);
      lv_obj_set_style_border_width(buttons_[b], 0, 0);
    }
  }

  char speed[24];
  std::snprintf(speed, sizeof speed, "%.2gx", st.speed);
  const std::string sl = app_.sleep_label();
  const std::string footer = std::string("P Speed ") + speed + "|T Sleep " + (sl.empty() ? "off" : sl) + "|F/X Vol " +
                             std::to_string(app_.state().settings().volume) + "%|H Help";
  if (footer != last_footer_) {
    last_footer_ = footer;
    set_footer(app_, footer_, footer);
  }

  const double dur = st.duration > 0 ? st.duration : now.item.duration;
  lv_label_set_text(elapsed_, format_clock(st.position).c_str());
  if (dur > 0) {
    lv_bar_set_value(bar_, static_cast<int32_t>(1000.0 * std::clamp(st.position / dur, 0.0, 1.0)), LV_ANIM_OFF);
    const double left = std::max(0.0, dur - st.position) / std::max(0.1, st.speed);
    lv_label_set_text(remaining_, ("-" + format_clock(left)).c_str());
  } else {
    lv_bar_set_value(bar_, 0, LV_ANIM_OFF);
    lv_label_set_text(remaining_, "");
  }
}

bool NowPlayingScreen::key(const ui::KeyEvent& e) {
  if (!lv_obj_has_flag(help_, LV_OBJ_FLAG_HIDDEN)) {
    lv_obj_add_flag(help_, LV_OBJ_FLAG_HIDDEN);
    return true;
  }
  const NowPlaying& now = app_.now();
  const char c = e.key == ui::Key::Char ? static_cast<char>(std::tolower(static_cast<unsigned char>(e.ch))) : 0;
  if (e.key == ui::Key::Enter || c == ' ' || c == 'q') {
    flash(kPlay);
    if (now.active) {
      app_.player().toggle_pause();
    } else {
      app_.resume_last();
    }
    return true;
  }
  if (e.key == ui::Key::Left || c == 'w') {
    flash(kBack);
    app_.skip(-app_.state().settings().skip_back);
    return true;
  }
  if (e.key == ui::Key::Right || c == 'e') {
    flash(kForward);
    app_.skip(app_.state().settings().skip_forward);
    return true;
  }
  if (e.key == ui::Key::Up || c == 'd') {
    app_.change_volume(5);
    return true;
  }
  if (e.key == ui::Key::Down || c == 's') {
    app_.change_volume(-5);
    return true;
  }
  if (c == 'p') {
    app_.cycle_speed();
    return true;
  }
  if (c == 't') {
    app_.cycle_sleep();
    return true;
  }
  if (c == 'h') {
    lv_obj_remove_flag(help_, LV_OBJ_FLAG_HIDDEN);
    return true;
  }
  if (c == 'o') {
    app_.stop_playback();
    app_.toast("Stopped");
    return true;
  }
  if (c == 'k') {
    if (now.chapters.empty()) {
      app_.toast("No chapters");
    } else {
      app_.push(std::make_unique<ChaptersScreen>(app_));
    }
    return true;
  }
  if ((c == 'n' || c == 'b') && now.chapters.empty()) {
    app_.toast("No chapters");
    return true;
  }
  if ((c == 'n' || c == 'b') && !now.chapters.empty()) {
    flash(c == 'n' ? kNextChapter : kPrevChapter);
    const int ch = app_.current_chapter();
    const double pos = app_.player().status().position;
    int target = ch;
    if (c == 'n') {
      target = ch + 1;
    } else if (pos - now.chapters[ch].start < 3) {
      target = ch - 1;
    }
    target = std::clamp(target, 0, static_cast<int>(now.chapters.size()) - 1);
    app_.player().seek(now.chapters[target].start);
    return true;
  }
  return false;
}

// --- Chapters ---

void ChaptersScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Chapters", color::kAccent2);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH, color::kAccent2);
  make_footer(app_, root, "Enter Jump|Esc Back");
  std::vector<Row> rows;
  for (const auto& ch : app_.now().chapters) {
    rows.push_back(Row{ch.title.empty() ? "Chapter" : ch.title, "", format_clock(ch.start)});
  }
  list_->set_rows(rows, std::max(0, app_.current_chapter()));
}

bool ChaptersScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
  if (e.key == ui::Key::Enter) {
    const int i = list_->selected();
    const auto& chapters = app_.now().chapters;
    if (i >= 0 && i < static_cast<int>(chapters.size())) app_.player().seek(chapters[i].start);
    app_.pop();
    return true;
  }
  return false;
}

}  // namespace podshelf::app
