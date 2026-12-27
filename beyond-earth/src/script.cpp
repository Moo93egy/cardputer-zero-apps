#include "script.h"

#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

#include "core/log.h"

namespace beyond {

using ui::Key;
using ui::KeyEvent;

Script::Script(const std::string& path) : rng_(1) {
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line[0] != '#') lines_.push_back(line);
  }
  const char* d = std::getenv("BEYOND_SHOT_DIR");
  shot_dir_ = d && *d ? d : ".";
}

bool Script::tick(uint32_t now, std::vector<KeyEvent>& keys, platform::Platform& plat, be_game_t& game, bev_nav_t& nav) {
  if (static_cast<int32_t>(now - wait_until_) < 0) return true;
  if (monkey_left_ > 0) {
    static const Key pool[] = {Key::Up, Key::Down, Key::Left, Key::Right, Key::Enter, Key::Enter, Key::Enter, Key::Tab, Key::Char};
    KeyEvent k;
    k.key = pool[rng_() % (sizeof(pool) / sizeof(pool[0]))];
    if (rng_() % 12 == 0 && nav.depth) k.key = Key::Esc;
    if (k.key == Key::Char) k.ch = "hrm 1234"[rng_() % 8];
    keys.push_back(k);
    --monkey_left_;
    wait_until_ = now + 5;
    return true;
  }
  if (pc_ >= lines_.size()) return false;
  std::istringstream ss(lines_[pc_++]);
  std::string cmd;
  ss >> cmd;
  if (cmd == "key") {
    static const std::map<std::string, Key> names = {
        {"up", Key::Up},       {"down", Key::Down},   {"left", Key::Left}, {"right", Key::Right},
        {"enter", Key::Enter}, {"esc", Key::Esc},     {"tab", Key::Tab},
    };
    std::string n;
    while (ss >> n) {
      const auto it = names.find(n);
      if (it != names.end()) keys.push_back(KeyEvent{it->second, 0, false});
      else keys.push_back(KeyEvent{Key::Char, n == "space" ? ' ' : n[0], false});
    }
    wait_until_ = now + 200;
  } else if (cmd == "wait") {
    int ms = 0;
    ss >> ms;
    wait_until_ = now + static_cast<uint32_t>(ms);
  } else if (cmd == "shot") {
    std::string n;
    ss >> n;
    if (!plat.snapshot(shot_dir_ + "/" + n + ".ppm")) log::warn("script: snapshot %s failed", n.c_str());
  } else if (cmd == "new") {
    int era = 0, map = 0, rivals = 0;
    uint32_t seed = 1;
    ss >> era >> map >> rivals >> seed;
    be_init_world(&game, seed, era, map, rivals);
    nav.depth = 0;
    nav.sel[0] = 0;
    nav.help_open = false;
    nav.help_seen = ~0u;
  } else if (cmd == "play") {
    int months = 0;
    ss >> months;
    const char* msg = nullptr;
    const auto answer = [&] {
      if (game.decision && !be_act_decide(&game, 0, &msg)) be_act_decide(&game, 1, &msg);
    };
    for (int i = 0; i < months && !game.game_over; ++i) {
      answer();
      if (game.ext.ended == 1) game.ext.ended = 2;  // keep playing
      be_act_space(&game, &msg);
      be_step(&game);
    }
    answer();
    log::info("script: year %d, launches %d, moon %d, mars %d", game.year, game.launches, game.moon_city, game.mars_city);
    game.ach_new = 0;
  } else if (cmd == "stage") {  // set a scene that is hard to reach by hand
    std::string n;
    ss >> n;
    game.decision = BE_D_NONE;
    if (n == "battle") {
      int to = nav.arg[nav.depth], from = -1;  // the town on the screen, unless a number is given
      if (int t; ss >> t) to = t;
      for (int i = 0; i < BE_CITIES; ++i)
        if (game.city[i].used && game.city[i].owner != game.city[to].owner && game.city[i].site == BE_SITE_EARTH && from < 0) from = i;
      if (from < 0) return true;
      game.nation[game.city[from].owner].war |= static_cast<uint8_t>(1u << game.city[to].owner);
      game.nation[game.city[to].owner].war |= static_cast<uint8_t>(1u << game.city[from].owner);
      game.ext.battle[0] = {static_cast<uint8_t>(from), static_cast<uint8_t>(to), game.city[from].owner, 3};
      game.ext.burn[to] = 5;
    } else if (n == "ending") {  // be_end_t
      int e = 1;
      ss >> e;
      game.ext.ended = 1;
      game.ext2.ending = static_cast<uint8_t>(e);
      game.ext2.won |= static_cast<uint8_t>(1u << (e - 1));
      for (int i = 0; e == BE_END_CONQUEST && i < BE_CITIES; ++i)
        if (game.city[i].used) game.city[i].owner = BE_PLAYER;
      nav.depth = 0;
      bev_check_run(&nav, &game);
    } else if (n == "ask") {  // be_decision_t, d_a
      int d = 0, a = 0;
      ss >> d >> a;
      game.decision = static_cast<uint8_t>(d);
      game.d_a = static_cast<uint8_t>(a);
    } else if (n == "age") {
      int a = 0;
      ss >> a;
      game.ext4.age = static_cast<uint8_t>(a);
      game.ext4.age_left = 200;
    } else if (n == "fall") {
      game.game_over = true;
    } else if (n == "tale") {
      game.decision = BE_D_TALE;
    }
  } else if (cmd == "monkey") {
    unsigned seed = 1;
    ss >> monkey_left_ >> seed;
    rng_.seed(seed);
  }
  return true;
}

}  // namespace beyond
