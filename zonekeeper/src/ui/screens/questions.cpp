// What the machines ask, newest first.
#include <algorithm>
#include <ctime>
#include <deque>

#include "ui/app.h"

namespace zonekeeper::ui {
namespace {
using nlohmann::json;

struct How {
  uint32_t color;
  const char* text;
};
How how(const std::string& h) {
  if (h == "local") return {color::kGood, "from your zones"};
  if (h == "cache") return {color::kStopped, "from memory"};
  if (h == "upstream") return {color::kInfo, "asked the server for the internet"};
  if (h == "not_found") return {color::kWarn, "there is no such name"};
  if (h == "refused") return {color::kBad, "this machine may not ask for it"};
  return {color::kBad, "no server answered"};
}

class QuestionsScreen : public Screen {
 public:
  QuestionsScreen(App& app, std::string ip, const std::string& who)
      : Screen(app), ip_(std::move(ip)), header_(root_, app.fonts, who.empty() ? "Questions" : "Questions of " + who), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    lv_obj_t* foot = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot, 6, 155);
    lv_label_set_recolor(foot, true);
    lv_label_set_text(foot, "#3FB950 own#   #4C9AFF internet#   #8B95A3 memory#   #F0A030 no such name#   #E5534B failed#");
  }
  void on_show() override {
    list_.set_empty_text(app_.config.value("keep_questions", true) ? "Nobody has asked yet." : "The list is switched off in the settings.");
    refresh();
  }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i >= items_.size()) return true;
      const json& q = items_[i];
      const auto t = static_cast<std::time_t>(q.value("time", int64_t{0}));
      std::tm tm{};
      localtime_r(&t, &tm);
      char when[32];
      std::strftime(when, sizeof(when), "%H:%M:%S", &tm);
      app_.show_text("Question", q.value("name", "") + "\n\nType: " + q.value("type", "") + "\nAnswer: " + q.value("answer", "") + "\n  " + std::string(how(q.value("how", "")).text) +
                                     "\nFrom: " + q.value("who", "") + "\n  " + q.value("from", "") + "\nAt: " + when);
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.ask(alive_, {{"do", "questions"}, {"after", newest_}}, [this](json r) {
      loading_ = false;
      if (!r.value("ok", false)) {
        list_.set_empty_text(r.value("error", ""));
        return;
      }
      int fresh = 0;
      for (auto& q : r["questions"]) {
        newest_ = q.value("id", newest_);
        if (!ip_.empty() && q.value("from", "") != ip_) continue;
        items_.push_front(std::move(q));
        ++fresh;
      }
      if (!fresh) return;
      while (items_.size() > 400) items_.pop_back();
      std::vector<ListView::Row> rows;
      for (const auto& q : items_) {
        std::string right = ip_.empty() ? q.value("who", "") : q.value("answer", "");
        if (right.size() > 20) right = right.substr(0, 18) + "...";
        const std::string type = q.value("type", "");
        rows.push_back({q.value("name", "") + (type == "A" ? "" : "  " + type), right, false, how(q.value("how", "")).color, 0});
      }
      // The list grows at the top. A row the person chose stays chosen.
      const int selected = list_.selected();
      list_.set_rows(std::move(rows), true);
      if (selected > 0) list_.select(selected + fresh);
    });
  }

  std::string ip_;
  Header header_;
  ListView list_;
  std::deque<json> items_;
  int64_t newest_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_questions_screen(App& app, const std::string& ip, const std::string& who) { return std::make_unique<QuestionsScreen>(app, ip, who); }

}  // namespace zonekeeper::ui
