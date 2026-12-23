// Menus, turns, the clock and the link to the other player. World holds the rules of the battle; View
// draws what Game says. No device access here, so tests can run whole matches.
#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "ai.h"
#include "keys.h"
#include "net.h"
#include "protocol.h"
#include "world.h"

namespace dirtduel {

enum class Screen { Menu, Help, Level, Name, Lobby, Match };
enum class Mode { Solo, Local, Host, Client };
enum class Sound : uint8_t { Move, Ok, Back, Deny, Tick, Fire, Boom, BigBoom, Bounce, Dirt, Beam, Split, Burn, Swap, Drive, Points, Win, Lose };

struct Settings {
  std::string name;
  bool sound = true;
  int level = 1;
  bool auto_pick = false;  // the game picks this player's weapons
  bool operator!=(const Settings& o) const {
    return name != o.name || sound != o.sound || level != o.level || auto_pick != o.auto_pick;
  }
};

struct Aim {
  int angle = 60, power = 60;
  Weapon weapon = Weapon::Popper;
};

class Game {
 public:
  static constexpr int kMenuItems = 8;
  static constexpr int kTurnSeconds = 30;

  Game(Transport& net, uint32_t seed, Settings settings);

  void key(const ui::KeyEvent& event);
  void hold(int dx, int dy) { hold_x_ = dx, hold_y_ = dy; }  // the direction keys that are down
  void update(uint32_t now_ms);
  void set_net_status(const NetStatus& s) { status_ = s; }
  void leave();
  bool quit() const { return quit_; }

  Screen screen() const { return screen_; }
  Mode mode() const { return mode_; }
  int cursor() const { return cursor_; }          // menus, and the weapon under the cursor when picking
  std::string menu_item(int i) const;
  const Settings& settings() const { return settings_; }
  const std::string& typed() const { return typed_; }
  const std::string& message() const { return message_; }
  const NetStatus& net_status() const { return status_; }

  const World& world() const { return world_; }
  int match_id() const { return match_id_; }      // changes with every new battle
  const Aim& aim(int p) const { return aim_[p]; }
  const std::string& name(int p) const { return names_[p]; }
  bool mine(int p) const;                         // this keyboard plays for p
  bool picks_itself() const;                      // the game picks the weapons of the player at this keyboard
  bool connected() const { return peer_.ip != 0; }
  bool silent() const { return silent_; }         // the other device has not answered for a while
  bool gone() const { return gone_; }             // the other player left after the match
  bool driving() const { return driving_; }
  bool paused() const { return paused_; }
  int pause_item() const { return pause_item_; }
  int result_item() const { return cursor_; }
  bool result() const { return screen_ == Screen::Match && world_.phase() == Phase::Over; }
  int seconds_left() const;                       // -1 = no clock
  int winner() const;                             // -1 = draw

  std::vector<Event> take_events();
  std::vector<Sound> take_sounds();

 private:
  void go(Screen s);
  void menu(ui::Key k);
  void type_name(const ui::KeyEvent& e);
  void match_key(const ui::KeyEvent& e);
  void pick_key(ui::Key k);
  void aim_key(const ui::KeyEvent& e, ui::Key k);
  void nudge(int dx, int dy, int amount);
  void next_weapon(int dir);
  void begin(uint32_t seed);
  bool act(const Action& a);
  void auto_pick();
  void tick();
  void computer();
  void sounds_of(const std::vector<Event>& events);
  void open_net(Mode mode);
  void close_net(const std::string& why);
  void receive(uint32_t now);
  void on_state(const proto::Packet& p);
  void send(proto::Type type);
  void play(Sound s) { sounds_.push_back(s); }

  Transport& net_;
  std::mt19937 rng_;
  Settings settings_;
  Ai ai_;
  Screen screen_ = Screen::Menu;
  Mode mode_ = Mode::Solo;
  int cursor_ = 0, pause_item_ = 0;
  bool quit_ = false, paused_ = false, driving_ = false;
  std::string typed_, message_;
  NetStatus status_;

  World world_{1, 0};
  std::vector<Action> log_;
  int match_id_ = 0, clock_ = 0, think_ = 0;
  bool thinking_ = false, thought_ = false;
  Aim aim_[2];
  bool auto_[2] = {false, false};  // whose weapons are picked by the game in this match
  std::string names_[2];
  int hold_x_ = 0, hold_y_ = 0, held_ = 0;
  uint32_t last_ = 0, spare_ = 0;
  bool started_ = false;

  Peer peer_;
  uint32_t nonce_ = 0, seed_ = 0, heard_ = 0, sent_ = 0;
  uint8_t match_ = 0;
  bool silent_ = false, send_now_ = false, gone_ = false;
  uint8_t hash_at_ = 0;
  uint32_t hash_ = 0;

  std::vector<Event> events_;
  std::vector<Sound> sounds_;
};

}  // namespace dirtduel
