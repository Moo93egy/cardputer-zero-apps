// Menus, the settings, questions with text boxes, and the page with the keys.
#include <algorithm>
#include <cmath>

#include "ui/app.h"
#include "ui/equalizer.h"

namespace zlc::ui {

// ---------- MenuView ----------

MenuView::MenuView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h) : w_(w) {
  box_ = lv_obj_create(parent);
  lv_obj_remove_style_all(box_);
  lv_obj_set_pos(box_, x, y);
  lv_obj_set_size(box_, w, h);
  lv_obj_set_style_bg_color(box_, lv_color_hex(color::kPanel), 0);
  lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(box_, 5, 0);
  lv_obj_set_style_border_width(box_, 1, 0);
  lv_obj_set_style_border_color(box_, lv_color_hex(0x3A4048), 0);
  lv_obj_remove_flag(box_, LV_OBJ_FLAG_SCROLLABLE);
  title_ = make_line(box_, f.bold, color::kAccent, 7, 2, w - 14);
  list_ = std::make_unique<ListView>(box_, f, 3, 20, w - 8, h - 23);
  show(box_, false);
}

void MenuView::open(Menu m) {
  if (!stack_.empty()) stack_.back().selected = list_->selected();
  stack_.push_back({std::move(m), 0});
  show(box_, true);
  lv_obj_move_foreground(box_);
  refresh();
  // Start at what is chosen now.
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    if (rows_[static_cast<size_t>(i)].marked) {
      list_->select(i);
      return;
    }
  }
  list_->select(0);
}

bool MenuView::close() {
  if (!stack_.empty()) stack_.pop_back();
  if (stack_.empty()) {
    show(box_, false);
    return false;
  }
  refresh();
  list_->select(stack_.back().selected);
  return true;
}

void MenuView::close_all() {
  stack_.clear();
  show(box_, false);
}

void MenuView::refresh() {
  if (stack_.empty()) return;
  lv_label_set_text(title_, stack_.back().menu.title.c_str());
  rows_ = stack_.back().menu.rows();
  list_->set(static_cast<int>(rows_.size()), [this](int i) {
    const Menu::Row& m = rows_[static_cast<size_t>(i)];
    ListView::Row r;
    r.text = m.text;
    r.right = m.change ? "\xE2\x97\x82 " + m.value + " \xE2\x96\xB8" : m.value;
    r.marked = m.marked;
    r.dim = !m.enter && !m.change;
    return r;
  }, true);
}

bool MenuView::on_key(const KeyEvent& k) {
  if (stack_.empty()) return false;
  const int i = list_->selected();
  if (k.key == Key::Enter || k.key == Key::Left || k.key == Key::Right) {
    if (i >= static_cast<int>(rows_.size())) return true;
    const Menu::Row row = rows_[static_cast<size_t>(i)];
    if (k.key != Key::Enter) {
      if (row.change) row.change(k.key == Key::Left ? -1 : 1);
      else list_->handle_key(k);
    } else if (row.enter) {
      row.enter();
    } else if (row.change) {
      row.change(1);
    }
    refresh();  // nothing happens when the row closed the menu
    return true;
  }
  return list_->handle_key(k);
}

// ---------- over the video ----------

namespace {

std::string on_off(bool on) { return on ? "on" : "off"; }
std::string signed_db(int db) { return (db > 0 ? "+" : "") + std::to_string(db) + " dB"; }
std::string ms(double s) { return std::to_string(static_cast<int>(s * 1000 + (s < 0 ? -0.5 : 0.5))) + " ms"; }

constexpr std::pair<const char*, const char*> kLanguages[] = {
    {"", "as in the file"}, {"ar,ara", "Arabic"}, {"en,eng", "English"}, {"de,ger,deu", "German"}, {"no,nor,nb,nob", "Norwegian"},
    {"fr,fre,fra", "French"}, {"es,spa", "Spanish"}, {"it,ita", "Italian"}, {"pt,por", "Portuguese"}, {"tr,tur", "Turkish"},
    {"nl,dut,nld", "Dutch"}, {"sv,swe", "Swedish"}, {"da,dan", "Danish"}, {"pl,pol", "Polish"}, {"ru,rus", "Russian"},
    {"ja,jpn", "Japanese"}, {"ko,kor", "Korean"}, {"zh,chi,zho", "Chinese"}};
constexpr int kLanguageCount = static_cast<int>(sizeof(kLanguages) / sizeof(kLanguages[0]));

int language(const std::string& code) {
  for (int i = 0; i < kLanguageCount; ++i) if (code == kLanguages[i].first) return i;
  return 0;
}

Menu::Row track_row(App& app, const Track& t) {
  Playback& pb = *app.playback;
  return {t.label, t.external ? "file" : "", [&pb, type = t.type, id = t.id] { pb.select_track(type, id); }, nullptr, t.selected};
}

}  // namespace

Menu subtitle_menu(App& app, MenuView& view) {
  Menu m;
  m.title = "Subtitles";
  m.rows = [&app, &view] {
    Playback& pb = *app.playback;
    std::vector<Menu::Row> r;
    bool any = false;
    std::vector<Menu::Row> tracks;
    for (const Track& t : pb.tracks()) {
      if (t.type != "sub") continue;
      any = any || t.selected;
      tracks.push_back(track_row(app, t));
    }
    r.push_back({"None", "", [&pb] { pb.select_track("sub", 0); }, nullptr, !any});
    r.insert(r.end(), tracks.begin(), tracks.end());
    r.push_back({"Add a subtitle file...", "", [&app, &view] {
      ListSpec s;
      s.title = "Subtitle file";
      const auto& it = app.playback->current();
      s.folder = it.local() ? media::parent(it.url) : app.home();
      s.root = s.folder;
      s.subtitles = true;
      s.empty = "No subtitle files in this folder";
      s.pick = [&app](const media::Item& f) {
        app.playback->add_subtitle(f.url);
        app.nav->pop();
      };
      view.close_all();
      app.nav->push(make_list_screen(app, std::move(s)));
    }, nullptr, false});
    r.push_back({"Delay (g / Shift+H)", ms(pb.sub_delay()), nullptr, [&pb](int d) { pb.change_sub_delay(0.05 * d); }, false});
    r.push_back({"Size", std::to_string(app.config.sub_size) + "%", nullptr, [&pb](int d) { pb.change_sub_size(10 * d); }, false});
    return r;
  };
  return m;
}

Menu audio_menu(App& app) {
  Menu m;
  m.title = "Audio track";
  m.rows = [&app] {
    Playback& pb = *app.playback;
    std::vector<Menu::Row> r;
    for (const Track& t : pb.tracks()) if (t.type == "audio") r.push_back(track_row(app, t));
    if (r.empty()) r.push_back({"No sound in this file", "", nullptr, nullptr, false});
    r.push_back({"Delay (j / k)", ms(pb.audio_delay()), nullptr, [&pb](int d) { pb.change_audio_delay(0.05 * d); }, false});
    return r;
  };
  return m;
}

Menu equalizer_menu(App& app) {
  Menu m;
  m.title = "Equalizer";
  m.rows = [&app] {
    store::Config& c = app.config;
    const int n = static_cast<int>(presets().size());
    c.eq_preset = std::clamp(c.eq_preset, 0, n - 1);
    std::vector<Menu::Row> r;
    r.push_back({"Preset", presets()[static_cast<size_t>(c.eq_preset)].name, nullptr, [&app, n](int d) {
      app.config.eq_preset = (app.config.eq_preset + d + n) % n;
      app.playback->apply_audio_filters();
      app.save();
    }, false});
    r.push_back({"Even out loud and quiet", on_off(c.night), nullptr, [&app](int) {
      app.config.night = !app.config.night;
      app.playback->apply_audio_filters();
      app.save();
    }, false});
    const auto db = c.eq_preset == 1 ? c.eq : presets()[static_cast<size_t>(c.eq_preset)].db;
    for (int i = 0; i < 10; ++i) {
      const int hz = kBands[i];
      r.push_back({hz < 1000 ? std::to_string(hz) + " Hz" : std::to_string(hz / 1000) + " kHz", signed_db(db[static_cast<size_t>(i)]), nullptr, [&app, i, db](int d) {
        // Changing a band of a preset makes it a custom one.
        app.config.eq = db;
        app.config.eq[static_cast<size_t>(i)] = std::clamp(db[static_cast<size_t>(i)] + d, -20, 20);
        app.config.eq_preset = 1;
        app.playback->apply_audio_filters();
        app.save();
      }, false});
    }
    return r;
  };
  return m;
}

Menu info_menu(App& app) {
  Menu m;
  m.title = "Media information";
  m.rows = [&app] {
    std::vector<Menu::Row> r;
    for (const auto& [name, value] : app.playback->info()) {
      if (value.size() <= 26) {
        r.push_back({name, value, nullptr, nullptr, false});
      } else {
        r.push_back({name + ": " + value, "", nullptr, nullptr, false});
      }
    }
    return r;
  };
  return m;
}

Menu player_menu(App& app, MenuView& view) {
  Menu m;
  m.title = "ZLC";
  m.rows = [&app, &view] {
    Playback& pb = *app.playback;
    const auto& st = pb.state();
    std::vector<Menu::Row> r;
    const auto selected = [&pb](const char* type) {
      std::string l = "none";
      for (const Track& t : pb.tracks()) if (t.type == type && t.selected) l = t.label;
      return l.size() > 18 ? l.substr(0, l.find(',')) : l;
    };
    if (st.has_video || pb.current().kind != media::Kind::Audio) {
      r.push_back({"Subtitles", selected("sub"), [&app, &view] { view.open(subtitle_menu(app, view)); }, nullptr, false});
    }
    r.push_back({"Audio track", selected("audio"), [&app, &view] { view.open(audio_menu(app)); }, nullptr, false});
    char speed[16];
    std::snprintf(speed, sizeof(speed), "%.2fx", pb.speed());
    r.push_back({"Speed", speed, [&pb] { pb.set_speed(1); }, [&pb](int d) { pb.step_speed(d, false); }, false});
    r.push_back({"Equalizer", presets()[static_cast<size_t>(std::clamp(app.config.eq_preset, 0, static_cast<int>(presets().size()) - 1))].name,
                 [&app, &view] { view.open(equalizer_menu(app)); }, nullptr, false});
    r.push_back({"Play on", pb.on_hdmi() ? "HDMI monitor" : "this screen", [&pb] { pb.switch_output(); }, nullptr, false});
    if (st.has_video) {
      r.push_back({"Aspect ratio", Playback::aspects()[static_cast<size_t>(pb.aspect())], nullptr, [&pb](int d) { pb.set_aspect(pb.aspect() + d); }, false});
      std::string crop = Playback::crops()[static_cast<size_t>(pb.crop())];
      std::replace(crop.begin(), crop.end(), '/', ':');
      r.push_back({"Crop", crop, nullptr, [&pb](int d) { pb.set_crop(pb.crop() + d); }, false});
      r.push_back({"Zoom", std::to_string(static_cast<int>(100 * std::pow(2, pb.zoom()) + 0.5)) + "%", [&pb] { pb.set_zoom(0); }, [&pb](int d) { pb.set_zoom(pb.zoom() + 0.1 * d); }, false});
      r.push_back({"Deinterlace", on_off(pb.deinterlace()), nullptr, [&pb](int) { pb.toggle_deinterlace(); }, false});
    }
    static const char* const kRepeat[] = {"off", "all", "this one"};
    r.push_back({"Repeat", kRepeat[static_cast<int>(app.config.repeat)], nullptr, [&app, &pb](int d) { pb.set_repeat(static_cast<store::Repeat>((static_cast<int>(app.config.repeat) + d + 3) % 3)); }, false});
    r.push_back({"Random order", on_off(app.config.shuffle), nullptr, [&pb](int) { pb.toggle_shuffle(); }, false});
    r.push_back({"Queue", std::to_string(pb.place() + 1) + " of " + std::to_string(pb.count()), [&app, &view] {
      view.close_all();
      app.nav->push(make_queue_screen(app));
    }, nullptr, false});
    if (!pb.live()) {
      r.push_back({"Go to time...", media::time_text(st.position_s), [&app, &view] {
        view.close_all();
        app.nav->push(make_time_screen(app));
      }, nullptr, false});
      r.push_back({"Loop A-B", "", [&pb] { pb.loop_ab(); }, nullptr, false});
    }
    if (!pb.current().local()) r.push_back({pb.recording() ? "Stop recording" : "Record", "", [&pb] { pb.toggle_record(); }, nullptr, false});
    if (st.has_video) r.push_back({"Save a picture", "", [&pb] { pb.snapshot(); }, nullptr, false});
    const int left = pb.sleep_minutes_left();
    r.push_back({"Sleep timer", left < 0 ? "after this one" : left ? std::to_string(left) + " min" : "off", nullptr, [&pb](int d) {
      static const int kSteps[] = {0, 10, 20, 30, 45, 60, 90, 120, -1};
      const int now = pb.sleep_minutes_left();
      int at = 0;
      if (now < 0) at = 8;
      else for (int i = 1; i < 8; ++i) if (now > kSteps[i - 1]) at = i;
      pb.set_sleep(kSteps[(at + d + 9) % 9]);
    }, false});
    r.push_back({"Media information", "", [&app, &view] { view.open(info_menu(app)); }, nullptr, false});
    r.push_back({"Keys", "?", [&app, &view] {
      view.close_all();
      app.nav->push(make_help_screen(app));
    }, nullptr, false});
    return r;
  };
  return m;
}

// ---------- settings ----------

namespace {

class SettingsScreen : public Screen {
 public:
  explicit SettingsScreen(App& app) : Screen(app), menu_(root_, app.fonts, 0, 0, 320, 170) {
    Menu m;
    m.title = "Settings";
    m.rows = [this] { return rows(); };
    menu_.open(std::move(m));
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc || k.key == Key::Backspace) {
      if (!menu_.close()) app_.nav->pop();
      return true;
    }
    return menu_.on_key(k);
  }

 private:
  std::vector<Menu::Row> rows() {
    App& app = app_;
    store::Config& c = app.config;
    std::vector<Menu::Row> r;
    const auto change = [&app, &r](const std::string& name, const std::string& value, std::function<void(int)> f) {
      r.push_back({name, value, nullptr, [&app, f = std::move(f)](int d) { f(d); app.save(); }, false});
    };
    static const char* const kOut[] = {"this screen", "HDMI monitor", "auto"};
    change("Play videos on", kOut[static_cast<int>(c.output)], [&c](int d) { c.output = static_cast<store::Output>((static_cast<int>(c.output) + d + 3) % 3); });
    change("HDMI sound", c.hdmi_sound_on_monitor ? "monitor" : "Cardputer", [&c](int) { c.hdmi_sound_on_monitor = !c.hdmi_sound_on_monitor; });
    change("Volume", std::to_string(c.volume) + "%", [&app](int d) { app.playback->change_volume(5 * d); });
    r.push_back({"Equalizer", presets()[static_cast<size_t>(std::clamp(c.eq_preset, 0, static_cast<int>(presets().size()) - 1))].name, [this] { menu_.open(equalizer_menu(app_)); }, nullptr, false});
    change("Subtitles", on_off(c.subs_on), [&c](int) { c.subs_on = !c.subs_on; });
    change("Subtitle size", std::to_string(c.sub_size) + "%", [&c](int d) { c.sub_size = std::clamp(c.sub_size + 10 * d, 50, 250); });
    const auto lang = [&change](const char* name, std::string& code) {
      change(name, kLanguages[language(code)].second, [&code](int d) { code = kLanguages[(language(code) + d + kLanguageCount) % kLanguageCount].first; });
    };
    lang("Subtitle language", c.sub_lang);
    lang("Audio language", c.audio_lang);
    change("Go on where I stopped", on_off(c.resume), [&c](int) { c.resume = !c.resume; });
    static const char* const kBuffer[] = {"small", "normal", "large"};
    change("Buffer for streams", kBuffer[c.buffer], [&c](int d) { c.buffer = (c.buffer + d + 3) % 3; });
    change("Hardware decoding", c.processor_only ? "off" : "auto", [&c](int) { c.processor_only = !c.processor_only; });
    r.push_back({"Forget what was played", "", [&app] {
      app.library->clear_history();
      app.info("History cleared");
    }, nullptr, false});
    r.push_back({"Keys", "", [&app] { app.nav->push(make_help_screen(app)); }, nullptr, false});
    r.push_back({"ZLC " ZLC_VERSION, "unofficial, not by VideoLAN", nullptr, nullptr, false});
    return r;
  }
  MenuView menu_;
};

// ---------- questions ----------

class QuestionScreen : public Screen {
 public:
  QuestionScreen(App& app, Question q) : Screen(app), q_(std::move(q)), header_(root_, app.fonts, q_.title) {
    int y = 26;
    for (size_t i = 0; i < q_.labels.size(); ++i, y += 44) {
      fields_.push_back(std::make_unique<TextField>(root_, app.fonts, 8, y, 304, q_.labels[i]));
      fields_.back()->set_text(i < q_.values.size() ? q_.values[i] : "");
    }
    fields_.front()->set_focused(true);
    lv_obj_t* hint = make_line(root_, app.fonts.small, color::kDim, 8, 152, 304);
    lv_label_set_text(hint, q_.hint.c_str());
  }
  bool wants_text() const override { return true; }
  bool on_key(const KeyEvent& k) override {
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Tab:
      case Key::Down:
      case Key::Up:
        fields_[at_]->set_focused(false);
        at_ = (at_ + (k.key == Key::Up ? fields_.size() - 1 : 1)) % fields_.size();
        fields_[at_]->set_focused(true);
        return true;
      case Key::Enter: {
        std::vector<std::string> v;
        for (const auto& f : fields_) {
          std::string t = f->text();
          t.erase(0, std::min(t.find_first_not_of(' '), t.size()));
          while (!t.empty() && t.back() == ' ') t.pop_back();
          v.push_back(std::move(t));
        }
        app_.nav->pop();  // first, as the answer may open a page
        const std::string wrong = q_.answer(v);
        if (!wrong.empty()) {
          Question again = q_;
          again.values = v;
          app_.nav->push(make_question_screen(app_, std::move(again)));
          app_.toast->show(wrong, Toast::Kind::Warning, 3000);
        }
        return true;
      }
      default: return fields_[at_]->handle_key(k);
    }
  }

 private:
  Question q_;
  Header header_;
  std::vector<std::unique_ptr<TextField>> fields_;
  size_t at_ = 0;
};

// ---------- keys ----------

class HelpScreen : public Screen {
 public:
  explicit HelpScreen(App& app) : Screen(app), header_(root_, app.fonts, "Keys"), list_(root_, app.fonts, 2, 20, 317, 150) {
    header_.set_hint("as in VLC");
    static const std::pair<const char*, const char*> kKeys[] = {
        {"While playing", ""}, {"Space, Enter", "pause, go on"}, {"Left / Right", "10 seconds (held: 30)"},
        {"Shift, Ctrl + Left / Right", "3 seconds, 1 minute"}, {"Up / Down", "volume; next channel on TV"}, {"n / p", "next, previous"},
        {"Backspace", "from the start"}, {"Tab", "menu with everything"}, {"Esc / s", "back / stop"}, {"Esc held 3 s", "leave ZLC"},
        {"Shift+F, o", "HDMI monitor, this screen"}, {"i or t", "show time and title"}, {"m", "mute"},
        {"v / Shift+V", "next subtitles / show, hide"}, {"b", "next audio track"}, {"g / Shift+H", "subtitles earlier, later"},
        {"j / k", "sound earlier, later"}, {"+ / -", "faster, slower"}, {"] / [", "a little faster, slower"}, {"=", "normal speed"},
        {"e", "next picture"}, {"a", "aspect ratio"}, {"Shift+C", "crop"}, {"Shift+Z / Shift+X", "zoom in, out"}, {"d", "deinterlace"},
        {"l / r", "repeat / random order"}, {"Shift+L", "loop from A to B"}, {"Shift+N / Shift+P", "next, previous chapter"},
        {"Ctrl+T", "go to a time"}, {"Shift+S", "save the picture"}, {"Shift+R", "record a stream"}, {"q or Ctrl+L", "queue"},
        {"u", "equalizer"}, {"Ctrl+I", "information"}, {"h", "keep in favorites"},
        {"In lists", ""}, {"/ or Tab", "search"}, {"g", "choose a category"}, {"s", "sort"}, {"h", "keep in favorites, let go"},
        {"a", "add to the queue"}, {"p", "play all"}, {"r", "read again"}, {"Space", "back to what plays"}, {"e on a drive", "eject it"},
        {"Backspace", "folder up; take off the list"}, {"Ctrl+N", "open an address"}, {"Ctrl+Q", "quit"}};
    list_.set(sizeof(kKeys) / sizeof(kKeys[0]), [](int i) {
      ListView::Row r;
      r.text = kKeys[i].first;
      r.right = kKeys[i].second;
      r.marked = r.right.empty();
      return r;
    });
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc || k.key == Key::Enter || k.key == Key::Backspace) {
      app_.nav->pop();
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
};

}  // namespace

std::unique_ptr<Screen> make_settings_screen(App& app) { return std::make_unique<SettingsScreen>(app); }
std::unique_ptr<Screen> make_question_screen(App& app, Question q) { return std::make_unique<QuestionScreen>(app, std::move(q)); }
std::unique_ptr<Screen> make_help_screen(App& app) { return std::make_unique<HelpScreen>(app); }

std::unique_ptr<Screen> make_time_screen(App& app) {
  Question q;
  q.title = "Go to time";
  q.labels = {"Now at " + media::time_text(app.playback->state().position_s) + " of " + media::time_text(app.playback->state().duration_s)};
  q.values = {""};
  q.hint = "1:23:45, 12:30, 45 (minutes) or 1h20m";
  q.answer = [&app](const std::vector<std::string>& v) -> std::string {
    const double t = media::parse_time(v[0]);
    if (t < 0) return "That is not a time";
    app.playback->seek_to(t);
    return "";
  };
  return make_question_screen(app, std::move(q));
}

}  // namespace zlc::ui
