#include <algorithm>
#include <cstdio>

#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Now playing ---

void NowPlayingScreen::build(lv_obj_t* root) {
  const bool abs = app_.now().item.source == PlayItem::Source::Abs;
  const uint32_t accent = abs ? color::kAccent2 : color::kAccent;
  header_ = std::make_unique<Header>(app_, root, "Now playing", accent);

  title_ = make_label(root, app_.fonts().title, color::kText, "");
  lv_obj_set_width(title_, kScreenW - 20);
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
  lv_obj_set_pos(title_, 10, kHeaderH + 6);

  subtitle_ = make_label(root, app_.fonts().normal, color::kDim, "");
  lv_obj_set_width(subtitle_, kScreenW - 20);
  lv_label_set_long_mode(subtitle_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(subtitle_, 10, kHeaderH + 30);

  chapter_ = make_label(root, app_.fonts().small, accent, "");
  lv_obj_set_width(chapter_, kScreenW - 20);
  lv_label_set_long_mode(chapter_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(chapter_, 10, kHeaderH + 48);

  state_icon_ = make_label(root, &lv_font_montserrat_16, accent, LV_SYMBOL_PLAY);
  lv_obj_set_pos(state_icon_, 10, kHeaderH + 68);

  info_ = make_label(root, app_.fonts().small, color::kDim, "");
  lv_obj_set_width(info_, 240);
  lv_obj_set_style_text_align(info_, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(info_, kScreenW - 250, kHeaderH + 70);

  bar_ = lv_bar_create(root);
  lv_obj_set_size(bar_, kScreenW - 20, 6);
  lv_obj_set_pos(bar_, 10, kHeaderH + 92);
  lv_bar_set_range(bar_, 0, 1000);
  lv_obj_set_style_radius(bar_, 3, 0);
  lv_obj_set_style_radius(bar_, 3, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(bar_, rgb(0x2E3644), 0);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(bar_, rgb(accent), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);

  elapsed_ = make_label(root, app_.fonts().small, color::kText, "0:00");
  lv_obj_set_pos(elapsed_, 10, kHeaderH + 101);
  remaining_ = make_label(root, app_.fonts().small, color::kText, "");
  lv_obj_set_width(remaining_, 100);
  lv_obj_set_style_text_align(remaining_, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(remaining_, kScreenW - 110, kHeaderH + 101);

  make_footer(app_, root, "Space Pause  Z/C Skip  P Speed  T Sleep  H Help");

  help_ = lv_obj_create(root);
  make_plain(help_);
  lv_obj_set_size(help_, kScreenW, kScreenH - kHeaderH);
  lv_obj_set_pos(help_, 0, kHeaderH);
  lv_obj_set_style_bg_color(help_, rgb(color::kBg), 0);
  lv_obj_set_style_bg_opa(help_, LV_OPA_COVER, 0);
  const Settings& set = app_.state().settings();
  const std::string keys = "Space, Enter\nZ / C\nF / X\nB / N\nK\nP / T\nO\nEsc";
  const std::string what = "Play or pause\nBack " + std::to_string(set.skip_back) + " s / forward " +
                           std::to_string(set.skip_forward) + " s\nVolume up / down\nPrevious / next chapter\n"
                           "Chapter list\nSpeed / sleep timer\nStop\nBack (keeps playing)";
  lv_obj_t* k = make_label(help_, app_.fonts().small, accent, keys);
  lv_obj_set_pos(k, 10, 5);
  lv_obj_t* w = make_label(help_, app_.fonts().small, color::kText, what);
  lv_obj_set_pos(w, 92, 5);
  lv_obj_add_flag(help_, LV_OBJ_FLAG_HIDDEN);
  tick();
}

void NowPlayingScreen::tick() {
  header_->tick();
  const NowPlaying& now = app_.now();
  const PlayerStatus st = app_.player().status();
  if (now.item.title != last_title_) {
    last_title_ = now.item.title;
    lv_label_set_text(title_, now.item.title.empty() ? "Nothing playing" : now.item.title.c_str());
    lv_label_set_text(subtitle_, now.item.subtitle.c_str());
  }
  const int ch = app_.current_chapter();
  if (ch >= 0) {
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s  (%d/%zu)", now.chapters[ch].title.c_str(), ch + 1, now.chapters.size());
    lv_label_set_text(chapter_, buf);
  } else {
    lv_label_set_text(chapter_, "");
  }

  const char* icon = LV_SYMBOL_STOP;
  if (now.active && st.loaded) icon = st.buffering ? LV_SYMBOL_REFRESH : (st.paused ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
  lv_label_set_text(state_icon_, icon);

  std::string info;
  char speed[24];
  std::snprintf(speed, sizeof speed, "%.2gx", st.speed);
  info = speed;
  if (st.buffering && now.active) info = "Buffering...   " + info;
  if (const std::string sl = app_.sleep_label(); !sl.empty()) info += "   Sleep " + sl;
  lv_label_set_text(info_, info.c_str());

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
    if (now.active) {
      app_.player().toggle_pause();
    } else {
      app_.resume_last();
    }
    return true;
  }
  if (e.key == ui::Key::Left || c == 'w') {
    app_.skip(-app_.state().settings().skip_back);
    return true;
  }
  if (e.key == ui::Key::Right || c == 'e') {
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
  if ((c == 'n' || c == 'b') && !now.chapters.empty()) {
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
  make_footer(app_, root, "Enter Jump   Esc Back");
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
