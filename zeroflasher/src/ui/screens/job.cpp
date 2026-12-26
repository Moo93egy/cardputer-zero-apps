// A running job: what it does, how far it is, and how it ended.
#include <cstdio>

#include "platform/platform.h"
#include "ui/form.h"

namespace zeroflasher::ui {

namespace {

std::string clock_text(int64_t s) {
  char b[24];
  snprintf(b, sizeof b, "%d:%02d", static_cast<int>(s / 60), static_cast<int>(s % 60));
  return b;
}

class JobScreen : public Screen {
 public:
  JobScreen(App& app, const std::string& title, std::function<std::string(esp::Progress&)> work, std::function<void(bool)> done, bool show_result)
      : Screen(app), header_(root_, app.fonts, title), done_(std::move(done)), show_result_(show_result), progress_(std::make_shared<esp::Progress>()) {
    text_ = label(app.fonts.bold, color::kText, 30, 40);
    percent_ = label(app.fonts.huge, color::kAccent, 68, 38);
    bar_ = lv_bar_create(root_);
    lv_obj_remove_style_all(bar_);
    lv_obj_set_size(bar_, 300, 12);
    lv_obj_set_pos(bar_, 10, 110);
    lv_obj_set_style_radius(bar_, 6, LV_PART_MAIN);
    lv_obj_set_style_radius(bar_, 6, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar_, lv_color_hex(color::kPanel), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar_, lv_color_hex(color::kAccent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_bar_set_range(bar_, 0, 1000);
    detail_ = label(app.fonts.small, color::kDim, 128, 16);
    keys_ = label(app.fonts.small, color::kDim, platform::kScreenH - 16, 16);
    lv_label_set_text(keys_, "Esc: stop");
    app.job = progress_;
    started_ = esp::now_ms();
    auto p = progress_;
    app.io->run(alive_, [work = std::move(work), p] { return work(*p); }, [this](std::string e) { finish(e); });
  }

  void finish(const std::string& e) {
    app_.job.reset();
    finished_ = true;
    ok_ = e.empty();
    if (progress_->cancel || (ok_ && !show_result_)) {
      if (!ok_ && progress_->writing) app_.error("Stopped. Write again before you use the board.");
      return leave();
    }
    const int seconds = static_cast<int>((esp::now_ms() - started_) / 1000);
    lv_obj_add_flag(bar_, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(percent_, ok_ ? "Done" : "");
    lv_obj_set_style_text_color(percent_, lv_color_hex(color::kGood), 0);
    lv_label_set_text(detail_, ok_ ? ("Written and checked in " + clock_text(seconds)).c_str() : "");
    if (ok_ && !result.empty()) lv_label_set_text(detail_, result.c_str());
    if (ok_) {
      lv_label_set_text(text_, "");
    } else {
      lv_obj_set_height(text_, 110);
      lv_obj_set_style_text_color(text_, lv_color_hex(color::kBad), 0);
      lv_label_set_text(text_, (e + (progress_->writing ? "\n\nThe flash is incomplete. The board isn't broken: write again." : "")).c_str());
    }
    lv_label_set_text(keys_, "Enter: continue");
  }

  void leave() {
    app_.nav->remove(this);
    if (done_) done_(ok_);
  }

  void tick(uint32_t now) override {
    if (finished_ || now - last_ < 100) return;
    last_ = now;
    const uint64_t done = progress_->done, total = progress_->total;
    lv_label_set_text(text_, progress_->cancel ? "Stopping..." : progress_->text().c_str());
    if (total == 0) {
      lv_label_set_text(percent_, "");
      lv_label_set_text(detail_, "");
      // No measure of progress: a block moves along the bar.
      const int at = static_cast<int>(now / 2 % 1300);
      lv_bar_set_mode(bar_, LV_BAR_MODE_RANGE);
      lv_bar_set_start_value(bar_, std::max(0, at - 300), LV_ANIM_OFF);
      lv_bar_set_value(bar_, std::min(1000, at), LV_ANIM_OFF);
      return;
    }
    lv_bar_set_mode(bar_, LV_BAR_MODE_NORMAL);
    lv_bar_set_value(bar_, static_cast<int32_t>(done * 1000 / total), LV_ANIM_OFF);
    char b[16];
    snprintf(b, sizeof b, "%d%%", static_cast<int>(done * 100 / total));
    lv_label_set_text(percent_, b);
    std::string d = esp::size_text(done) + " of " + esp::size_text(total);
    const int64_t ms = esp::now_ms() - progress_->step_started();
    if (ms > 1500 && done > 0) {
      const uint64_t rate = done * 1000 / static_cast<uint64_t>(ms);
      if (rate) d += "   " + std::to_string(rate / 1024) + " KB/s   " + clock_text(static_cast<int64_t>((total - done) / rate)) + " left";
    }
    lv_label_set_text(detail_, d.c_str());
  }

  bool on_key(const KeyEvent& k) override {
    if (finished_) {
      if (k.key == Key::Enter || k.key == Key::Esc) leave();
      return true;
    }
    if (k.key == Key::Esc && !progress_->cancel) {
      auto p = progress_;
      if (!p->writing) p->cancel = true;
      else
        app_.confirm("Stop writing?", "The board won't work until you write it again. It isn't damaged by stopping.", [p] { p->cancel = true; }, true);
    }
    return true;
  }

  std::string result;  // shown instead of the standard sentence

 private:
  lv_obj_t* label(const lv_font_t* font, uint32_t c, int y, int h) {
    lv_obj_t* l = make_label(root_, font, c, "");
    lv_obj_set_size(l, 300, h);
    lv_obj_set_pos(l, 10, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
  }

  Header header_;
  std::function<void(bool)> done_;
  bool show_result_, finished_ = false, ok_ = false;
  std::shared_ptr<esp::Progress> progress_;
  lv_obj_t *text_, *percent_, *bar_, *detail_, *keys_;
  int64_t started_ = 0;
  uint32_t last_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_job_screen(App& app, const std::string& title, std::function<std::string(esp::Progress&)> work,
                                        std::function<void(bool)> done, bool show_result, const std::string& result) {
  auto s = std::make_unique<JobScreen>(app, title, std::move(work), std::move(done), show_result);
  s->result = result;
  return s;
}

}  // namespace zeroflasher::ui
