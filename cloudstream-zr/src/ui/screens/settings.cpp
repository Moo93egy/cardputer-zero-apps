// Settings.
#include <algorithm>

#include "ui/tabs.h"

namespace cszr::ui {
namespace {

class SettingsScreen : public TabScreen {
 public:
  explicit SettingsScreen(App& app) : TabScreen(app, Tab::Settings), list_(root_, app.fonts, 2, 21, 316, 149) { rebuild(); }

  void on_show() override { rebuild(); }

  void tick(uint32_t now) override {
    TabScreen::tick(now);
    if (now - checked_ > 2000) {
      checked_ = now;
      if (app_.monitor_connected() != monitor_) rebuild();
    }
  }

 protected:
  void on_focus(bool page) override { list_.set_focused(page); }

  bool page_key(const KeyEvent& k) override {
    if (k.key == Key::Up && list_.selected() == 0) return false;
    const bool cycle = k.key == Key::Left || k.key == Key::Right;
    if (!(k.key == Key::Enter || cycle)) return list_.handle_key(k);
    const int dir = k.key == Key::Left ? -1 : 1;
    auto& c = app_.config;
    switch (rows_[static_cast<size_t>(list_.selected())]) {
      case Row::Source:
        if (!cycle) app_.nav->push(make_sources_screen(app_));
        return true;
      case Row::Quality: {
        static const int sizes[] = {0, 360, 480, 720, 1080};
        int at = 0;
        for (int i = 0; i < 5; ++i) if (sizes[i] == c.quality) at = i;
        c.quality = sizes[(at + 5 + dir) % 5];
        break;
      }
      case Row::Subtitles: {
        const auto& all = media::languages();
        const int n = static_cast<int>(all.size()) + 1;
        int at = 0;
        for (int i = 1; i < n; ++i) if (c.subtitles == all[static_cast<size_t>(i - 1)].code) at = i;
        at = (at + n + dir) % n;
        c.subtitles = at == 0 ? "" : all[static_cast<size_t>(at - 1)].code;
        break;
      }
      case Row::Output: {
        static const store::Output order[] = {store::Output::Auto, store::Output::Lcd, store::Output::Hdmi};
        int at = 0;
        for (int j = 0; j < 3; ++j) if (order[j] == c.output) at = j;
        c.output = order[(at + 3 + dir) % 3];
        break;
      }
      case Row::HdmiSound: c.hdmi_sound_on_monitor = !c.hdmi_sound_on_monitor; break;
      case Row::Autoplay: c.autoplay_next = !c.autoplay_next; break;
      case Row::Buffer: c.buffer = static_cast<store::Buffer>((static_cast<int>(c.buffer) + 3 + dir) % 3); break;
      case Row::Hwdec: c.processor_only = !c.processor_only; break;
      case Row::Clock: c.clock_24h = !c.clock_24h; break;
      case Row::ClearHistory:
        if (cycle) return true;
        if (clear_at_ != 0 && app_.now - clear_at_ < 3000) {
          clear_at_ = 0;
          app_.library->clear_history();
          app_.toast->show("History cleared", Toast::Kind::Info);
        } else {
          clear_at_ = app_.now;
          app_.toast->show("Press Enter again to clear the history", Toast::Kind::Warning, 2500);
        }
        return true;
      case Row::About:
        if (!cycle)
          app_.nav->push(make_text_screen(
              app_, "About CloudStream ZR " CSZR_VERSION,
              "A player for films and series from sources you choose. It works with the repositories of the CloudStream app.\n\n"
              "Unofficial: not made, endorsed by or affiliated with the CloudStream project.\n\n"
              "Built in: films in the public domain from the Internet Archive. Everything else comes from extensions you add yourself.\n\n"
              "The part that runs extensions uses CloudStream's library (GPL-3.0). Source code: github.com/Moo93egy/cardputer-zero-apps\n\n"
              "Logs: " + app_.dir));
        return true;
      default: return true;
    }
    app_.save();
    rebuild();
    return true;
  }

 private:
  enum class Row { Source, Quality, Subtitles, Output, HdmiSound, Monitor, Autoplay, Buffer, Hwdec, Clock, Extensions, ClearHistory, About };

  void rebuild() {
    const auto& c = app_.config;
    static const char* const buffer[] = {"Small (starts fast)", "Normal", "Large (fewer stalls)"};
    monitor_ = app_.monitor_connected();
    player::HdmiConnector hc;
    std::string monitor = monitor_ ? "Connected" : "Not connected";
    if (player::find_connected_hdmi(hc) && !hc.best_mode.empty()) monitor += " (" + hc.best_mode + ")";
    const char* out = c.output == store::Output::Auto ? "Auto (HDMI if plugged in)" : c.output == store::Output::Hdmi ? "HDMI monitor" : "Cardputer screen";
    std::string language = "Off";
    for (const auto& l : media::languages()) if (c.subtitles == l.code) language = l.name;
    const std::string missing = app_.demo ? "" : ext::Host::missing();
    const auto pick = [](const std::string& s) { return "\xE2\x97\x80 " + s + " \xE2\x96\xB6"; };
    rows_ = {Row::Source, Row::Quality, Row::Subtitles, Row::Output, Row::HdmiSound, Row::Monitor, Row::Autoplay,
             Row::Buffer, Row::Hwdec, Row::Clock, Row::Extensions, Row::ClearHistory, Row::About};
    list_.set_rows({{"Source on the home page", app_.source()->name(), false},
                    {"Picture size", pick(c.quality == 0 ? "Fits the screen" : "Up to " + std::to_string(c.quality) + "p"), false},
                    {"Subtitles", pick(language), false},
                    {"Play videos on", pick(out), false},
                    {"HDMI sound", c.hdmi_sound_on_monitor ? "Monitor speakers" : "Cardputer speaker", false},
                    {"HDMI monitor", monitor, true},
                    {"Play next episode", c.autoplay_next ? "On" : "Off", false},
                    {"Buffer for live channels", pick(buffer[static_cast<int>(c.buffer)]), false},
                    {"Hardware decoding", c.processor_only ? "Off" : "Auto", false},
                    {"Clock", c.clock_24h ? "24 hours" : "12 hours", false},
                    {"Extensions can run", missing.empty() ? "Yes" : "No, see the Extensions page", true},
                    {"Clear watch history", "", false},
                    {"About", "v" CSZR_VERSION, false}},
                   true);
  }

  ListView list_;
  std::vector<Row> rows_;
  bool monitor_ = false;
  uint32_t checked_ = 0;
  uint32_t clear_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_settings_screen(App& app) { return std::make_unique<SettingsScreen>(app); }

}  // namespace cszr::ui
