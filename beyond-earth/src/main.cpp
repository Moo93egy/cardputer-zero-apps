// Beyond Earth for the M5Stack Cardputer Zero: the main loop around the game, screens and keyboard.
// Original code, MIT licence.
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

#include "core/crash.h"
#include "core/log.h"
#include "core/storage.h"
#include "game/be_view.h"
#include "platform/audio.h"
#include "platform/backlight.h"
#include "platform/platform.h"
#include "script.h"
#include "ui/be_ui.h"

namespace beyond {
namespace {

constexpr uint32_t kSaveEveryMs = 60000;
constexpr uint32_t kEscAgainMs = 2500;

std::atomic<bool> g_quit{false};
void on_quit_signal(int) { g_quit = true; }

uint32_t random_seed() { return std::random_device{}(); }

int month_ms(int speed) {
  switch (speed) {
    case 1: return 2000;
    case 2: return 900;
    case 3: return 250;
    default: return 0;
  }
}

// The game key for a keyboard event, or -1.
int game_key(const ui::KeyEvent& raw) {
  const ui::KeyEvent e = ui::translate_navigation_key(raw);
  switch (e.key) {
    case ui::Key::Up: return BEV_KEY_UP;
    case ui::Key::Down: return BEV_KEY_DOWN;
    case ui::Key::Left:
    case ui::Key::PageUp: return BEV_KEY_LEFT;
    case ui::Key::Right:
    case ui::Key::PageDown: return BEV_KEY_RIGHT;
    default: break;
  }
  if (e.repeat) return -1;  // only the arrows repeat
  switch (e.key) {
    case ui::Key::Enter: return BEV_KEY_OK;
    case ui::Key::Esc:
    case ui::Key::Backspace: return BEV_KEY_BACK;
    case ui::Key::Tab: return BEV_KEY_TAB;
    case ui::Key::Char: break;
    default: return -1;
  }
  switch (e.ch) {
    case ' ': return BEV_KEY_PAUSE;
    case 'h': case 'H': case '?': return BEV_KEY_HELP;
    case 'm': case 'M': return BEV_KEY_MAP;
    case 'r': case 'R': return BEV_KEY_REALM;
    case 'p': case 'P': return BEV_KEY_SLEEP;
    case '1': case '2': case '3': case '4': return BEV_KEY_1 + (e.ch - '1');
    default: return -1;
  }
}

class Game {
 public:
  explicit Game(platform::Platform& plat) : plat_(plat) {}

  void run() {
    bev_init(&nav_);
    if (light_.available()) nav_.bright = std::clamp((light_.percent() + 10) / 20 * 20, 20, 100);
    const int system_bright = nav_.bright;
    store_.load_settings(nav_);
    nav_.has_backlight = light_.available();
    if (nav_.bright != system_bright) light_.set(nav_.bright);
    bright_ = nav_.bright;
    audio::set_volume(nav_.volume);
    audio::start();

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("BEYOND_SCRIPT"); s && *s) script = std::make_unique<Script>(s);

    be_ui_splash();
    bool damaged = false;
    const bool loaded = store_.load(game_, &damaged);
    if (loaded) {
      log::info("world loaded: %d", game_.year);
    } else {
      be_init(&game_, random_seed());
      nav_.depth = 1;  // first run: choose the era, map and rivals
      nav_.scr[1] = BEV_CONFIRM_NEW;
      log::info("new world");
    }
    const uint32_t splash_end = platform::tick_ms() + (script ? 400 : 2500);
    const uint32_t splash_start = platform::tick_ms();
    std::vector<ui::KeyEvent> keys;
    while (!g_quit && static_cast<int32_t>(platform::tick_ms() - splash_end) < 0) {
      if (!plat_.poll(keys)) return;
      if (script) script->tick(platform::tick_ms(), keys, plat_, game_, nav_);
      if (!keys.empty()) break;  // a key skips the title
      be_ui_splash_frame(platform::tick_ms() - splash_start);
      lv_timer_handler();
      usleep(15000);
    }

    be_ui_create();
    if (damaged) be_ui_toast(loaded ? "Save was damaged: older copy loaded" : "Save was damaged: kept as world.bad");
    last_month_ = last_save_ = last_input_ = platform::tick_ms();
    last_log_ = game_.log_total;
    dirty_ = true;

    while (!g_quit && !leave_) {
      now_ = platform::tick_ms();
      keys.clear();
      if (!plat_.poll(keys)) break;
      if (script && !script->tick(now_, keys, plat_, game_, nav_)) break;
      for (const auto& k : keys) on_key(k);
      step_world();
      draw();
      if (now_ - last_save_ > kSaveEveryMs) save();
      const uint32_t idle = nav_.autosleep == 1 ? 60000 : 300000;
      if (!sleeping_ && nav_.autosleep && !script && !be_ui_report_open() && now_ - last_input_ > idle) go_sleep();
      const uint32_t wait = lv_timer_handler();
      usleep(std::clamp<uint32_t>(wait, 1, sleeping_ ? 50 : 16) * 1000);
    }
    save();
    store_.save_settings(nav_);
    audio::stop();
  }

 private:
  void save() {
    last_save_ = platform::tick_ms();
    saved_ok_ = store_.save(game_);
  }

  void on_key(const ui::KeyEvent& e) {
    last_input_ = now_;
    if (sleeping_) {
      if (!e.repeat) wake_up();
      return;
    }
    if (be_ui_report_open()) {
      if (!e.repeat) be_ui_hide_report();
      return;
    }
    // a popup closes with any key, also one the game does not use
    const int key = nav_.help_open && !e.repeat ? static_cast<int>(BEV_KEY_OK) : game_key(e);
    if (key < 0) return;
    bev_key(&nav_, &game_, key);
    audio::play(nav_.sfx);
    if (nav_.toast[0]) be_ui_toast(nav_.toast);
    nav_.toast[0] = 0;
    apply_settings();
    const bev_cmd_t cmd = nav_.cmd;
    nav_.cmd = BEV_CMD_NONE;
    switch (cmd) {
      case BEV_CMD_SAVE:
        save();
        be_ui_toast(saved_ok_ ? "Saved" : "Could not save: is the card full?");
        break;
      case BEV_CMD_NEW:
        be_init_world(&game_, random_seed(), nav_.new_opt[0], nav_.new_opt[1], nav_.new_opt[2]);
        save();
        last_log_ = game_.log_total;
        be_ui_toast("A new world is born");
        break;
      case BEV_CMD_SLEEP: go_sleep(); break;
      case BEV_CMD_LEAVE: leave_ = true; break;
      case BEV_CMD_QUIT:
        if (esc_armed_ && now_ - esc_at_ < kEscAgainMs) leave_ = true;
        esc_armed_ = true;
        esc_at_ = now_;
        be_ui_toast("Esc again: save and leave");
        break;
      default: break;
    }
    if (cmd != BEV_CMD_QUIT) esc_armed_ = false;
    dirty_ = true;
  }

  void apply_settings() {
    if (!nav_.settings_changed) return;
    nav_.settings_changed = false;
    if (nav_.bright != bright_) light_.set(bright_ = nav_.bright);
    audio::set_volume(nav_.volume);
    store_.save_settings(nav_);
  }

  // A finished run goes into the list of best runs once.
  void check_run() {
    if (!bev_check_run(&nav_, &game_)) return;
    if (!sleeping_) audio::play(game_.game_over ? BEV_SFX_WAR : BEV_SFX_FANFARE);
    apply_settings();
  }

  // The world clock: slow while the screen sleeps, stopped while a popup or a decision waits.
  void step_world() {
    if (nav_.scr[nav_.depth] == BEV_CONFIRM_NEW) {  // time stands still while a new world is chosen
      last_month_ = now_;
      return;
    }
    const int ms = month_ms(sleeping_ ? (nav_.speed ? 1 : 0) : nav_.help_open || be_ui_report_open() ? 0 : nav_.speed);
    if (ms && now_ - last_month_ >= static_cast<uint32_t>(ms)) {
      last_month_ = now_;
      be_step(&game_);
      dirty_ = true;
      check_run();
      if (!sleeping_ && game_.log_total != last_log_) {
        const be_log_t* l = be_log_get(&game_, 0);
        if (l && l->kind == BE_LOG_SPACE) audio::play(BEV_SFX_SPACE);
        else if (l && l->kind == BE_LOG_WAR) audio::play(BEV_SFX_WAR);
      } else if (!sleeping_ && game_.month == 0) {
        audio::play(BEV_SFX_NEWYEAR);
      }
      last_log_ = game_.log_total;
    }
    if (game_.ach_new) {
      if (!sleeping_) {
        char t[48];
        std::snprintf(t, sizeof(t), "Achievement: %s", be_ach_name(game_.ach_new - 1));
        be_era_text(game_.era, t, sizeof(t));
        be_ui_toast(t);
        audio::play(BEV_SFX_FANFARE);
      }
      game_.ach_new = 0;
    }
    if (game_.decision != last_decision_) {
      last_decision_ = game_.decision;
      if (game_.decision && !sleeping_) audio::play(BEV_SFX_EVENT);
    }
  }

  // Maps and towns move at 25 frames a second; texts refresh a few times a second.
  void draw() {
    if (sleeping_) return;
    const bool scene = view_.is_map || view_.is_scene;
    if (!dirty_ && now_ - last_ui_ < (scene ? 200u : 500u)) {
      if (scene && now_ - last_frame_ >= 40) {
        last_frame_ = now_;
        be_ui_animate(&game_, &view_);
      }
      return;
    }
    bev_build(&nav_, &game_, &view_);
    apply_settings();  // a first visit marks its help as seen
    be_ui_render(&game_, &view_, nav_.speed);
    be_ui_tick();
    dirty_ = false;
    last_ui_ = last_frame_ = now_;
  }

  void go_sleep() {
    sleeping_ = true;
    sleep_months_ = game_.months;
    sleep_log_ = game_.log_total;
    sleep_pop_ = be_nation_pop(&game_, 0);
    save();
    be_ui_blank(true);
    light_.off();
  }

  void wake_up() {
    sleeping_ = false;
    be_ui_blank(false);
    if (light_.available()) light_.set(nav_.bright);
    dirty_ = true;
    const unsigned months = game_.months - sleep_months_;
    if (!months) return;
    char txt[400];
    int n = std::snprintf(txt, sizeof(txt), "While you rested\n%u years %u months passed.\nPeople %+ld      New chronicle entries: %u",
                          months / 12, months % 12, static_cast<long>(be_nation_pop(&game_, 0) - sleep_pop_),
                          static_cast<unsigned>(static_cast<uint16_t>(game_.log_total - sleep_log_)));
    int listed = 0;
    for (int i = 0; i < BE_CITIZENS && listed < 4; ++i) {
      const be_citizen_t& c = game_.cit[i];
      if (!c.used || !c.fav) continue;
      n += std::snprintf(txt + n, sizeof(txt) - static_cast<size_t>(n), "\n%s: food %d, health %d", c.first, c.food, c.health);
      ++listed;
    }
    std::snprintf(txt + n, sizeof(txt) - static_cast<size_t>(n), "%s\n\nPress any key", game_.decision ? "\nA decision awaits you!" : "");
    be_ui_show_report(txt);
    audio::play(BEV_SFX_EVENT);
  }

  platform::Platform& plat_;
  Storage store_;
  Backlight light_;
  be_game_t game_{};
  bev_nav_t nav_{};
  bev_view_t view_{};
  uint32_t now_ = 0, last_month_ = 0, last_ui_ = 0, last_frame_ = 0, last_save_ = 0, last_input_ = 0, esc_at_ = 0;
  uint32_t sleep_months_ = 0;
  int32_t sleep_pop_ = 0;
  uint16_t last_log_ = 0, sleep_log_ = 0;
  uint8_t last_decision_ = 0;
  int bright_ = 0;
  bool dirty_ = true, sleeping_ = false, leave_ = false, esc_armed_ = false, saved_ok_ = true;
};

int run() {
  const Storage store;
  log::open(store.dir());
  crash::install(store.dir());
  if (crash::last_run_crashed(store.dir(), true)) log::warn("the last run crashed, see crash-last.log");
  log::info("Beyond Earth %s starting, data in %s", BEYOND_VERSION, store.dir().c_str());
  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  std::signal(SIGHUP, on_quit_signal);

  lv_init();
  lv_tick_set_cb(platform::tick_ms);
  auto plat = platform::create_platform();
  if (!plat || !plat->display()) {
    log::error("no display, quitting");
    return 1;
  }
  auto game = std::make_unique<Game>(*plat);
  game->run();
  log::info("bye");
  return 0;
}

}  // namespace
}  // namespace beyond

int main() { return beyond::run(); }
