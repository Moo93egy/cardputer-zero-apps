#include "game.h"

#include <algorithm>
#include <cstring>

namespace dirtduel {
namespace {

constexpr uint32_t kTickMs = 1000;  // the clock counts in 1/60 ms, so 60 ticks per second come out exactly
constexpr int kClock = Game::kTurnSeconds * 60;
constexpr uint32_t kSilentMs = 3000, kLobbyTimeoutMs = 5000;

std::string clean(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c >= 32 && c < 127 && out.size() < 10) out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  while (!out.empty() && out.front() == ' ') out.erase(0, 1);
  return out;
}

std::string name_in(const proto::Packet& p) {
  const std::string s = clean(std::string(p.name, strnlen(p.name, proto::kNameLen)));
  return s.empty() ? "Friend" : s;
}

}  // namespace

Game::Game(Transport& net, uint32_t seed, Settings settings)
    : net_(net), rng_(seed), settings_(std::move(settings)), ai_(seed ^ 0x5bd1e995u) {
  settings_.name = clean(settings_.name);
  if (settings_.name.empty()) settings_.name = "Player";
  settings_.level = std::clamp(settings_.level, 0, 2);
  world_ = World(rng_(), 0);  // the landscape behind the menu
}

std::string Game::menu_item(int i) const {
  switch (i) {
    case 0: return "Play the computer";
    case 1: return "Two players, one Zero";
    case 2: return "Host over Wi-Fi";
    case 3: return "Join over Wi-Fi";
    case 4: return settings_.auto_pick ? "Weapons: automatic" : "Weapons: pick by hand";
    case 5: return "Name: " + settings_.name;
    case 6: return settings_.sound ? "Sound: on" : "Sound: off";
    default: return "How to play";
  }
}

bool Game::mine(int p) const {
  switch (mode_) {
    case Mode::Local: return true;
    case Mode::Client: return p == 1;
    default: return p == 0;
  }
}

bool Game::picks_itself() const {
  return auto_[mode_ == Mode::Local ? world_.turn() : mode_ == Mode::Client ? 1 : 0];
}

int Game::seconds_left() const {
  const bool two = mode_ != Mode::Solo;
  if (!two || screen_ != Screen::Match || (world_.phase() != Phase::Aim && world_.phase() != Phase::Draft)) return -1;
  return std::max((clock_ + 59) / 60, 0);
}

int Game::winner() const {
  if (world_.score(0) == world_.score(1)) return -1;
  return world_.score(1) > world_.score(0) ? 1 : 0;
}

std::vector<Event> Game::take_events() {
  std::vector<Event> out;
  out.swap(events_);
  return out;
}

std::vector<Sound> Game::take_sounds() {
  std::vector<Sound> out;
  out.swap(sounds_);
  return out;
}

void Game::go(Screen s) {
  screen_ = s;
  cursor_ = 0;
  paused_ = false;
}

// --- Keys ----------------------------------------------------------------------

void Game::key(const ui::KeyEvent& e) {
  if (screen_ == Screen::Name) return type_name(e);
  const ui::Key k = ui::translate_navigation_key(e).key;
  if (screen_ == Screen::Match) return match_key(e);
  if (e.repeat && k != ui::Key::Up && k != ui::Key::Down) return;
  message_.clear();
  menu(k == ui::Key::Char && e.ch == ' ' ? ui::Key::Enter : k);
}

void Game::menu(ui::Key k) {
  if (k == ui::Key::Esc || k == ui::Key::Backspace) {
    if (screen_ == Screen::Menu) {
      if (k == ui::Key::Esc) quit_ = true;
      return;
    }
    play(Sound::Back);
    if (screen_ == Screen::Lobby) leave();
    return go(Screen::Menu);
  }
  const int items = screen_ == Screen::Menu ? kMenuItems : screen_ == Screen::Level ? 3 : 0;
  if (items && (k == ui::Key::Up || k == ui::Key::Down)) {
    cursor_ = (cursor_ + (k == ui::Key::Down ? 1 : items - 1)) % items;
    return play(Sound::Move);
  }
  if (k != ui::Key::Enter) return;
  play(Sound::Ok);
  if (screen_ == Screen::Help) return go(Screen::Menu);
  if (screen_ == Screen::Level) {
    settings_.level = cursor_;
    mode_ = Mode::Solo;
    names_[0] = settings_.name;
    names_[1] = "Computer";
    match_ = static_cast<uint8_t>(rng_() & 1);
    return begin(rng_());
  }
  if (screen_ == Screen::Lobby) {
    if (mode_ == Mode::Host && connected()) {
      ++match_;
      begin(seed_ + match_);
      send_now_ = true;
    }
    return;
  }
  switch (cursor_) {
    case 0:
      go(Screen::Level);
      cursor_ = settings_.level;
      break;
    case 1:
      mode_ = Mode::Local;
      names_[0] = settings_.name;
      names_[1] = "Guest";
      match_ = static_cast<uint8_t>(rng_() & 1);
      begin(rng_());
      break;
    case 2: open_net(Mode::Host); break;
    case 3: open_net(Mode::Client); break;
    case 4: settings_.auto_pick = !settings_.auto_pick; break;
    case 5:
      typed_ = settings_.name;
      go(Screen::Name);
      break;
    case 6: settings_.sound = !settings_.sound; break;
    default: go(Screen::Help); break;
  }
}

void Game::type_name(const ui::KeyEvent& e) {
  if (e.key == ui::Key::Esc || e.key == ui::Key::Enter) {
    if (e.repeat) return;
    if (e.key == ui::Key::Enter && !clean(typed_).empty()) settings_.name = clean(typed_);
    play(e.key == ui::Key::Enter ? Sound::Ok : Sound::Back);
    go(Screen::Menu);
    cursor_ = 5;
  } else if (e.key == ui::Key::Backspace) {
    if (!typed_.empty()) typed_.pop_back();
  } else if (e.key == ui::Key::Char && typed_.size() < 10 && e.ch >= 32 && e.ch < 127) {
    typed_ += e.ch;
  }
}

void Game::match_key(const ui::KeyEvent& e) {
  ui::Key k = ui::translate_navigation_key(e).key;
  if (k == ui::Key::Char && e.ch == ' ') k = ui::Key::Enter;
  const bool again = e.repeat && !(world_.phase() == Phase::Draft || k == ui::Key::Tab);
  if (paused_ || result()) {
    if (e.repeat) return;
    int& item = paused_ ? pause_item_ : cursor_;
    const int items = paused_ ? 3 : 2;
    const bool back = k == ui::Key::Up || k == ui::Key::Left, on = k == ui::Key::Down || k == ui::Key::Right;
    if (back || on) {
      item = (item + (on ? 1 : items - 1)) % items;
      return play(Sound::Move);
    }
    if (k == ui::Key::Esc) {
      play(Sound::Back);
      if (paused_) paused_ = false;
      else leave(), go(Screen::Menu);
      return;
    }
    if (k != ui::Key::Enter) return;
    play(Sound::Ok);
    if (paused_ && item == 0) paused_ = false;
    else if (paused_ && item == 1) settings_.sound = !settings_.sound;
    else if (!paused_ && item == 0) {
      if (gone_ || mode_ == Mode::Client) return play(Sound::Deny);  // the host starts the next match
      ++match_;
      begin(mode_ == Mode::Host ? seed_ + match_ : rng_());
      send_now_ = true;
    } else {
      leave();
      go(Screen::Menu);
    }
    return;
  }
  if (k == ui::Key::Esc) {
    if (e.repeat) return;
    if (driving_) driving_ = false;
    else paused_ = true, pause_item_ = 0;
    return play(Sound::Back);
  }
  if (again || !mine(world_.turn())) return;
  if (world_.phase() == Phase::Draft) {
    if (picks_itself()) return;
    if (e.key == ui::Key::Char && (e.ch | 0x20) == 'a') {  // the game picks the rest
      auto_[world_.turn()] = true;
      return play(Sound::Ok);
    }
    return pick_key(k);
  }
  if (world_.phase() == Phase::Aim) aim_key(e, k);
}

void Game::pick_key(ui::Key k) {
  int x = cursor_ % 5, y = cursor_ / 5;
  switch (k) {
    case ui::Key::Left: x = (x + 4) % 5; break;
    case ui::Key::Right: x = (x + 1) % 5; break;
    case ui::Key::Up: y = (y + 3) % 4; break;
    case ui::Key::Down: y = (y + 1) % 4; break;
    case ui::Key::Enter:
      play(act({Act::Pick, static_cast<uint8_t>(cursor_), 0, 0}) ? Sound::Ok : Sound::Deny);
      return;
    default: return;
  }
  cursor_ = y * 5 + x;
  play(Sound::Move);
}

void Game::aim_key(const ui::KeyEvent& e, ui::Key k) {
  const int p = world_.turn();
  const char c = e.key == ui::Key::Char ? static_cast<char>(e.ch | 0x20) : '\0';
  if (c == 'm') {
    driving_ = !driving_ && world_.moves(p) > 0;
    return play(driving_ || world_.moves(p) > 0 ? Sound::Move : Sound::Deny);
  }
  if (driving_ && (k == ui::Key::Left || k == ui::Key::Right)) {
    if (!act({Act::Drive, static_cast<uint8_t>(k == ui::Key::Right), 0, 0})) play(Sound::Deny);
    if (world_.moves(p) == 0) driving_ = false;
    return;
  }
  if (k == ui::Key::Tab || c == 'e' || c == 'q') {
    next_weapon(c == 'q' ? -1 : 1);
    return play(Sound::Move);
  }
  const int dx = (k == ui::Key::Right) - (k == ui::Key::Left), dy = (k == ui::Key::Down) - (k == ui::Key::Up);
  if (dx || dy) {
    nudge(dx, dy, 1);
    held_ = 0;
    return;
  }
  if (k == ui::Key::Enter) {
    driving_ = false;
    act({Act::Fire, static_cast<uint8_t>(aim_[p].weapon), static_cast<uint8_t>(aim_[p].angle),
         static_cast<uint8_t>(aim_[p].power)});
  }
}

void Game::nudge(int dx, int dy, int amount) {
  Aim& a = aim_[world_.turn()];
  const Aim before = a;
  a.angle = std::clamp(a.angle - dx * amount, 0, 180);
  a.power = std::clamp(a.power - dy * amount, 1, 100);
  if (a.angle != before.angle || a.power != before.power) play(Sound::Tick);
}

void Game::next_weapon(int dir) {
  const int p = world_.turn();
  int w = static_cast<int>(aim_[p].weapon);
  for (int i = 0; i < kWeapons; ++i) {
    w = (w + dir + kWeapons) % kWeapons;
    if (world_.owner(static_cast<Weapon>(w)) == p && !world_.used(static_cast<Weapon>(w))) break;
  }
  aim_[p].weapon = static_cast<Weapon>(w);
}

// --- The match -------------------------------------------------------------------

void Game::begin(uint32_t seed) {
  go(Screen::Match);
  world_ = World(seed, match_ & 1);
  log_.clear();
  events_.clear();
  ++match_id_;
  for (int p = 0; p < 2; ++p) auto_[p] = settings_.auto_pick && mine(p);
  aim_[0] = {60, 60, Weapon::Popper};
  aim_[1] = {120, 60, Weapon::Popper};
  clock_ = kClock;
  think_ = 0;
  thinking_ = thought_ = driving_ = gone_ = false;
  hash_at_ = 0;
  hash_ = world_.hash();
}

bool Game::act(const Action& a) {
  const int p = world_.turn();
  if (!world_.apply(a)) return false;
  log_.push_back(a);
  if (a.act != Act::Drive) clock_ = kClock;
  if (a.act == Act::Fire) aim_[p] = {a.b, a.c, static_cast<Weapon>(a.a)};
  if (world_.phase() == Phase::Aim) {
    for (int i = 0; i < 2; ++i) {  // aim with a weapon the player has
      if (world_.owner(aim_[i].weapon) == i) continue;
      for (int w = kWeapons - 1; w >= 0; --w) {
        if (world_.owner(static_cast<Weapon>(w)) == i) aim_[i].weapon = static_cast<Weapon>(w);
      }
    }
  }
  if (!world_.busy()) {
    hash_at_ = static_cast<uint8_t>(log_.size());
    hash_ = world_.hash();
  }
  thinking_ = thought_ = false;
  think_ = 0;
  send_now_ = true;
  return true;
}

// Picks at random, quickly, but slow enough to see who gets what. To the other device these are picks
// like any other.
void Game::auto_pick() {
  if (++think_ < 6) return;
  if (act(ai_.pick(world_, Level::Normal))) play(Sound::Move);
}

// The computer waits a moment, thinks, turns its barrel, and fires.
void Game::computer() {
  const Level level = static_cast<Level>(settings_.level);
  if (world_.phase() == Phase::Draft) {
    if (auto_[0]) return auto_pick();
    if (++think_ < 35) return;
    const Action a = ai_.pick(world_, level);
    if (act(a)) play(Sound::Move);
    return;
  }
  if (!thinking_) {
    if (world_.buried(1) && world_.moves(1) > 0 && ++think_ > 30) {
      act({Act::Drive, static_cast<uint8_t>(rng_() & 1), 0, 0});
      return;
    }
    if (world_.buried(1) && world_.moves(1) > 0) return;
    ai_.start(world_, level);
    thinking_ = true;
    think_ = 0;
    return;
  }
  ++think_;
  if (!thought_) {
    thought_ = ai_.think(6);
    return;
  }
  const Action& goal = ai_.choice();
  Aim& a = aim_[1];
  a.weapon = static_cast<Weapon>(goal.a);
  if (think_ & 1) return;
  const auto step = [](int& v, int to) {
    const int d = to - v, s = std::abs(d) > 24 ? 3 : 1;
    v += d > 0 ? std::min(s, d) : -std::min(s, -d);
    return d == 0;
  };
  const bool there = step(a.angle, goal.b) & step(a.power, goal.c);
  if (there && think_ > 50) act(goal);
}

void Game::tick() {
  if (screen_ != Screen::Match) return;
  const bool net = mode_ == Mode::Host || mode_ == Mode::Client;
  if (paused_ && !net) return;
  if (world_.busy()) {
    world_.tick();
    if (!world_.busy()) {  // the turn is over
      hash_at_ = static_cast<uint8_t>(log_.size());
      hash_ = world_.hash();
      clock_ = kClock;
      const Aim keep = aim_[world_.turn()];
      if (world_.phase() == Phase::Aim && world_.used(keep.weapon)) next_weapon(1);
      if (world_.phase() == Phase::Over) {
        cursor_ = 0;
        const int w = winner();
        play(w >= 0 && !mine(w) ? Sound::Lose : Sound::Win);
      }
      send_now_ = true;
    }
  } else if (world_.phase() != Phase::Over) {
    const int p = world_.turn();
    if (mode_ == Mode::Solo && p == 1) {
      computer();
    } else if (world_.phase() == Phase::Draft && auto_[p]) {
      auto_pick();
    } else if (mode_ != Mode::Solo) {
      if (clock_ > 0) --clock_;
      if (mine(p) && clock_ > 0 && clock_ <= 300 && clock_ % 60 == 0) play(Sound::Tick);
      if (mine(p) && clock_ == 0) {
        driving_ = false;
        if (world_.phase() == Phase::Draft) act(ai_.pick(world_, Level::Easy));
        else act({Act::Fire, static_cast<uint8_t>(aim_[p].weapon), static_cast<uint8_t>(aim_[p].angle),
                  static_cast<uint8_t>(aim_[p].power)});
      }
    }
    // A held key turns the barrel, faster after a while.
    if (!paused_ && !driving_ && world_.phase() == Phase::Aim && mine(p) && p == world_.turn() && (hold_x_ || hold_y_)) {
      ++held_;
      if (held_ > 70 || (held_ > 18 && held_ % 3 == 0)) nudge(hold_x_, hold_y_, 1);
    } else {
      held_ = 0;
    }
  }
  sounds_of(world_.events);
  events_.insert(events_.end(), world_.events.begin(), world_.events.end());
  world_.events.clear();
}

void Game::sounds_of(const std::vector<Event>& events) {
  for (const Event& e : events) {
    switch (e.kind) {
      case Event::Kind::Fire: play(Sound::Fire); break;
      case Event::Kind::Blast: play(e.r > 18 ? Sound::BigBoom : Sound::Boom); break;
      case Event::Kind::Bounce: play(Sound::Bounce); break;
      case Event::Kind::Dirt: play(Sound::Dirt); break;
      case Event::Kind::Beam: play(Sound::Beam); break;
      case Event::Kind::Split: play(Sound::Split); break;
      case Event::Kind::Burn: play(Sound::Burn); break;
      case Event::Kind::Swap: play(Sound::Swap); break;
      case Event::Kind::Drive: play(Sound::Drive); break;
      default: break;
    }
  }
}

void Game::update(uint32_t now) {
  if (!started_) last_ = now, started_ = true;
  receive(now);
  spare_ = std::min(spare_ + (now - last_) * 60, 6 * kTickMs);  // after a stall, do not rush
  last_ = now;
  while (spare_ >= kTickMs) {
    spare_ -= kTickMs;
    tick();
  }
  if (mode_ != Mode::Host && mode_ != Mode::Client) return;
  if (screen_ != Screen::Lobby && screen_ != Screen::Match) return;
  silent_ = connected() && now - heard_ > kSilentMs;
  if (screen_ == Screen::Lobby && connected() && now - heard_ > kLobbyTimeoutMs) {
    peer_ = {};
    silent_ = false;
  }
  if (send_now_ || now - sent_ >= (connected() ? 100u : 700u)) {
    sent_ = now;
    send_now_ = false;
    if (connected()) send(proto::Type::State);
    else if (mode_ == Mode::Client && screen_ == Screen::Lobby) send(proto::Type::Join);
  }
}

// --- The other player ---------------------------------------------------------------

void Game::open_net(Mode mode) {
  std::string error;
  if (!net_.open(error)) {
    message_ = error;
    return play(Sound::Deny);
  }
  mode_ = mode;
  peer_ = {};
  match_ = 0;
  silent_ = false;
  nonce_ = mode == Mode::Client ? rng_() | 1u : 0;
  seed_ = rng_();
  go(Screen::Lobby);
}

void Game::close_net(const std::string& why) {
  net_.close();
  peer_ = {};
  mode_ = Mode::Solo;
  go(Screen::Menu);
  message_ = why;
}

void Game::leave() {
  if (mode_ != Mode::Host && mode_ != Mode::Client) return;
  if (connected()) {
    for (int i = 0; i < 3; ++i) send(proto::Type::Leave);
  }
  net_.close();
  peer_ = {};
  mode_ = Mode::Solo;
}

void Game::send(proto::Type type) {
  proto::Packet p;
  p.type = static_cast<uint8_t>(type);
  p.nonce = nonce_;
  settings_.name.copy(p.name, proto::kNameLen - 1);
  p.seed = seed_;
  p.match = match_;
  const Aim& a = aim_[mode_ == Mode::Client ? 1 : 0];
  p.angle = static_cast<uint8_t>(a.angle);
  p.power = static_cast<uint8_t>(a.power);
  p.weapon = static_cast<uint8_t>(a.weapon);
  p.hash_at = hash_at_;
  p.hash = hash_;
  p.count = static_cast<uint8_t>(std::min(log_.size(), proto::kMaxActions));
  if (screen_ != Screen::Match) p.count = 0;
  std::copy_n(log_.begin(), p.count, p.actions);
  if (type == proto::Type::Join) net_.broadcast(&p, sizeof(p));
  else net_.send(peer_, &p, sizeof(p));
}

void Game::receive(uint32_t now) {
  if (mode_ != Mode::Host && mode_ != Mode::Client) return;
  proto::Packet p;
  Peer from;
  int n;
  for (int i = 0; i < 64 && (n = net_.receive(from, &p, sizeof(p))) >= 0; ++i) {
    if (n < 4 || p.magic[0] != 'D' || p.magic[1] != 'D') continue;
    const proto::Type type = static_cast<proto::Type>(p.type);
    if (p.version != kRulesVersion) {
      // The start of the packet stays the same in all versions, so both sides can say what is wrong.
      if (screen_ == Screen::Lobby && !connected()) message_ = "The other player needs the same version.";
      if (type == proto::Type::Join && mode_ == Mode::Host && !connected()) {
        proto::Packet answer;
        answer.type = static_cast<uint8_t>(proto::Type::State);
        net_.send(from, &answer, sizeof(answer));
      }
      continue;
    }
    if (n != static_cast<int>(sizeof(p)) || p.count > proto::kMaxActions) continue;
    if (type == proto::Type::Join) {
      if (mode_ != Mode::Host || !p.nonce) continue;
      const bool same = connected() && peer_.ip == from.ip && peer_.port == from.port;
      if (!connected() || (same && screen_ == Screen::Lobby)) {
        if (screen_ != Screen::Lobby) continue;
        if (!connected()) play(Sound::Ok);
        peer_ = from;
        nonce_ = p.nonce;
        message_.clear();
      }
      if (peer_.ip != from.ip || peer_.port != from.port || nonce_ != p.nonce) continue;
      names_[0] = settings_.name;
      names_[1] = name_in(p);
      heard_ = now;
      send_now_ = true;
      continue;
    }
    if (p.nonce != nonce_ || !nonce_) continue;
    if (!connected() && mode_ == Mode::Client && type == proto::Type::State) {
      peer_ = from;
      play(Sound::Ok);
      message_.clear();
    }
    if (!connected() || peer_.ip != from.ip || peer_.port != from.port) continue;
    heard_ = now;
    if (type == proto::Type::Leave) {
      if (result()) {  // the result stays on the screen
        net_.close();
        peer_ = {};
        gone_ = true;
        silent_ = false;
      } else {
        close_net(name_in(p) + " left the game.");
      }
      return;
    }
    if (type == proto::Type::State) on_state(p);
    if (mode_ != Mode::Host && mode_ != Mode::Client) return;
  }
}

void Game::on_state(const proto::Packet& p) {
  const int other = mode_ == Mode::Client ? 0 : 1;
  names_[other] = name_in(p);
  names_[1 - other] = settings_.name;
  if (mode_ == Mode::Client && p.match != match_ && p.match != 0) {
    match_ = p.match;
    seed_ = p.seed;
    begin(seed_ + match_);
    play(Sound::Ok);
  }
  if (p.match != match_ || screen_ != Screen::Match) return;
  // Play the actions we do not have yet, one after the other, when the battlefield is quiet.
  while (!world_.busy() && log_.size() < p.count) {
    if (mine(world_.turn()) || !act(p.actions[log_.size()])) {
      return close_net("The two games no longer agree. Please start again.");
    }
  }
  if (!world_.busy() && p.hash_at == hash_at_ && p.count == log_.size() && p.hash != hash_) {
    return close_net("The two games no longer agree. Please start again.");
  }
  if (world_.phase() == Phase::Aim && world_.turn() == other) {
    aim_[other].angle = std::min<int>(p.angle, 180);
    aim_[other].power = std::clamp<int>(p.power, 1, 100);
    if (p.weapon < kWeapons && world_.owner(static_cast<Weapon>(p.weapon)) == other) {
      aim_[other].weapon = static_cast<Weapon>(p.weapon);
    }
  }
}

}  // namespace dirtduel
