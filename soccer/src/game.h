// The screens around the match: title, choosing teams, the score display, pause and the result.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "buttons.h"
#include "cup.h"
#include "link.h"
#include "pad.h"
#include "render.h"
#include "sim.h"
#include "teams.h"

namespace zk {

enum class Screen : uint8_t { Title, Mine, Theirs, Options, Match, Pause, Result, Help, Lobby, Room, Setup, Buttons, Cup, Join };

struct Settings {
  int team = 2, rival = 13;  // Egypt against Germany
  int level = 0, weather = 0;
  bool sound = true;
  bool tv = true, tv_sound = true;  // use a connected HDMI monitor, and its speakers
  bool rumble = true;
  // For each style of controller
  int preset[kStyles] = {};
  Buttons own[kStyles] = {zk::preset(0, 0), zk::preset(1, 0), zk::preset(2, 0), zk::preset(3, 0)};
  Buttons buttons(int style) const { return preset[style] == kOwn ? own[style] : zk::preset(style, preset[style]); }
  zk::Cup cup;  // the one that is being played
  std::string save() const;
  void load(const std::string& text);  // ignores what it does not understand
};

struct Rumble {
  float force = 0;  // 0..1
  int ms = 0;
  int source = kLastUsed;
};

class Game {
 public:
  using Held = std::function<bool(unsigned)>;  // is this key down?

  using HeldBy = std::function<bool(unsigned, int)>;  // is it down on this keyboard or controller?

  // Without a link there is no play over Wi-Fi.
  Game(uint32_t seed, const Settings& settings, Link* link = nullptr);
  void key(unsigned code, int source = kKeyboards);
  // Two players on one device need held_by, which tells their keys apart.
  void update(float dt, const Held& held, const HeldBy& held_by = {});
  void draw(Renderer& r);

  // What the lobby says about the network; empty name: not connected.
  void set_network(const std::string& name) { network_ = name; }
  // The controller in use, for the names of the keys; null: the keyboard.
  void set_pad(const Pad* pad);
  // All that are connected. Call it before key and update.
  void set_controllers(const std::vector<Controller>& all);
  // 0 and 1: the two players on this device; alone, only 0.
  Rumble take_rumble(int player = 0) { return std::exchange(rumble_[player], {}); }
  // What the settings say about the HDMI output.
  void set_tv(const std::string& text) { tv_ = text; }
  // The Zero's own screen while the picture is on a monitor. The text changes rarely; draw it only then.
  std::string remote_text() const;
  void draw_remote(Renderer& r) const;

  bool quit() const { return quit_; }
  Screen screen() const { return screen_; }
  const Settings& settings() const { return set_; }
  const Match& match() const { return m_; }
  Match& match() { return m_; }

 private:
  // One player at this device
  struct Hand {
    int source = kNoSource;  // only for two players
    int pad = -1;            // the style of the controller, or -1: a keyboard
    float x = 0, y = 0;      // the stick
    bool sprint_down = false, running = false;  // a short tap on sprint keeps running
    double sprint_since = 0;
  };
  struct Banner {
    std::string big, small;
    Color color{255, 255, 255, 255};
    float t = 99, length = 0;
  };
  void go(Screen s);
  void dress();
  void demo();
  void kick_off();
  void tick(const Input& in, const Input& second = {});
  void listen(const Match& m);
  Input read_keys(const Held& held, Hand& hand, int side);
  bool key_join(unsigned code, int source);  // a player takes a place
  bool places_taken() const { return hands_[0].source != kNoSource && hands_[1].source != kNoSource; }
  int asked() const;  // the style of the controller that the screen is meant for
  void choose_setting(int by);
  void key_buttons(unsigned code, int dx, int dy, bool ok, bool esc);
  void shake(int side, float force, int ms);
  std::string label(Action a) const;  // the controller's button for it
  void solo(float dt, const Held& held, const HeldBy& held_by);
  void online(float dt, const Held& held);
  void watch_link();
  void open_lobby();
  void online_kick_off();
  void open_cup();
  void cup_kick_off();
  void begin(int mine, int theirs, int level, int weather, bool draws);
  void key_cup(int dx, bool ok, bool esc, bool give_up);
  void reset_match();
  const char* player_name(int player) const;
  void announce(const std::string& big, const std::string& small, Color c, float seconds);
  void start_replay();
  void aim_camera(float dt);

  void draw_title(Renderer& r);
  void draw_choice(Renderer& r, int side, int chosen, int taken, const std::string& title, const std::string& note,
                   const std::string& keys, const std::string& more);
  void draw_lobby(Renderer& r);
  void draw_room(Renderer& r);
  void draw_options(Renderer& r);
  void draw_match(Renderer& r);
  void draw_pause(Renderer& r);
  void draw_result(Renderer& r);
  void draw_help(Renderer& r);
  void draw_setup(Renderer& r);
  void draw_buttons(Renderer& r);
  void draw_cup(Renderer& r);
  void draw_join(Renderer& r);
  void draw_group(Renderer& r, int group);
  void draw_knockout(Renderer& r);
  // For the keyboard, or for a controller, where "A: ", "B: " and "X: " turn into the names of its buttons.
  std::string hint(const char* keys, const char* buttons) const;
  void draw_menu(Renderer& r, const std::vector<std::string>& items, float x, float y, float w,
                 float step = 19);
  void draw_radar(Renderer& r);
  void draw_marker(Renderer& r, int side);
  void draw_player(Renderer& r, int side, bool right);
  void draw_shootout(Renderer& r);

  Settings set_;
  Screen screen_ = Screen::Title, back_ = Screen::Title;
  int item_ = 0;
  bool quit_ = false, demo_ = true, pass_down_ = false;
  uint32_t seed_;
  Link* link_;
  bool found_any_ = false;
  bool online_ = false;       // this match runs on two devices
  int me_ = 0;                // my side in it
  bool duo_ = false;          // two players on this device
  Hand hands_[2];             // alone, only the first
  bool for_cup_ = false;      // the team is being chosen for a cup
  bool cup_match_ = false;    // this match belongs to the cup
  bool giving_up_ = false;    // asked once
  int cup_page_ = 0;          // the four groups, then the knockout rounds
  int teams_[2] = {0, 0};     // of the match on the screen
  std::string network_, notice_, tv_;
  int pad_ = -1, page_ = 0;
  int asking_ = -1;  // Screen::Buttons: the action that waits for its new button
  Rumble rumble_[2];
  double clock_ = 0;
  Match m_;
  Look look_;
  Banner banner_;
  Camera camera_;
  float time_ = 0, since_ = 0, left_ = 0, excite_ = 0, cheer_ = 0, hint_ = 0;
  float cam_x_ = 0, cam_y_ = 0;
  Phase phase_ = Phase::Restart;
  std::vector<Match> past_;  // the last seconds, for the replay
  float replay_ = -1;
  bool replayed_ = false;
};

}  // namespace zk
