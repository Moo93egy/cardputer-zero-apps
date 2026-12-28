// A running job: what it does, how far it is, and how it ended.
#include <cstdio>

#include "platform/platform.h"
#include "ui/form.h"

namespace esp32flasher::ui {

namespace {

std::string clock_text(int64_t s) {
  char b[24];
  snprintf(b, sizeof b, "%d:%02d", static_cast<int>(s / 60), static_cast<int>(s % 60));
  return b;
}

class JobScreen : public Screen {
 public:
  JobScreen(App& app, const std::string& title, std::function<std::string(esp::Progress&)> work, std::function<void(bool)> done, bool show_result)
      : Screen(app), header_(root_, app.fonts, title), keys_(root_, app.fonts), done_(std::move(done)), show_result_(show_result), progress_(std::make_shared<esp::Progress>()) {
    if (title == "Writing" || title == "Restoring") header_.set_step(3);
    ring_ = lv_arc_create(root_);
    lv_obj_remove_style_all(ring_);
    lv_obj_set_size(ring_, 104, 104);
    lv_obj_set_pos(ring_, 8, 34);
    lv_arc_set_rotation(ring_, 270);
    lv_arc_set_bg_angles(ring_, 0, 360);
    for (const auto part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
      lv_obj_set_style_arc_width(ring_, 9, part);
      lv_obj_set_style_arc_opa(ring_, LV_OPA_COVER, part);
      lv_obj_set_style_arc_rounded(ring_, true, part);
    }
    lv_obj_set_style_arc_color(ring_, lv_color_hex(0x262B35), LV_PART_MAIN);
    ring_color(color::kAccent);
    percent_ = make_label(ring_, app.fonts.title, color::kText, "");
    lv_obj_center(percent_);
    icon_ = make_label(ring_, app.fonts.icon_huge, color::kAccent, "");
    lv_obj_center(icon_);
    action_ = label(app.fonts.title, color::kText, 40, 22);
    text_ = label(app.fonts.normal, color::kText, 64, 18);
    detail_ = label(app.fonts.small, color::kDim, 88, 48);
    keys_.set({{"Esc", "stop"}});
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
    lv_arc_set_angles(ring_, 0, 360);
    lv_label_set_text(percent_, "");
    ring_color(ok_ ? color::kGood : color::kBad);
    lv_label_set_text(icon_, ok_ ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(icon_, lv_color_hex(ok_ ? color::kGood : color::kBad), 0);
    lv_obj_set_style_text_font(action_, app_.fonts.title, 0);
    lv_obj_set_height(action_, 22);
    lv_label_set_text(action_, ok_ ? "Done" : "It didn't work");
    lv_obj_set_style_text_color(action_, lv_color_hex(ok_ ? color::kGood : color::kBad), 0);
    if (ok_) {
      lv_label_set_text(text_, result.empty() ? "Written and checked" : "");
      lv_label_set_text(detail_, result.empty() ? ("The flash is the same as the file.\nIt took " + clock_text(seconds) + ".").c_str() : result.c_str());
      if (!result.empty()) lv_obj_set_pos(detail_, 124, 66), lv_obj_set_height(detail_, 80);
    } else {
      lv_label_set_text(text_, "");
      lv_obj_set_pos(action_, 124, 25);
      lv_obj_set_pos(detail_, 124, 48);
      lv_obj_set_height(detail_, 102);
      lv_obj_set_style_text_color(detail_, lv_color_hex(color::kText), 0);
      lv_label_set_text(detail_, (e + (progress_->writing ? "\n\nThe flash is incomplete. The board isn't broken: write again." : "")).c_str());
    }
    keys_.set({{"Enter", "continue"}});
  }

  void leave() {
    app_.nav->remove(this);
    if (done_) done_(ok_);
  }

  void tick(uint32_t now) override {
    if (finished_ || now - last_ < 100) return;
    last_ = now;
    // "Writing firmware.bin (4/4)": the action, the file, and which one it is.
    std::string t = progress_->text(), which;
    if (const size_t p = t.rfind(" ("); p != std::string::npos && t.back() == ')') which = t.substr(p + 2, t.size() - p - 3), t.resize(p);
    std::string action = t, file;
    if (!which.empty() || t.rfind("Preparing ", 0) == 0 || (t.rfind("Writing ", 0) == 0) || t.rfind("Checking ", 0) == 0)
      if (const size_t p = t.find(' '); p != std::string::npos) action = t.substr(0, p), file = t.substr(p + 1);
    const bool one_line = !file.empty();
    lv_obj_set_style_text_font(action_, one_line ? app_.fonts.title : app_.fonts.bold, 0);
    lv_obj_set_height(action_, one_line ? 22 : 40);
    lv_obj_set_y(detail_, one_line ? 88 : 64);
    lv_label_set_text(action_, progress_->cancel ? "Stopping" : action.c_str());
    lv_label_set_text(text_, file.c_str());
    if (const size_t p = which.find('/'); p != std::string::npos) which = "File " + which.substr(0, p) + " of " + which.substr(p + 1) + "\n";

    const uint64_t overall = progress_->overall, step_total = progress_->total;
    const uint64_t total = overall ? overall : step_total, done = progress_->done + (overall ? progress_->before.load() : 0);
    if (total == 0) {
      // No measure of progress: a piece of the ring turns.
      const int at = static_cast<int>(now / 4 % 360);
      lv_arc_set_angles(ring_, at, (at + 80) % 360);
      lv_label_set_text(percent_, "");
      lv_label_set_text(icon_, LV_SYMBOL_USB);
      lv_label_set_text(detail_, "");
      return;
    }
    lv_label_set_text(icon_, "");
    lv_arc_set_angles(ring_, 0, static_cast<int32_t>(std::min(done, total) * 360 / total));
    char b[16];
    snprintf(b, sizeof b, "%d%%", static_cast<int>(std::min(done, total) * 100 / total));
    lv_label_set_text(percent_, b);
    std::string d = which + esp::size_text(done) + " of " + esp::size_text(total);
    const int64_t ms = esp::now_ms() - progress_->step_started();
    if (step_total && ms > 1500 && progress_->done > 0) {
      const uint64_t rate = progress_->done * 1000 / static_cast<uint64_t>(ms);
      if (rate) d += "\n" + std::to_string(rate / 1024) + " KB/s, " + clock_text(static_cast<int64_t>((total - done) / rate)) + " left";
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
    lv_obj_set_size(l, 190, h);
    lv_obj_set_pos(l, 124, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    return l;
  }
  void ring_color(uint32_t c) { lv_obj_set_style_arc_color(ring_, lv_color_hex(c), LV_PART_INDICATOR); }

  Header header_;
  KeyBar keys_;
  std::function<void(bool)> done_;
  bool show_result_, finished_ = false, ok_ = false;
  std::shared_ptr<esp::Progress> progress_;
  lv_obj_t *ring_, *percent_, *icon_, *action_, *text_, *detail_;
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

}  // namespace esp32flasher::ui
