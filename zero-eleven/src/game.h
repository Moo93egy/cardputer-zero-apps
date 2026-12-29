// The screens around the match: title, choosing teams, the score display, pause and the result.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "link.h"
#include "pad.h"
#include "render.h"
#include "settings.h"
#include "sim.h"
#include "teams.h"

namespace ze {

enum class Screen : uint8_t { Title, Mine, Theirs, Options, Match, Pause, Result, Help, Lobby, Room, Setup, Buttons, Cup, Tactics, Ready, Join };
// The pages of Screen::Tactics
enum class Tab : uint8_t { Hub, LineUp, Places, Habits, Marking, Strategies, Kickers };

struct Rumble {
  float force = 0;  // 0..1
  int ms = 0;
  int from = -1;  // which controller; -1: the one in use
};

class Game {
 public:
  using Held = std::function<bool(unsigned)>;  // is this key down?

  // Without a link there is no play over Wi-Fi.
  Game(uint32_t seed, const Settings& settings, Link* link = nullptr);
  void key(unsigned code, int from = 0);  // from: see Press in device.h
  void update(float dt, const Held& held);
  void draw(Renderer& r);

  // What the lobby says about the network; empty name: not connected.
  void set_network(const std::string& name) { network_ = name; }
  // The controller in use, for the names of the keys; null: the keyboard.
  void set_pad(const Pad* pad);
  // Two people on one device: which keyboard or controller each of them has (-1: none yet), and what it does right now.
  int seat(int side) const { return hands_[side].from; }
  void set_hand(int side, bool there, const Pad* pad, const Held& held);
  Rumble take_rumble(int which = 0) { return std::exchange(rumble_[which], {}); }
  // What the settings say about the HDMI output.
  void set_tv(const std::string& text) { tv_ = text; }
  // The Zero's own screen while the picture is on a monitor. The text changes rarely; draw it only then.
  std::string remote_text() const;
  void draw_remote(Renderer& r) const;

  const char* player_name(int player) const;  // of the match on the screen
  bool quit() const { return quit_; }
  Screen screen() const { return screen_; }
  const Settings& settings() const { return set_; }
  const Match& match() const { return m_; }
  Match& match() { return m_; }
  const Match& shown() const { return shown_; }

 private:
  struct Banner {
    std::string big, small;
    Color color{255, 255, 255, 255};
    float t = 99, length = 0;
  };
  struct Hand {  // what one person plays with
    int from = -1, pad = -1;
    bool there = true;
    float x = 0, y = 0;  // the stick
    Held held;
    bool sprint_down = false, running = false;  // a short tap on sprint keeps running
    double since = 0;
  };
  bool person(int side) const { return !demo_ && (two_ || side == me_); }  // plays on this device
  void go(Screen s);
  void open(Screen s);  // with a way back
  void back();
  using Row = std::pair<std::string, std::string>;  // label and value
  std::vector<int Settings::*> choices() const;     // of the screen that is open
  void change(int Settings::*value, int by);
  void dress(int shirts = 0);  // see Settings::shirts
  void load_sheets();
  void fill_match(Match& m);
  // The setup of a team, setup.cpp
  void open_tactics(int side);
  void close_tactics();
  void key_tactics(int dx, int dy, bool ok, bool esc, bool extra);
  void key_place(int dx, int dy, bool ok, bool esc, bool extra);
  void swap_players(int a, int b);
  void draw_tactics(Renderer& r);
  void draw_board(Renderer& r, int marked);
  void draw_person(Renderer& r, int place);
  void demo();
  void kick_off();
  void arrange(int mine, int theirs);  // line-ups, form and shirts for the next match
  void prepare();                     // to Screen::Ready
  void tick(const Input in[2]);
  void listen(const Match& m);
  Input read_keys(const Held& held, Hand& hand, int side);
  void choose_online(bool ready);
  void key_buttons(unsigned code, int dx, int dy, bool ok, bool esc);
  void shake(int side, float force, int ms);
  std::string label(Action a) const { return label(a, pad_); }  // the controller's button for it
  std::string label(Action a, int pad) const;
  std::string main_keys(int pad) const;
  void key_join(unsigned code, int from, bool ok, bool esc);
  void solo(float dt, const Held& held);
  void online(float dt, const Held& held);
  void watch_link();
  void open_lobby();
  void online_kick_off();
  void open_cup();
  void cup_kick_off();
  void begin(int level, Ending ending);
  void key_cup(int dx, bool ok, bool esc, bool give_up);
  void reset_match();
  void announce(const std::string& big, const std::string& small, Color c, float seconds);
  void start_replay();
  void aim_camera(float dt);
  void choose_shown();

  void draw_title(Renderer& r);
  void draw_choice(Renderer& r, int side, int chosen, int taken, const std::string& title, const std::string& note,
                   const std::string& keys, const std::string& more);
  void draw_join(Renderer& r);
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
  void draw_ready(Renderer& r);
  void draw_orders(Renderer& r, int side);
  void draw_group(Renderer& r, int group);
  void draw_knockout(Renderer& r);
  // For the keyboard, or for a controller, where "A: ", "B: " and "X: " turn into the names of its buttons.
  std::string hint(const char* keys, const char* buttons) const;
  void draw_menu(Renderer& r, const std::vector<std::string>& items, float x, float y, float w,
                 float step = 19);
  // As many of the rows as fit into the height; the chosen one has arrows if it can be changed.
  void draw_rows(Renderer& r, const std::vector<Row>& rows, float x, float y, float w, int visible);
  void draw_radar(Renderer& r);
  void draw_marker(Renderer& r, int side);
  void draw_shootout(Renderer& r);

  Settings set_;
  Screen screen_ = Screen::Title;
  std::vector<std::pair<Screen, int>> way_;  // the screens to go back to, and the item there
  int item_ = 0;
  bool quit_ = false, demo_ = true, pass_down_ = false;
  uint32_t seed_;
  Link* link_;
  bool found_any_ = false;
  bool online_ = false;       // this match runs on two devices
  int me_ = 0;                // my side in it
  bool for_cup_ = false;      // the team is being chosen for a cup
  bool cup_match_ = false;    // this match belongs to the cup
  bool giving_up_ = false;    // asked once
  int cup_page_ = 0;          // the four groups, then the knockout rounds
  int teams_[2] = {0, 0};     // of the match on the screen
  Sheet sheets_[2];           // of the match on the screen
  int8_t form_[2][kSquad] = {};  // how everybody feels today
  bool training_ = false;
  // Screen::Tactics
  Tab tab_ = Tab::Hub;
  int edit_ = 0, hub_ = 0;    // whose team; the item in the hub to go back to
  int picked_ = -1;           // the player who waits to change places, or is being moved
  bool live_ = false;         // during a match
  bool person_ = false;       // his skills instead of the pitch
  int changes_[2] = {0, 0};   // of players in this match
  uint32_t gone_[2] = {0, 0};  // who has been taken off, one bit for each of the squad
  uint32_t yellow_ = 0, red_ = 0;  // cards of my squad in this match
  uint16_t told_[2] = {0, 0};  // the orders and how far forward the team stands, to notice changes
  float order_shown_[2] = {99, 99};  // since the last change
  std::string order_text_[2];
  std::string network_, notice_, tv_;
  int pad_ = -1, page_ = 0;
  bool waiting_ = false;      // the match has stopped because a controller is gone
  float back_ = 0;            // how long all have been there again
  bool two_ = false;          // two people on this device, hands_ are theirs
  Hand one_, hands_[2];       // one_: a single person uses everything that is connected
  int asking_ = -1;  // Screen::Buttons: the action that waits for its new button
  Rumble rumble_[2];
  double clock_ = 0;
  Match m_, before_;     // now, and one step earlier
  Match shown_;           // what the picture shows: between the two, or of the replay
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

}  // namespace ze
