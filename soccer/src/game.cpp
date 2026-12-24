#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "audio.h"
#include "device.h"

namespace zk {
namespace {

constexpr Color kWhite{255, 255, 255, 255}, kGold{255, 216, 74, 255}, kSoft{190, 204, 226, 255};
constexpr Color kPanel{10, 18, 38, 215}, kBlue{58, 130, 246, 255}, kGreen{74, 222, 128, 255}, kRed{240, 82, 82, 255};
constexpr Color kSecond{124, 200, 255, 255};  // the second player on this device; the first is gold
constexpr const char* kLevels[] = {"Easy", "Normal", "Hard"};
constexpr const char* kSkies[] = {"Day", "Night", "Rain"};
constexpr size_t kPast = 270;  // steps kept for the replay
constexpr float kReplaySpeed = .55f;
constexpr int kReplayCut = 75;  // steps of the celebration that the replay leaves out

std::string number(int n) { return std::to_string(n); }

int turn(int value, int by, int count) { return (value + by + count) % count; }

std::string minutes(const Match& m) {
  if (m.phase == Phase::Shootout || (m.phase == Phase::FullTime && m.half > 1)) return "Pens";
  const float length = m.half < 2 ? 45 : 15, shown = (m.half < 2 ? 45.f * m.half : 90.f) + length * m.clock / (m.half < 2 ? kHalfTime : kGoldenTime);
  return number(std::min(static_cast<int>(shown) + 1, static_cast<int>((m.half < 2 ? 45 * m.half : 90) + length))) + "'";
}

}  // namespace

const char* Game::player_name(int player) const { return kTeams[teams_[side_of(player)]].players[player % kTeam]; }

std::string Settings::save() const {
  std::ostringstream out;
  out << "team " << team << "\nrival " << rival << "\nlevel " << level << "\nweather " << weather << "\nsound " << sound << "\ntv " << tv
      << "\ntv_sound " << tv_sound << "\nrumble " << rumble << "\n";
  for (int i = 0; i < kStyles; ++i) out << "preset" << i << " " << preset[i] << "\nown" << i << " " << to_number(own[i]) << "\n";
  return out.str() + cup.save();
}

void Settings::load(const std::string& text) {
  std::istringstream in(text);
  std::string name;
  int value = 0;
  cup = {};
  while (in >> name >> value) {
    cup.load(name, value);
    if (name == "team" && value >= 0 && value < kTeamCount) team = value;
    if (name == "rival" && value >= 0 && value < kTeamCount) rival = value;
    if (name == "level" && value >= 0 && value < 3) level = value;
    if (name == "weather" && value >= 0 && value < 3) weather = value;
    if (name == "sound") sound = value != 0;
    if (name == "tv") tv = value != 0;
    if (name == "tv_sound") tv_sound = value != 0;
    if (name == "rumble") rumble = value != 0;
    for (int i = 0; i < kStyles; ++i) {
      if (name == "preset" + number(i) && value >= 0 && value <= kOwn) preset[i] = value;
      if (name == "own" + number(i) && value >= 0) own[i] = to_buttons(value);
    }
  }
  if (rival == team) rival = turn(team, 1, kTeamCount);
  cup.check();
}

Game::Game(uint32_t seed, const Settings& settings, Link* link) : set_(settings), seed_(seed), link_(link) {
  past_.reserve(2 * kPast);
  audio::enable(set_.sound);
  demo();
}

void Game::go(Screen s) {
  screen_ = s;
  item_ = 0;
  since_ = 0;
  if (s == Screen::Title) duo_ = false;
}

int Game::asked() const { return duo_ && screen_ == Screen::Mine ? hands_[0].pad : duo_ && screen_ == Screen::Theirs ? hands_[1].pad : pad_; }

std::string Game::hint(const char* keys, const char* buttons) const {
  static constexpr char kLetters[] = "ABX";
  const int pad = asked();
  if (pad < 0) return keys;
  std::string out;
  for (const char* p = buttons; *p; ++p) {
    const char* const found = p[1] == ':' && (p == buttons || p[-1] == ' ') ? std::strchr(kLetters, *p) : nullptr;
    // A means yes on copies of the NES controller, and it is the right one.
    if (found) out += button_name(pad, pad == kRetroStyle && *p != 'X' ? (*p == 'A' ? kRight : kBottom) : static_cast<int>(found - kLetters));
    else out += *p;
  }
  return out;
}

std::string Game::label(Action a) const { return button_for(set_.buttons(std::max(pad_, 0)), std::max(pad_, 0), a); }

void Game::set_pad(const Pad* pad) {
  pad_ = pad ? static_cast<int>(pad->style()) : -1;
  if (duo_) return;
  hands_[0].pad = pad_;
  hands_[0].x = hands_[0].y = 0;
  if (pad) pad->stick(hands_[0].x, hands_[0].y);
}

void Game::set_controllers(const std::vector<Controller>& all) {
  if (!duo_) return;
  for (Hand& h : hands_) {
    if (h.source <= kKeyboards) continue;
    const auto at = std::find_if(all.begin(), all.end(), [&h](const Controller& c) { return c.source == h.source; });
    if (at == all.end()) h = {};  // unplugged, or its battery is empty
    else h.pad = static_cast<int>(at->pad->style()), at->pad->stick(h.x, h.y);
  }
}

void Game::shake(int side, float force, int ms) {
  Rumble& r = rumble_[duo_ ? side : 0];
  if (set_.rumble && force >= r.force) r = {force, ms, duo_ ? hands_[side].source : kLastUsed};
}

// Shirts for the chosen teams. The second team changes if both look alike.
void Game::dress() {
  const Team &a = kTeams[teams_[0]], &b = kTeams[teams_[1]];
  look_.team[0] = teams_[0], look_.team[1] = teams_[1];
  look_.me = me_;
  look_.kits[0] = a.home;
  look_.kits[1] = clash(a.home, b.home) ? b.away : b.home;
  constexpr Kit kKeepers[4] = {{0x3DC76D, 0x1F3D33, 0x3DC76D}, {0xF7C52A, 0x2A2A30, 0xF7C52A}, {0xF08030, 0x2A2A30, 0xF08030}, {0xB46CF0, 0x2A2440, 0xB46CF0}};
  for (int s = 0; s < 2; ++s)
    for (const Kit& k : kKeepers)
      if (!clash(look_.kits[0], k) && !clash(look_.kits[1], k) && (s == 0 || !clash(look_.keepers[0], k))) {
        look_.keepers[s] = k;
        break;
      }
  m_.stats[0] = stats_of(a), m_.stats[1] = stats_of(b);
}

void Game::reset_match() {
  phase_ = m_.phase;
  replay_ = -1;
  replayed_ = false;
  past_.clear();
  banner_ = {};
  left_ = 0;
}

// The computer plays both sides behind the menus.
void Game::demo() {
  demo_ = true;
  cup_match_ = false;
  online_ = false;
  me_ = 0;
  teams_[0] = set_.team, teams_[1] = set_.rival;
  look_.weather = static_cast<Weather>(set_.weather);
  m_ = Match{};
  m_.cpu[0] = m_.cpu[1] = true;
  m_.level[0] = m_.level[1] = Level::Normal;
  dress();
  start_match(m_, seed_ = seed_ * 1664525u + 1013904223u);
  reset_match();
}

void Game::kick_off() {
  begin(set_.team, set_.rival, set_.level, set_.weather, false);
  announce("", kTeams[teams_[0]].name + std::string("  -  ") + kTeams[teams_[1]].name, kWhite, 2.2f);
}

// A match against the computer, or of two players on this device.
void Game::begin(int mine, int theirs, int level, int weather, bool draws) {
  demo_ = online_ = cup_match_ = false;
  me_ = 0;
  teams_[0] = mine, teams_[1] = theirs;
  look_.weather = static_cast<Weather>(weather);
  m_ = Match{};
  m_.cpu[0] = false, m_.cpu[1] = !duo_;
  m_.level[0] = Level::Normal;
  m_.level[1] = duo_ ? Level::Normal : static_cast<Level>(level);
  m_.draws = draws;
  dress();
  start_match(m_, seed_ = seed_ * 1664525u + 1013904223u);
  reset_match();
  hint_ = 7;
  cheer_ = .6f;
  go(Screen::Match);
}

// --- The cup ------------------------------------------------------------------------

void Game::open_cup() {
  if (!demo_) demo();
  for_cup_ = true, giving_up_ = false;
  cup_page_ = set_.cup.knockout() ? kCupGroups : set_.cup.me / 4;
  go(set_.cup.running ? Screen::Cup : Screen::Mine);
}

void Game::cup_kick_off() {
  const Cup& cup = set_.cup;
  // The sky changes from match to match; the final is at night.
  const int weather = cup.round == kCupRounds - 1 ? static_cast<int>(Weather::Night) : (cup.round + cup.me) % 3;
  begin(cup.team[cup.me], cup.my_rival(), cup.level, weather, !cup.knockout());
  cup_match_ = true;
  announce(cup.knockout() ? round_name(cup.round) : "", kTeams[teams_[0]].name + std::string("  -  ") + kTeams[teams_[1]].name, kWhite, 2.6f);
}

void Game::key_cup(int dx, bool ok, bool esc, bool give_up) {
  const bool sure = giving_up_;
  giving_up_ = false;
  if (dx) cup_page_ = turn(cup_page_, dx, kCupGroups + 1);
  if (esc) {
    if (!sure) go(Screen::Title), item_ = 1;
  } else if (set_.cup.round >= kCupRounds) {
    if (ok) set_.cup = {}, open_cup();
  } else if (give_up) {
    if (sure) set_.cup = {}, open_cup();
    else giving_up_ = true;
  } else if (ok && !sure) {
    cup_kick_off();
  }
}

// --- Two devices --------------------------------------------------------------------

void Game::open_lobby() {
  if (!demo_) demo();
  std::string error;
  if (!link_->browse(error)) notice_ = error;
  go(Screen::Lobby);
}

void Game::online_kick_off() {
  demo_ = false;
  online_ = true;
  me_ = link_->hosting() ? 0 : 1;
  teams_[0] = link_->team(0), teams_[1] = link_->team(1);
  look_.weather = static_cast<Weather>(link_->weather());
  m_ = link_->game().now();
  dress();
  reset_match();
  hint_ = 7;
  cheer_ = .6f;
  go(Screen::Match);
  announce("", kTeams[teams_[0]].name + std::string("  -  ") + kTeams[teams_[1]].name, kWhite, 2.2f);
}

void Game::watch_link() {
  link_->update(clock_);
  if (const std::string why = link_->take_problem(); !why.empty()) {
    notice_ = why;
    if (screen_ == Screen::Result) return;  // let them read the result first
    if (online_ || screen_ == Screen::Lobby || screen_ == Screen::Room) open_lobby();
    return;
  }
  const bool any = !link_->found().empty();
  if (screen_ == Screen::Lobby && any && !found_any_ && item_ == 0) item_ = 1;  // most likely the one to join
  found_any_ = any;
  if (screen_ == Screen::Lobby && link_->state() == Link::State::Room) {
    notice_.clear();
    link_->choose(set_.team, false);
    link_->set_weather(set_.weather);
    go(Screen::Room);
    audio::play(Sfx::Whistle, .3f);
  }
  if (screen_ == Screen::Room) {  // both teams already play behind the menu
    const int first = link_->hosting() ? set_.team : link_->theirs().team, second = link_->hosting() ? link_->theirs().team : set_.team;
    if (teams_[0] != first || teams_[1] != second) teams_[0] = first, teams_[1] = second, dress();
    look_.weather = static_cast<Weather>(link_->weather());
  }
  if (link_->begins()) online_kick_off();
}

void Game::online(float dt, const Held& held) {
  if (link_->state() != Link::State::Playing) return;
  Rollback& g = link_->game();
  const Input keys = screen_ == Screen::Match ? read_keys(held, hands_[0], me_) : Input{};
  left_ += dt;
  while (left_ >= kDt * .5f) {
    left_ -= kDt;
    if (g.should_wait()) continue;
    if (!g.step(keys)) left_ = 0;
  }
  // Goals, whistles and the replay follow the steps that can no longer change.
  while (const Match* m = g.next_final()) {
    if (replay_ >= 0 && m->phase != Phase::Goal) replay_ = -1, past_.clear();
    if (replay_ < 0) {
      if (past_.size() >= 2 * kPast) past_.erase(past_.begin(), past_.begin() + kPast);
      past_.push_back(*m);
      past_.back().events = 0;
    }
    listen(*m);
    if (m->phase == Phase::Goal && !replayed_ && m->timer > 2.2f && past_.size() > 200) start_replay();
    if (m->phase == Phase::FullTime && m->timer > 2.5f && screen_ != Screen::Result) {
      go(Screen::Result);
      banner_.t = 99;
    }
  }
  m_ = g.now();
}

void Game::announce(const std::string& big, const std::string& small, Color c, float seconds) {
  banner_ = {big, small, c, 0, seconds};
}

// --- Keys --------------------------------------------------------------------------

// Two players: whoever presses a button gets a free place. The keyboard makes room for a controller.
bool Game::key_join(unsigned code, int source) {
  if (source > kKeyboards ? code < key::kSouth || code > key::kStart : code != key::kEnter && code != key::kSpace && code != key::kK) return false;
  int place = -1;
  for (int i = 1; i >= 0; --i) {
    if (hands_[i].source == source) return false;
    if (hands_[i].source == kNoSource || (source > kKeyboards && place < 0 && hands_[i].source == kKeyboards)) place = i;
  }
  if (place < 0) return false;
  hands_[place] = {};
  hands_[place].source = source;
  if (source > kKeyboards) hands_[place].pad = pad_;
  shake(place, .5f, 150);
  audio::play(Sfx::Ok);
  if (!demo_ && places_taken()) go(Screen::Pause);
  return true;
}

void Game::key(unsigned code, int source) {
  int dx = 0, dy = 0;
  bool ok = false, esc = false, weather = false, pause = false;
  if (screen_ == Screen::Buttons && asking_ >= 0) return key_buttons(code, 0, 0, false, code == key::kEsc || code == key::kStart);
  if (pad_ == kRetroStyle && screen_ != Screen::Match) {  // A means yes on these, and it is the right one
    if (code == key::kSouth) code = key::kEast;
    else if (code == key::kEast) code = key::kSouth;
  }
  if (screen_ == Screen::Join && key_join(code, source)) return;
  if (duo_ && (screen_ == Screen::Mine || screen_ == Screen::Theirs) && source == hands_[screen_ == Screen::Mine].source) return;  // the other one chooses now
  switch (code) {
    case key::kF: case key::kUp: dy = -1; break;
    case key::kX: case key::kDown: dy = 1; break;
    case key::kZ: case key::kLeft: dx = -1; break;
    case key::kC: case key::kRight: dx = 1; break;
    case key::kEnter: case key::kSpace: case key::kK: case key::kSouth: ok = true; break;
    case key::kEsc: case key::kBackspace: esc = pause = true; break;
    case key::kEast: esc = true; break;
    case key::kStart: (screen_ == Screen::Match || screen_ == Screen::Pause ? esc : ok) = true, pause = true; break;
    case key::kL: case key::kWest: weather = true; break;
    default: return;
  }
  if (weather && screen_ != Screen::Room && screen_ != Screen::Cup) return;
  if (screen_ == Screen::Result && since_ < .8f) return;  // still playing in the fingers
  if (screen_ == Screen::Match) {
    if (replay_ >= 0) {
      if (ok || esc) replay_ = -1;
    } else if (pause) {
      go(Screen::Pause);
      audio::play(Sfx::Ok);
    }
    return;
  }
  audio::play(ok || esc ? Sfx::Ok : Sfx::Move);
  switch (screen_) {
    case Screen::Title:
      item_ = turn(item_, dy, 7);
      if (!ok) break;
      if (item_ == 0) for_cup_ = false, go(Screen::Mine);
      else if (item_ == 1) open_cup();
      else if (item_ == 2) {
        for_cup_ = false, duo_ = true;
        hands_[0] = hands_[1] = {};
        go(Screen::Join);
        if (source > kKeyboards) key_join(key::kSouth, source);  // the first player is already there
      } else if (item_ == 3 && link_) notice_.clear(), open_lobby();
      else if (item_ == 4) back_ = Screen::Title, page_ = pad_ >= 0, go(Screen::Help);
      else if (item_ == 5) back_ = Screen::Title, go(Screen::Setup);
      else if (item_ == 6) quit_ = true;
      break;
    case Screen::Mine:
    case Screen::Theirs: {
      const bool mine = screen_ == Screen::Mine;
      if (esc) {
        go(!mine ? Screen::Mine : duo_ ? Screen::Join : Screen::Title);
        break;
      }
      int& team = mine ? set_.team : set_.rival;
      const int other = mine ? -1 : set_.team;
      if (dx || dy) {
        int group = turn(team / kTeamsPerGroup, dx, kGroupCount), row = turn(team % kTeamsPerGroup, dy, kTeamsPerGroup);
        if (group * kTeamsPerGroup + row == other) row = turn(row, dy ? dy : 1, kTeamsPerGroup);
        team = group * kTeamsPerGroup + row;
        if (set_.rival == set_.team) set_.rival = turn(set_.team, 1, kTeamCount);
        teams_[0] = set_.team, teams_[1] = set_.rival;
        dress();
      }
      if (ok) go(mine && !for_cup_ ? Screen::Theirs : Screen::Options);
      break;
    }
    case Screen::Options:
      if (esc) {
        go(for_cup_ ? Screen::Mine : Screen::Theirs);
        break;
      }
      item_ = turn(item_, dy, for_cup_ || duo_ ? 2 : 3);
      if (item_ == 0 && !duo_) set_.level = turn(set_.level, dx, 3);
      if (ok && for_cup_) {
        set_.cup.start(set_.team, set_.level, seed_ = seed_ * 1664525u + 1013904223u);
        open_cup();
        break;
      }
      if (item_ == !duo_ && !for_cup_) set_.weather = turn(set_.weather, dx, 3), look_.weather = static_cast<Weather>(set_.weather);
      if (ok) kick_off();
      break;
    case Screen::Pause:
      if (esc) {
        go(Screen::Match);
        break;
      }
      item_ = turn(item_, dy, 4);
      if (!ok) break;
      if (item_ == 0) go(Screen::Match);
      else if (item_ == 1) back_ = Screen::Pause, page_ = pad_ >= 0, go(Screen::Help);
      else if (item_ == 2) back_ = Screen::Pause, go(Screen::Setup);
      else {
        if (online_) link_->leave();
        if (cup_match_) open_cup();  // it can be played again
        else demo(), go(Screen::Title);
      }
      break;
    case Screen::Result:
      if (cup_match_) {
        if (ok || esc) open_cup();
        break;
      }
      item_ = turn(item_, dy, online_ ? 2 : 3);
      if (esc) item_ = online_ ? 1 : 2, ok = true;
      if (!ok) break;
      if (online_) {
        if (item_ == 1) {
          link_->leave();
          demo(), go(Screen::Title);
        } else if (link_->state() == Link::State::Playing) {
          link_->back_to_room();
          demo(), go(Screen::Room);
        } else {
          open_lobby();
        }
        break;
      }
      if (item_ == 0) kick_off();
      else if (item_ == 1) demo(), for_cup_ = false, go(Screen::Mine);
      else demo(), go(Screen::Title);
      break;
    case Screen::Help:
      if (dx) page_ = !page_;
      if (ok || esc) go(back_), item_ = back_ == Screen::Title ? 4 : 1;
      break;
    case Screen::Setup:
      item_ = turn(item_, dy, 4);
      if (esc) go(back_), item_ = back_ == Screen::Title ? 5 : 2;
      else if (item_ == 3 && ok) go(Screen::Buttons);
      else if (dx || ok) choose_setting(item_);
      break;
    case Screen::Buttons: key_buttons(code, dx, dy, ok, esc); break;
    case Screen::Lobby: {
      const Link::State state = link_->state();
      if (esc) {
        if (state == Link::State::Hosting || state == Link::State::Joining) open_lobby();
        else link_->leave(), go(Screen::Title);
        break;
      }
      const int count = static_cast<int>(link_->found().size());
      item_ = std::min(item_, count);
      if (state == Link::State::Browsing) item_ = turn(item_, dy, count + 1);
      if (!ok || state == Link::State::Hosting || state == Link::State::Joining) break;
      notice_.clear();
      if (state == Link::State::Off || item_ == 0) {
        std::string error;
        if (!link_->host(error)) notice_ = error;
      } else if (!link_->found()[static_cast<size_t>(item_ - 1)].same_version) {
        notice_ = "Both need the same version of ZeroKick.";
      } else {
        link_->join(static_cast<size_t>(item_ - 1));
      }
      break;
    }
    case Screen::Room: {
      const bool ready = link_->mine().ready;
      if (esc) {
        if (ready) link_->choose(set_.team, false);
        else notice_.clear(), open_lobby();
        break;
      }
      if (weather && link_->hosting()) set_.weather = turn(set_.weather, 1, 3), link_->set_weather(set_.weather);
      if ((dx || dy) && !ready) {
        const int group = turn(set_.team / kTeamsPerGroup, dx, kGroupCount), row = turn(set_.team % kTeamsPerGroup, dy, kTeamsPerGroup);
        set_.team = group * kTeamsPerGroup + row;
        if (set_.rival == set_.team) set_.rival = turn(set_.team, 1, kTeamCount);
      }
      link_->choose(set_.team, ok ? !ready : ready);
      break;
    }
    case Screen::Cup: key_cup(dx, ok, esc, weather); break;
    case Screen::Join:
      if (esc) demo_ ? go(Screen::Title) : go(Screen::Pause), item_ = demo_ ? 2 : 0;
      else if (dx && demo_) std::swap(hands_[0], hands_[1]);
      else if (ok && places_taken()) go(demo_ ? Screen::Mine : Screen::Pause);
      break;
    case Screen::Match: break;
  }
}

void Game::choose_setting(int item) {
  if (item == 0) set_.sound = !set_.sound, audio::enable(set_.sound);
  if (item == 1) set_.tv = !set_.tv;
  if (item == 2) set_.tv_sound = !set_.tv_sound;
}

// Items: the preset, the actions, rumble.
void Game::key_buttons(unsigned code, int dx, int dy, bool ok, bool esc) {
  if (asking_ >= 0) {
    if (esc) asking_ = -1;
    if (esc || pad_ < 0 || code < key::kSouth || code > key::kSelect) return;
    Buttons b = set_.buttons(pad_);
    assign(b, static_cast<int>(code - key::kSouth), static_cast<Action>(asking_));
    set_.own[pad_] = b;
    set_.preset[pad_] = kOwn;
    asking_ = -1;
    audio::play(Sfx::Ok);
    return;
  }
  if (esc) {
    go(Screen::Setup), item_ = 3;
    return;
  }
  if (pad_ < 0 && !(dy || dx)) return;  // these belong to a controller
  item_ = turn(item_, dy, kActions + 2);
  if (pad_ < 0) return;
  if (item_ == 0 && (dx || ok)) set_.preset[pad_] = turn(set_.preset[pad_], dx ? dx : 1, kPresets + 1);
  else if (item_ == kActions + 1 && (dx || ok)) set_.rumble = !set_.rumble, shake(0, .7f, 200);
  else if (ok) asking_ = item_ - 1;
}

// --- The match ---------------------------------------------------------------------

// Sounds and words for what happened in the last step.
void Game::listen(const Match& m) {
  const uint32_t e = m.events;
  const Phase before = phase_;
  phase_ = m.phase;
  if (demo_) return;
  if (e & kEvShot) audio::play(Sfx::Shot, .9f);
  else if (e & kEvKick) audio::play(Sfx::Kick, .7f);
  // For the hands: my own shots and tackles a little, goals most.
  for (int side = 0; side < 2; ++side) {
    if (side != me_ && !duo_) continue;
    const int mine = m.sel[side];
    if (e & kEvShot && side_of(std::max<int>(m.ball.last, 0)) == side) shake(side, .35f, 90);
    if (e & kEvPost) shake(side, .6f, 220);
    if (e & kEvSave) shake(side, .4f, 150);
    if (e & kEvGoal) shake(side, m.side == side ? 1.f : .6f, m.side == side ? 600 : 300);
    if (mine < 0) continue;
    if (e & (kEvTackle | kEvFoul) && (m.pl[mine].act == Act::Slide || m.pl[mine].act == Act::Fall)) shake(side, .6f, 180);
    if (e & kEvSteal && len(m.pl[mine].p - ball2(m)) < 1.5f) shake(side, .3f, 100);
  }
  const bool ours = duo_ || m.side == me_;  // somebody here is happy about the goal
  if (e & kEvBounce) audio::play(Sfx::Bounce, .35f);
  if (e & kEvPost) audio::play(Sfx::Post, .8f), audio::play(Sfx::Ooh, .5f), excite_ = 1;
  if (e & kEvTackle) audio::play(Sfx::Tackle, .7f);
  if (e & kEvSave) audio::play(Sfx::Save, .8f), audio::play(Sfx::Ooh, .4f), excite_ = 1;
  if (e & kEvMiss) audio::play(Sfx::Ooh, .5f);
  if (e & kEvGoal) {
    audio::play(Sfx::Net, .8f);
    audio::play(Sfx::Goal, ours ? .75f : .45f);
    excite_ = 1;
    cheer_ = ours ? 1.f : .5f;
    replayed_ = false;
    if (m.scorer >= 0) announce("GOAL!", player_name(m.scorer) + std::string("  ") + minutes(m), ours ? kGold : kWhite, 3.4f);
  }
  if (e & kEvEnd) audio::play(Sfx::FinalWhistle, .5f);
  else if (e & (kEvWhistle | kEvFoul)) audio::play(m.phase == Phase::HalfTime ? Sfx::LongWhistle : Sfx::Whistle, .45f);

  if (m.phase == before && !(e & (kEvWhistle | kEvFoul))) return;
  if (m.phase == Phase::Restart && before == Phase::Play) {
    const std::string who = kTeams[teams_[m.side]].code;
    switch (m.kind) {
      case Kind::Throw: announce("", "Throw-in  " + who, kWhite, 1.1f); break;
      case Kind::Corner: announce("", "Corner  " + who, kGold, 1.4f); break;
      case Kind::GoalKick: announce("", "Goal kick", kWhite, 1.1f); break;
      case Kind::FreeKick: announce("", "Free kick  " + who, kGold, 1.4f); break;
      case Kind::Penalty: announce("PENALTY", who, kGold, 2); break;
      case Kind::Kickoff: break;
    }
  }
  if (m.phase != before) {
    if (m.phase == Phase::HalfTime && m.half == 0) announce("HALF TIME", "", kWhite, 3.3f);
    if (m.phase == Phase::HalfTime && m.half > 0) announce("EXTRA TIME", "The next goal wins", kGold, 3.3f);
    if (m.phase == Phase::Shootout) announce("PENALTIES", std::string("Aim, then hold and let go of ") + (duo_ ? "the shoot button" : hint("K", label(Action::Shoot).c_str())), kGold, 2.6f);
    if (m.phase == Phase::FullTime) {
      cheer_ = 1;
      if (winner(m) == me_ || (duo_ && winner(m) >= 0)) audio::play(Sfx::Goal, .7f);
    }
  }
}

void Game::tick(const Input& in, const Input& second) {
  const Input both[2] = {in, second};
  step(m_, both);
  if (past_.size() >= 2 * kPast) past_.erase(past_.begin(), past_.begin() + kPast);
  past_.push_back(m_);
  past_.back().events = 0;
  listen(m_);
  m_.events = 0;
}

void Game::start_replay() {
  replayed_ = true;
  replay_ = static_cast<float>(past_.size() - std::min(past_.size(), kPast));
  banner_.t = 99;
  const Ball& b = past_[static_cast<size_t>(replay_)].ball;
  camera_.at = {b.x, b.y, 1.2f};
}

Input Game::read_keys(const Held& held, Hand& hand, int side) {
  const auto any = [&held](unsigned a, unsigned b) { return held(a) || held(b); };
  Input in;
  in.mx = static_cast<int8_t>(kStick * (any(key::kC, key::kRight) - any(key::kZ, key::kLeft)));
  in.my = static_cast<int8_t>(kStick * (any(key::kF, key::kUp) - any(key::kX, key::kDown)));
  if (std::hypot(hand.x, hand.y) > .25f) {  // every direction, not only eight
    in.mx = static_cast<int8_t>(std::lround(hand.x * kStick));
    in.my = static_cast<int8_t>(std::lround(hand.y * kStick));
  }
  bool does[kActions + 1] = {};
  const Buttons b = set_.buttons(std::max(hand.pad, 0));
  for (unsigned i = 0; i < kButtonCount; ++i)
    if (held(key::kSouth + i)) does[static_cast<size_t>(b[i])] = true;
  const auto done = [&does](Action a) { return does[static_cast<size_t>(a)]; };
  in.pass = held(key::kJ) || done(Action::Pass);
  in.shoot = held(key::kK) || done(Action::Shoot);
  in.high = held(key::kI) || done(Action::High);
  in.through = done(Action::Through);
  in.change = done(Action::Change);
  in.close = done(Action::Close);
  in.ax = static_cast<int8_t>(held(key::kAimRight) - held(key::kAimLeft));
  in.ay = static_cast<int8_t>(held(key::kAimUp) - held(key::kAimDown));
  // Sprint while the key is held. A short tap keeps running, so one thumb can pass and shoot meanwhile, until the
  // player stops, is tired, or the key is tapped again.
  const bool down = held(key::kL) || held(key::kTwice) || done(Action::Sprint);
  if (down && !hand.sprint_down) hand.sprint_since = clock_, hand.running = !hand.running;
  if (!down && hand.sprint_down && clock_ - hand.sprint_since > .25) hand.running = false;
  hand.sprint_down = down;
  const int who = m_.sel[side];
  if ((!in.mx && !in.my) || (!down && who >= 0 && m_.pl[who].stamina < .04f)) hand.running = false;
  in.sprint = down || hand.running;
  return in;
}

void Game::solo(float dt, const Held& held, const HeldBy& held_by) {
  if (replay_ >= 0 || !(screen_ == Screen::Match || demo_)) return;
  Input in, second;
  if (duo_ && !demo_) {
    const auto keys = [&](int side) {
      Hand& hand = hands_[side];
      return read_keys([&](unsigned code) { return held_by && held_by(code, hand.source); }, hand, side);
    };
    in = keys(0), second = keys(1);
  } else if (!demo_) {
    in = read_keys(held, hands_[0], 0);
  }
  left_ += dt;
  while (left_ >= kDt * .5f) {  // half a step of slack keeps one step per picture at 60 pictures a second
    left_ -= kDt;
    tick(in, second);
    // The celebration has gone on for a while: show the goal again. The state before is kept.
    if (!demo_ && m_.phase == Phase::Goal && !replayed_ && m_.timer > 2.2f && past_.size() > 200) {
      start_replay();
      break;
    }
  }
  if (demo_ && m_.phase == Phase::FullTime) demo();
  if (!demo_ && m_.phase == Phase::FullTime && m_.timer > 2.5f) {
    if (cup_match_) set_.cup.finish(m_.score[0], m_.score[1], m_.pens[0], m_.pens[1]);
    go(Screen::Result);
    banner_.t = 99;
  }
}

void Game::update(float dt, const Held& held, const HeldBy& held_by) {
  const bool playing = screen_ == Screen::Match || screen_ == Screen::Mine || screen_ == Screen::Theirs || screen_ == Screen::Options;
  if (duo_ && playing && !places_taken()) go(Screen::Join);  // a controller is gone
  clock_ += dt;
  dt = std::min(dt, .1f);
  time_ += dt;
  since_ += dt;
  banner_.t += dt;
  hint_ -= dt;
  if (link_) watch_link();
  if (replay_ >= 0) {
    if (online_ || screen_ == Screen::Match) replay_ += dt * kReplaySpeed / kDt;
    if (replay_ >= static_cast<float>(static_cast<int>(past_.size()) - kReplayCut)) replay_ = -1;
  }
  if (online_) online(dt, held);
  else solo(dt, held, held_by);
  // The crowd follows the ball towards the goals.
  const float close = std::clamp((std::fabs(m_.ball.x) - 9) / 12, 0.f, 1.f);
  excite_ = std::max(excite_ - dt * .35f, m_.phase == Phase::Play ? close * .6f : 0.f);
  cheer_ = std::max(0.f, cheer_ - dt * .2f);
  const float loud = demo_ ? .14f : screen_ == Screen::Match ? .34f + .5f * excite_ + .3f * cheer_ : .2f;
  audio::crowd(loud);
  aim_camera(dt);
}

void Game::aim_camera(float dt) {
  if (replay_ >= 0) {  // low, from behind the goal line, following the ball
    const Match& r = past_[static_cast<size_t>(replay_)];
    const float goal = m_.ball.x > 0 ? 1.f : -1.f;
    camera_.eye = {goal * (kHalfX - 9), -17, 4.6f};
    const V3 at{r.ball.x * .75f + goal * 4.5f, r.ball.y * .5f, 1.2f};
    const float k = 1 - std::exp(-dt * 6);
    camera_.at = {camera_.at.x + (at.x - camera_.at.x) * k, camera_.at.y + (at.y - camera_.at.y) * k, at.z};
    camera_.focal = 330;
    return;
  }
  if (demo_) {
    const float a = time_ * .11f;
    const V3 at{m_.ball.x * .35f, 0, .6f};
    const float k = 1 - std::exp(-dt * 1.5f);
    cam_x_ += (at.x - cam_x_) * k;
    camera_ = {{cam_x_ + 7 * std::sin(a), -23, 8.5f + 1.5f * std::sin(a * 1.7f)}, {cam_x_, 0, .8f}, 330};
    return;
  }
  const float ahead = std::clamp(m_.ball.x + std::clamp(m_.ball.vx, -8.f, 8.f) * .22f, -13.f, 13.f);
  const float side = std::clamp(m_.ball.y + 6.5f, -5.5f, 0.f) * .75f;
  const float k = 1 - std::exp(-dt * 3.8f);
  cam_x_ += (ahead - cam_x_) * k;
  cam_y_ += (side - cam_y_) * k;
  camera_ = {{cam_x_, -32 + cam_y_, 17.5f}, {cam_x_, -.6f + cam_y_, .4f}, 430};
}

// --- Drawing -----------------------------------------------------------------------

void Game::draw(Renderer& r) {
  const bool again = replay_ >= 0;
  Match shown = again ? past_[static_cast<size_t>(replay_)] : m_;
  if (again || demo_ || (m_.phase != Phase::Play && m_.phase != Phase::Restart)) shown.cpu[0] = shown.cpu[1] = true;  // no rings
  const float cheer = std::clamp(again ? .4f : cheer_ + .25f * excite_, 0.f, 1.f);
  r.world(shown, look_, camera_, time_, cheer);
  if (look_.weather == Weather::Rain)
    for (int i = 0; i < 46; ++i) {
      const float n = static_cast<float>(i), fall = std::fmod(time_ * (320 + 9 * static_cast<float>(i % 7)) + n * 71, 190.f);
      r.rect(std::fmod(n * 53.7f, 330.f) - fall * .08f, fall - 10, 1, 7, rgb(0xDCE8F8, 70));
    }
  switch (screen_) {
    case Screen::Title: draw_title(r); break;
    case Screen::Mine:
      draw_choice(r, 0, set_.team, -1, duo_ ? "Player 1: your team" : "Your team", for_cup_ ? "for the cup" : "", hint("Z C: continent   F X: team", "Left, right: continent"), hint("Enter: next   Esc: back", "A: next   B: back"));
      break;
    case Screen::Theirs:
      draw_choice(r, 1, set_.rival, set_.team, duo_ ? "Player 2: your team" : "Your opponent", std::string("against ") + kTeams[set_.team].name,
                  hint("Z C: continent   F X: team", "Left, right: continent"), hint("Enter: next   Esc: back", "A: next   B: back"));
      break;
    case Screen::Lobby: draw_lobby(r); break;
    case Screen::Room: draw_room(r); break;
    case Screen::Options: draw_options(r); break;
    case Screen::Match: draw_match(r); break;
    case Screen::Pause: draw_match(r), draw_pause(r); break;
    case Screen::Result: draw_result(r); break;
    case Screen::Help: draw_help(r); break;
    case Screen::Setup: draw_setup(r); break;
    case Screen::Buttons: draw_buttons(r); break;
    case Screen::Cup: draw_cup(r); break;
    case Screen::Join: draw_join(r); break;
  }
}

void Game::draw_menu(Renderer& r, const std::vector<std::string>& items, float x, float y, float w, float step) {
  for (size_t i = 0; i < items.size(); ++i) {
    const float top = y + step * static_cast<float>(i);
    const bool on = static_cast<int>(i) == item_;
    if (on) r.rect(x, top, w, step - 1, kGold);
    r.text(1, x + 8, top + step - 5 + (step < 19 ? 1.f : 0.f), items[i], on ? rgb(0x0A1226) : kWhite);
  }
}

void Game::draw_title(Renderer& r) {
  r.fade(0, 0, 210, kScreenH, rgb(0x08102A, 235), rgb(0x08102A, 0));
  r.shadow_text(2, 14, 44, "ZERO", kWhite);
  r.shadow_text(2, 14 + Renderer::width(2, "ZERO"), 44, "KICK", kGold);
  r.shadow_text(0, 16, 59, "Six-a-side football", kSoft);
  draw_menu(r, {"Play", "Cup", "Two players", "Wi-Fi match", "Controls", "Settings", "Quit"}, 10, 64, 122, 15);
  r.shadow_text(0, 312, 163, hint("F X: choose   Enter: select", "A: select"), kSoft, Align::Right);
}

void Game::draw_choice(Renderer& r, int side, int chosen, int taken, const std::string& title, const std::string& note,
                       const std::string& keys, const std::string& more) {
  const int group = chosen / kTeamsPerGroup;
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 120));
  r.rect(0, 0, kScreenW, 22, kPanel);
  r.text(1, 8, 16, title, kWhite);
  r.text(0, 312, 15, note, kSoft, Align::Right);

  r.rect(6, 28, 158, 21, kPanel);
  r.text(1, 85, 43, kGroups[group], kGold, Align::Center);
  r.triangle(18, 33, 18, 44, 12, 38.5f, kWhite);
  r.triangle(152, 33, 152, 44, 158, 38.5f, kWhite);
  r.rect(6, 51, 158, 98, kPanel);
  for (int i = 0; i < kTeamsPerGroup; ++i) {
    const int n = group * kTeamsPerGroup + i;
    const Team& t = kTeams[n];
    const float y = 53 + 19 * static_cast<float>(i);
    const bool on = n == chosen;
    if (on) r.rect(8, y, 154, 18, kGold);
    r.rect(13, y + 4, 5, 10, rgb(t.home.shirt));
    r.rect(18, y + 4, 5, 10, rgb(t.home.shorts));
    r.text(1, 29, y + 14, t.name, on ? rgb(0x0A1226) : n == taken ? rgb(0x64748B) : kWhite);
  }

  const Team& t = kTeams[chosen];
  r.rect(170, 28, 144, 121, kPanel);
  const Kit& kit = look_.kits[side];
  r.rect(176, 34, 4, 22, rgb(kit.shirt));
  r.rect(180, 34, 4, 22, rgb(kit.shorts));
  r.text(1, 190, 50, t.code, kWhite);
  const char* names[] = {"Speed", "Shooting", "Defence"};
  const int values[] = {t.speed, t.shot, t.defence};
  for (int i = 0; i < 3; ++i) {
    const float y = 60 + 13 * static_cast<float>(i);
    r.text(0, 176, y + 9, names[i], kSoft);
    for (int k = 0; k < 5; ++k) r.rect(238 + 14 * static_cast<float>(k), y + 2, 12, 6, k < values[i] ? kGreen : rgb(0x334155));
  }
  for (int i = 0; i < kTeam; ++i)
    r.text(0, i % 2 ? 246 : 175, 112 + 13 * static_cast<float>(i / 2), t.players[i], kWhite);
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, keys, kSoft);
  r.text(0, 312, 165, more, kSoft, Align::Right);
}

void Game::draw_lobby(Renderer& r) {
  const Link::State state = link_->state();
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 120));
  r.rect(0, 0, kScreenW, 22, kPanel);
  r.text(1, 8, 16, "Wi-Fi match", kWhite);
  r.text(0, 312, 15, network_.empty() ? "Not connected" : network_, network_.empty() ? kRed : kSoft, Align::Right);
  r.rect(30, 30, 260, 101, kPanel);
  const std::string dots(static_cast<size_t>(time_ * 2.5f) % 4, '.');
  if (state == Link::State::Hosting || state == Link::State::Joining) {
    const bool host = state == Link::State::Hosting;
    r.text(1, 160, 62, host ? "Your match is open" : "Asking " + link_->theirs().name, kGold, Align::Center);
    if (host) {
      r.text(0, 160, 84, "On the other Zero, choose Wi-Fi match", kWhite, Align::Center);
      r.text(0, 160, 98, "and then " + link_->mine().name, kWhite, Align::Center);
    }
    const float left = 160 - Renderer::width(1, "...") / 2;
    r.text(1, left, 120, dots, kSoft);
  } else {
    std::vector<std::string> items{"Open a match"};
    for (const Link::Found& f : link_->found()) items.push_back("Join " + f.name + (f.name == link_->mine().name ? " (." + number(static_cast<int>(f.peer.ip >> 24)) + ")" : "") + (f.same_version ? "" : " (other version)"));
    if (items.size() > 5) items.resize(5);
    item_ = std::min(item_, static_cast<int>(items.size()) - 1);
    draw_menu(r, items, 34, 34, 252);
    if (items.size() == 1) {
      r.text(0, 42, 72, "Looking for open matches" + dots, kSoft);
      r.text(0, 42, 92, "Both Zeros must be in the same Wi-Fi.", kSoft);
      r.text(0, 42, 105, "The hotspot of a phone works too.", kSoft);
    }
  }
  if (!notice_.empty()) r.shadow_text(0, 160, 145, notice_, kGold, Align::Center);
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, hint("F X: choose   Enter: select", "A: select"), kSoft);
  r.text(0, 312, 165, hint("Esc: back", "B: back"), kSoft, Align::Right);
}

void Game::draw_room(Renderer& r) {
  const Link::Side &mine = link_->mine(), &theirs = link_->theirs();
  const std::string sky = kSkies[link_->weather()];
  draw_choice(r, link_->hosting() ? 0 : 1, set_.team, -1, "Your team",
              theirs.name + ": " + kTeams[theirs.team].name + (theirs.ready ? ", ready" : ""),
              hint("F X Z C: team   ", "") + (link_->hosting() ? hint("L: ", "X: ") + sky : sky),
              mine.ready ? hint("Esc: change", "B: change") : hint("Enter: ready   Esc: leave", "A: ready   B: leave"));
  const std::string line = link_->waiting_for_them() ? "No answer from " + theirs.name : mine.ready ? "Ready. Waiting for " + theirs.name : "";
  if (line.empty()) return;
  const float w = Renderer::width(1, line) + 24;
  r.rect(160 - w / 2, 74, w, 24, rgb(0x08102A));
  r.rect(160 - w / 2, 74, w, 1, kGold), r.rect(160 - w / 2, 97, w, 1, kGold);
  r.text(1, 160, 91, line, kGold, Align::Center);
}

void Game::draw_options(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 110));
  const Team &a = kTeams[set_.team], &b = kTeams[set_.rival];
  r.rect(20, 16, 280, 34, kPanel);
  r.rect(20, 16, 5, 34, rgb(look_.kits[0].shirt));
  r.text(1, 32, 38, a.name, kWhite);
  if (for_cup_) {
    r.text(0, 288, 30, "16 teams in four groups,", kSoft, Align::Right);
    r.text(0, 288, 43, "then three knockout rounds", kSoft, Align::Right);
  } else {
    r.rect(295, 16, 5, 34, rgb(look_.kits[1].shirt));
    r.text(1, 288, 38, b.name, kWhite, Align::Right);
  }
  std::vector<std::pair<std::string, std::string>> rows;
  if (!duo_) rows.push_back({"Computer", kLevels[set_.level]});
  if (!for_cup_) rows.push_back({"Stadium", kSkies[set_.weather]});
  rows.push_back({for_cup_ ? "Start the cup" : "Kick off", ""});
  const int count = static_cast<int>(rows.size());
  r.rect(60, 62, 200, 8 + 24 * static_cast<float>(count), kPanel);
  for (int i = 0; i < count; ++i) {
    const float y = 66 + 24 * static_cast<float>(i);
    const auto& [label, value] = rows[static_cast<size_t>(i)];
    const bool on = i == item_;
    const Color c = on ? rgb(0x0A1226) : kWhite;
    if (on) r.rect(64, y, 192, 21, kGold);
    if (i == count - 1) {
      r.text(1, 160, y + 16, label, c, Align::Center);
      continue;
    }
    r.text(1, 72, y + 16, label, c);
    r.text(1, 205, y + 16, value, c, Align::Center);
    if (on) {
      r.triangle(166, y + 6, 166, y + 16, 160, y + 11, c);
      r.triangle(244, y + 6, 244, y + 16, 250, y + 11, c);
    }
  }
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, hint("Z C: change   F X: choose", ""), kSoft);
  r.text(0, 312, 165, for_cup_ ? hint("Enter: start   Esc: back", "A: start   B: back") : hint("Enter: kick off   Esc: back", "A: kick off   B: back"), kSoft, Align::Right);
}

void Game::draw_radar(Renderer& r) {
  constexpr float y = 132, w = 70, h = 35;
  const float x = duo_ ? 125 : 246;  // between the names of two players
  r.rect(x, y, w, h, rgb(0x0A1E1C, 165));
  const Color line = rgb(0x9AD0A0, 110);
  r.rect(x + 2, y + 2, w - 4, 1, line), r.rect(x + 2, y + h - 3, w - 4, 1, line);
  r.rect(x + 2, y + 3, 1, h - 6, line), r.rect(x + w - 3, y + 3, 1, h - 6, line);
  r.rect(x + w / 2, y + 3, 1, h - 6, line);
  const auto dot = [&](float px, float py, float s, Color c) {
    r.rect(std::round(x + w / 2 + px / kHalfX * (w / 2 - 4) - s / 2), std::round(y + h / 2 - py / kHalfY * (h / 2 - 4) - s / 2), s, s, c);
  };
  for (int i = 0; i < kPlayers; ++i) {
    const V2 p = m_.pl[i].p;
    if (i == m_.sel[me_]) dot(p.x, p.y, 5, kGold);
    else if (duo_ && i == m_.sel[1]) dot(p.x, p.y, 5, kSecond);
    dot(p.x, p.y, 3, rgb(look_.kits[side_of(i)].shirt));
  }
  dot(m_.ball.x, m_.ball.y, 2, kWhite);
}

// An arrow over the player under control, and the power of the shot.
void Game::draw_marker(Renderer& r, int side) {
  if (m_.sel[side] < 0) return;
  const Player& p = m_.pl[m_.sel[side]];
  float x = 0, y = 0;
  if (!r.project({p.p.x, p.p.y, 2.75f}, x, y)) return;
  x = std::round(std::clamp(x, 8.f, 312.f));
  y = std::round(std::clamp(y, 32.f, 160.f)) + std::round(std::sin(time_ * 6));
  r.triangle(x - 5, y - 6, x + 5, y - 6, x, y + 1, rgb(0x0A1020));
  r.triangle(x - 3.5f, y - 5, x + 3.5f, y - 5, x, y - .5f, side == me_ ? kGold : kSecond);
  const bool pass = m_.winding[side] && m_.hold[side] > kTap;
  if (!m_.charging[side] && !pass) return;
  const float w = 28, left = std::clamp(x - w / 2, 4.f, 288.f), k = std::clamp(pass ? strength(m_.hold[side]) : m_.power[side], 0.f, 1.f), top = std::min(y + 34, 126.f);
  r.rect(left - 1, top - 1, w + 2, 6, rgb(0x0A1020, 230));
  if (pass) r.rect(left, top, w * k, 4, kGreen);
  else r.fade(left, top, w * k, 4, kGold, k > .85f ? kRed : rgb(0xF59E0B));
}

void Game::draw_shootout(Renderer& r) {
  r.rect(4, 24, 74, 26, kPanel);
  for (int s = 0; s < 2; ++s) {
    const float y = 26 + 11 * static_cast<float>(s);
    r.text(0, 8, y + 9, kTeams[teams_[s]].code, kWhite);
    const int from = std::max(0, m_.kicks[s] - 5);
    for (int i = 0; i < 5; ++i) {
      const int n = from + i;
      const Color c = n >= m_.kicks[s] ? rgb(0x475569) : n < 8 && !(m_.pen_log[s] >> n & 1) ? kRed : kGreen;
      r.rect(36 + 8 * static_cast<float>(i), y + 3, 6, 6, c);
    }
  }
}

// The name and the strength of the player under control, in a lower corner
void Game::draw_player(Renderer& r, int side, bool right) {
  if (m_.sel[side] < 0) return;
  const float stamina = std::clamp(m_.pl[m_.sel[side]].stamina, 0.f, 1.f), x = right ? 263 : 5;
  r.shadow_text(0, right ? 314 : 6, 159, player_name(m_.sel[side]), !duo_ ? kWhite : right ? kSecond : kGold, right ? Align::Right : Align::Left);
  r.rect(x, 162, 52, 4, rgb(0x0A1020, 200));
  r.rect(x + 1, 163, 50 * stamina, 2, stamina > .3f ? kGreen : kRed);
}

void Game::draw_match(Renderer& r) {
  const Team &a = kTeams[teams_[0]], &b = kTeams[teams_[1]];
  if (replay_ >= 0) {
    r.rect(0, 0, kScreenW, 14, rgb(0x060A18)), r.rect(0, kScreenH - 14, kScreenW, 14, rgb(0x060A18));
    if (std::fmod(time_, 1.f) < .6f) r.rect(8, 4, 6, 6, kRed);
    r.text(0, 19, 11, "Replay", kWhite);
    if (m_.scorer >= 0) r.text(0, 312, 11, player_name(m_.scorer), kGold, Align::Right);
    r.text(0, 312, 166, hint("K", button_name(std::max(pad_, 0), kBottom)) + ": skip", kSoft, Align::Right);
    return;
  }
  // The score, in the corner like on television
  const std::string score = number(m_.score[0]) + " - " + number(m_.score[1]);
  r.rect(4, 4, 128, 17, kPanel);
  r.rect(4, 4, 4, 17, rgb(look_.kits[0].shirt));
  r.rect(128, 4, 4, 17, rgb(look_.kits[1].shirt));
  r.text(1, 12, 18, a.code, kWhite);
  r.text(1, 124, 18, b.code, kWhite, Align::Right);
  r.text(1, 68, 18, score, kGold, Align::Center);
  r.rect(134, 4, 39, 17, kPanel);
  r.text(1, 153, 18, minutes(m_), kWhite, Align::Center);

  const bool live = m_.phase == Phase::Play || m_.phase == Phase::Restart || m_.phase == Phase::Shootout;
  if (live && duo_) draw_marker(r, 1);
  if (live) draw_marker(r, me_);
  if (m_.phase == Phase::Shootout || (m_.phase == Phase::FullTime && m_.kicks[0])) draw_shootout(r);
  if (m_.phase == Phase::Play || m_.phase == Phase::Restart) {
    draw_radar(r);
    draw_player(r, me_, false);
    if (duo_) draw_player(r, 1, true);
  }
  if (online_ && link_->waiting_for_them() && screen_ == Screen::Match) {
    const std::string line = "Waiting for " + link_->theirs().name;
    const float w = Renderer::width(1, line) + 20;
    r.rect(160 - w / 2, 50, w, 19, kPanel);
    r.text(1, 160, 64, line, kRed, Align::Center);
  }
  if (hint_ > 0 && !duo_ && screen_ == Screen::Match) {
    const std::string keys = pad_ < 0 ? "J pass  K shoot  I high ball  L sprint" :
                                        label(Action::Pass) + " pass  " + label(Action::Shoot) + " shoot  " + label(Action::High) + " high  " +
                                            (pad_ == kRetroStyle ? "Direction twice: sprint" : label(Action::Sprint) + " sprint");
    const float w = Renderer::width(0, keys) + 14;
    const float y = 140 + w / 2 > 246 ? 113 : 131;  // beside the map, or above it
    const float x = std::max(140.f, w / 2 + 6);
    r.rect(x - w / 2, y, w, 17, kPanel);
    r.text(0, x, y + 12, keys, kWhite, Align::Center);
  }
  if (banner_.t < banner_.length && screen_ == Screen::Match) {
    const float in = std::clamp(banner_.t / .18f, 0.f, 1.f), out = std::clamp((banner_.length - banner_.t) / .25f, 0.f, 1.f);
    const int alpha = static_cast<int>(255 * std::min(in, out));
    const auto faded = [alpha](Color c) { return Color{c.r, c.g, c.b, static_cast<uint8_t>(c.a * alpha / 255)}; };
    if (!banner_.big.empty()) {
      const float x = 160 - (1 - in) * 60;
      r.fade(0, 62, 160, 48, rgb(0x08102A, 0), rgb(0x08102A, 200 * alpha / 255));
      r.fade(160, 62, 160, 48, rgb(0x08102A, 200 * alpha / 255), rgb(0x08102A, 0));
      r.shadow_text(2, x, banner_.small.empty() ? 98.f : 91.f, banner_.big, faded(banner_.color), Align::Center);
      if (!banner_.small.empty()) r.shadow_text(1, 160, 107, banner_.small, faded(kWhite), Align::Center);
    } else {
      const float w = Renderer::width(1, banner_.small) + 20;
      r.rect(160 - w / 2, 28, w, 19, faded(kPanel));
      r.text(1, 160, 42, banner_.small, faded(banner_.color), Align::Center);
    }
  }
}

void Game::draw_pause(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 140));
  r.rect(90, 30, 140, 108, kPanel);
  r.text(1, 160, 48, online_ ? "Match goes on" : "Paused", kGold, Align::Center);
  draw_menu(r, {"Go on", "Controls", "Settings", online_ || cup_match_ ? "Leave match" : "End match"}, 96, 56, 128);
}

void Game::draw_result(Renderer& r) {
  const Team &a = kTeams[teams_[0]], &b = kTeams[teams_[1]];
  const int won = winner(m_);
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  if (duo_) r.shadow_text(2, 160, 34, won < 0 ? "DRAW" : "PLAYER " + number(won + 1) + " WINS!", won == 1 ? kSecond : kGold, Align::Center);
  else r.shadow_text(2, 160, 34, won == me_ && cup_match_ && set_.cup.champion() == set_.cup.me ? "CHAMPIONS!" : won == me_ ? "YOU WIN!" : won >= 0 ? "YOU LOSE" : "DRAW", won == me_ ? kGold : kWhite, Align::Center);
  r.rect(20, 42, 280, 26, kPanel);
  r.rect(20, 42, 5, 26, rgb(look_.kits[0].shirt)), r.rect(295, 42, 5, 26, rgb(look_.kits[1].shirt));
  std::string score = number(m_.score[0]) + " - " + number(m_.score[1]);
  if (m_.kicks[0]) score += "  (" + number(m_.pens[0]) + "-" + number(m_.pens[1]) + ")";
  r.text(1, 31, 60, m_.kicks[0] ? a.code : a.name, kWhite), r.text(1, 289, 60, m_.kicks[0] ? b.code : b.name, kWhite, Align::Right);
  r.text(1, 160, 60, score, kGold, Align::Center);
  const uint32_t all = std::max<uint32_t>(1, m_.ball_time[0] + m_.ball_time[1]);
  const int share = static_cast<int>((m_.ball_time[0] * 100 + all / 2) / all);
  const std::string rows[4][3] = {{number(m_.shots[0]), "Shots", number(m_.shots[1])},
                                  {number(share) + "%", "Ball", number(100 - share) + "%"},
                                  {number(m_.passes[0]), "Passes", number(m_.passes[1])},
                                  {number(m_.saves[0]), "Saves", number(m_.saves[1])}};
  r.rect(20, 74, 140, 60, kPanel);
  for (int i = 0; i < 4; ++i) {
    const float y = 87 + 14 * static_cast<float>(i);
    r.text(0, 32, y, rows[i][0], kWhite);
    r.text(0, 90, y, rows[i][1], kSoft, Align::Center);
    r.text(0, 148, y, rows[i][2], kWhite, Align::Right);
  }
  r.rect(168, 74, 132, 60, kPanel);
  if (online_) draw_menu(r, {"Play again", "Main menu"}, 170, 76, 128);
  else if (cup_match_) draw_menu(r, {"Go on"}, 170, 76, 128);
  else draw_menu(r, {"Play again", "New teams", "Main menu"}, 170, 76, 128);
  if (online_) r.shadow_text(0, 20, 148, link_->state() == Link::State::Playing ? "Against " + link_->theirs().name : notice_, kGold);
  r.shadow_text(0, 312, 163, hint("F X: choose   Enter: select", "A: select"), kSoft, Align::Right);
}

void Game::draw_join(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.rect(0, 0, kScreenW, 22, kPanel);
  r.text(1, 8, 16, demo_ ? "Two players" : "Controller lost", kWhite);
  r.text(0, 312, 15, places_taken() ? "Ready" : "Press a button to join", places_taken() ? kGreen : kGold, Align::Right);
  for (int i = 0; i < 2; ++i) {
    const Hand& hand = hands_[i];
    const float x = i ? 163 : 6, middle = x + 75.5f;
    const Color c = i ? kSecond : kGold;
    r.rect(x, 28, 151, 100, kPanel), r.rect(x, 28, 151, 2, c);
    r.text(1, middle, 47, "Player " + number(i + 1), c, Align::Center);
    if (hand.source == kNoSource) {
      if (std::fmod(time_, 1.f) < .65f) r.text(1, middle, 84, "Press a button", kWhite, Align::Center);
      continue;
    }
    r.text(0, middle, 62, hand.pad < 0 ? "Keyboard" : style_name(hand.pad), kWhite, Align::Center);
    const Buttons b = set_.buttons(std::max(hand.pad, 0));
    const auto of = [&](Action a, const char* key) { return hand.pad < 0 ? key : button_for(b, hand.pad, a); };
    const std::string rows[4][2] = {{of(Action::Pass, "J"), "Pass, change"}, {of(Action::Shoot, "K"), "Shoot, slide"}, {of(Action::High, "I"), "High ball"}, {hand.pad == kRetroStyle ? "Arrow x2" : of(Action::Sprint, "L"), "Sprint"}};
    for (int k = 0; k < 4; ++k) {
      const float y = 78 + 13 * static_cast<float>(k);
      r.text(0, x + 56, y, rows[k][0], c, Align::Right);
      r.text(0, x + 64, y, rows[k][1], kSoft);
    }
  }
  r.shadow_text(0, 160, 143, "Controllers by USB hub or Bluetooth, or the keyboard", kSoft, Align::Center);
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, demo_ ? hint("Z C: change places", "Left, right: change places") : "", kSoft);
  r.text(0, 312, 165, demo_ ? hint("Enter: teams   Esc: back", "A: teams   B: back") : hint("Esc: menu", "B: menu"), kSoft, Align::Right);
}

void Game::draw_cup(Renderer& r) {
  const Cup& cup = set_.cup;
  const bool over = cup.round >= kCupRounds;
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.rect(0, 0, kScreenW, 22, kPanel);
  r.text(1, 8, 16, cup_page_ < kCupGroups ? std::string("Group ") + static_cast<char>('A' + cup_page_) : "Knockout", kWhite);
  r.text(0, 292, 15, over ? kTeams[cup.team[cup.champion()]].name + std::string(cup.champion() == cup.me ? ": you won the cup!" : " won the cup") :
                       std::string(round_name(cup.round)) + ": " + kTeams[cup.my_rival()].name, kGold, Align::Right);
  r.triangle(302, 6, 302, 16, 297, 11, kWhite), r.triangle(309, 6, 309, 16, 314, 11, kWhite);
  if (cup_page_ < kCupGroups) draw_group(r, cup_page_);
  else draw_knockout(r);
  r.rect(0, 153, kScreenW, 17, kPanel);
  if (giving_up_) {
    r.text(0, 160, 165, hint("Give up this cup?   L: yes   Esc: no", "Give up this cup?   X: yes   B: no"), kGold, Align::Center);
    return;
  }
  r.text(0, 8, 165, over ? hint("Z C: page", "") : hint("Z C: page   L: give up", "X: give up"), kSoft);
  r.text(0, 312, 165, over ? hint("Enter: new cup   Esc: back", "A: new cup   B: back") : hint("Enter: play   Esc: back", "A: play   B: back"), kSoft, Align::Right);
}

void Game::draw_group(Renderer& r, int group) {
  const Cup& cup = set_.cup;
  CupRow rows[4];
  cup.table(group, rows);
  r.rect(6, 26, 308, 76, kPanel);
  constexpr float kColumns[] = {172, 194, 214, 234, 268, 302};
  const char* const heads[] = {"P", "W", "D", "L", "Goals", "Pts"};
  for (int i = 0; i < 6; ++i) r.text(0, kColumns[i], 37, heads[i], kSoft, Align::Right);
  for (int i = 0; i < 4; ++i) {
    const CupRow& row = rows[i];
    const float y = 41 + 15 * static_cast<float>(i);
    const Team& t = kTeams[cup.team[row.place]];
    const bool mine = row.place == cup.me;
    if (mine) r.rect(8, y, 304, 14, kGold);
    const Color c = mine ? rgb(0x0A1226) : kWhite;
    r.text(0, 13, y + 11, number(i + 1), c);
    r.rect(25, y + 3, 4, 8, rgb(t.home.shirt)), r.rect(29, y + 3, 4, 8, rgb(t.home.shorts));
    r.text(0, 39, y + 11, t.name, c);
    const std::string values[] = {number(row.played), number(row.won), number(row.drawn), number(row.lost), number(row.scored) + ":" + number(row.conceded), number(row.points)};
    for (int k = 0; k < 6; ++k) r.text(0, kColumns[k], y + 11, values[k], c, Align::Right);
  }
  r.rect(8, 70, 304, 1, kGreen);  // the first two go on
  r.rect(6, 105, 308, 45, kPanel);
  for (int i = 0; i < 6; ++i) {
    const int game = i / 2 * 8 + group * 2 + i % 2;
    const auto [a, b] = cup.pairing(game);
    const CupScore& s = cup.games[game];
    const float x = i % 2 ? 237 : 83, y = 117 + 14 * static_cast<float>(i / 2);
    const Color c = a == cup.me || b == cup.me ? kGold : kWhite;
    r.text(0, x - 22, y, kTeams[cup.team[a]].code, c, Align::Right);
    r.text(0, x + 22, y, kTeams[cup.team[b]].code, c);
    r.text(0, x, y, s.played ? number(s.goals[0]) + " - " + number(s.goals[1]) : "-", c, Align::Center);
  }
}

void Game::draw_knockout(Renderer& r) {
  const Cup& cup = set_.cup;
  const auto match = [&](int game, float x, float y) {
    const auto [a, b] = cup.pairing(game);
    const CupScore& s = cup.games[game];
    r.rect(x, y, 88, 27, kPanel);
    for (int side = 0; side < 2; ++side) {
      const int place = side ? b : a;
      const float line = y + 11 + 13 * static_cast<float>(side);
      if (place < 0) {
        const int q = game - kCupGroupGames;
        constexpr const char* kFrom[4][2] = {{"Winner A", "Second B"}, {"Winner C", "Second D"}, {"Winner B", "Second A"}, {"Winner D", "Second C"}};
        r.text(0, x + 6, line, q < 4 ? kFrom[q][side] : "-", kSoft);
        continue;
      }
      const Color c = place == cup.me ? kGold : s.played && cup.winner_of(game) != place ? rgb(0x7C8BA1) : kWhite;
      r.text(0, x + 6, line, kTeams[cup.team[place]].code, c);
      if (!s.played) continue;
      if (s.pens[0] != s.pens[1]) r.text(0, x + 62, line, "(" + number(s.pens[side]) + ")", c, Align::Right);
      r.text(0, x + 80, line, number(s.goals[side]), c, Align::Right);
    }
  };
  const Color line = rgb(0x94A3B8, 170);
  for (int i = 0; i < 4; ++i) {
    const float y = 27 + 31 * static_cast<float>(i);
    match(kCupGroupGames + i, 6, y);
    r.rect(94, y + 13, 10, 1, line);
  }
  for (int i = 0; i < 2; ++i) {
    const float y = 42.5f + 62 * static_cast<float>(i);
    r.rect(104, y - 2, 1, 31, line), r.rect(104, y + 13, 12, 1, line);
    match(28 + i, 116, y);
    r.rect(204, y + 13, 10, 1, line);
  }
  r.rect(214, 55.5f, 1, 63, line), r.rect(214, 86.5f, 12, 1, line);
  r.shadow_text(0, 270, 68, "Final", kSoft, Align::Center);
  match(kCupGames - 1, 226, 73.5f);
  if (const int best = cup.champion(); best >= 0) r.shadow_text(1, 270, 119, kTeams[cup.team[best]].code, kGold, Align::Center), r.shadow_text(0, 270, 132, "Champions", kGold, Align::Center);
}

void Game::draw_help(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.rect(10, 4, 300, 149, kPanel);
  const bool pad = page_ != 0;
  r.text(1, 20, 21, pad ? "Controller" : "Keyboard", kGold);
  r.triangle(280, 10, 280, 20, 274, 15, kWhite);
  r.triangle(292, 10, 292, 20, 298, 15, kWhite);
  struct Row {
    std::string key, with, without;
  };
  std::vector<Row> rows;
  if (pad) {
    const int style = std::max(pad_, 0);
    const Buttons b = set_.buttons(style);
    const auto all = [&](Action a) { return buttons_for(b, style, a); };
    const std::string twice = style == kRetroStyle ? "Sprint, or tap a direction twice" : "Sprint: hold, or tap to keep running";
    rows = {{all(Action::Pass), "Pass, hold: further", "change, hold: press"},
            {all(Action::Shoot), "Shoot, hold for power", "slide"},
            {all(Action::High), "High ball, cross", "call for help"},
            {all(Action::Through), "Through ball", ""},
            {all(Action::Sprint), twice, ""},
            {all(Action::Change), "", "change player"},
            {all(Action::Close), "Close control", "face the opponent"}};
    const std::string shoot = label(Action::Shoot), with = label(Action::Change) != "-" ? label(Action::Change) : label(Action::Close);
    if (with != "-") rows.push_back({with + " + " + shoot, "Chip over the goalkeeper", ""});
    if (style != kRetroStyle) rows.push_back({"Right stick", "Pass that way", "change that way"});
    rows.erase(std::remove_if(rows.begin(), rows.end(), [](const Row& row) { return row.key == "-"; }), rows.end());
  } else {
    rows = {{"F Z X C", "Run, or the arrow keys", ""},
            {"J", "Pass, hold: further", "change, hold: press"},
            {"K", "Shoot, hold for power", "slide"},
            {"I", "High ball, cross", "call for help"},
            {"L", "Sprint: hold, or tap to keep running", ""},
            {"Penalty", "Aim up or down, then shoot. In goal: dive", ""},
            {"Esc", "Pause, hold for 3 s to leave", ""}};
  }
  r.text(0, 201, 33, "without the ball", kSoft);
  float y = 45;
  for (const Row& row : rows) {
    r.text(0, 20, y, row.key, kGold);
    r.text(0, 84, y, row.with, kWhite);
    r.text(0, 201, y, row.without, kSoft);
    y += pad ? 12 : 14;
  }
  r.shadow_text(0, 312, 165, hint("Z C: page   Enter: back", "Left, right: page   A: back"), kSoft, Align::Right);
}

void Game::draw_setup(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.rect(30, 8, 260, 141, kPanel);
  r.text(1, 160, 25, "Settings", kGold, Align::Center);
  const std::string rows[4][2] = {{"Sound", set_.sound ? "On" : "Off"},
                                  {"HDMI picture", set_.tv ? "Automatic" : "Off"},
                                  {"HDMI sound", set_.tv_sound ? "Monitor" : "Zero"},
                                  {"Controller", "Buttons ..."}};
  for (int i = 0; i < 4; ++i) {
    const float y = 31 + 21 * static_cast<float>(i);
    const bool on = i == item_;
    const Color c = on ? rgb(0x0A1226) : kWhite;
    if (on) r.rect(36, y, 248, 20, kGold);
    r.text(1, 44, y + 15, rows[i][0], c);
    r.text(1, 276, y + 15, rows[i][1], c, Align::Right);
  }
  r.text(0, 160, 130, tv_.empty() ? "No HDMI monitor connected" : tv_, kSoft, Align::Center);
  r.text(0, 160, 143, "Controllers: USB, or paired by Bluetooth", kSoft, Align::Center);
  r.shadow_text(0, 312, 163, hint("Enter: change   Esc: back", "A: change   B: back"), kSoft, Align::Right);
}

void Game::draw_buttons(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.rect(30, 6, 260, 144, kPanel);
  if (pad_ < 0) {
    r.text(1, 160, 62, "Controller", kGold, Align::Center);
    r.text(0, 160, 84, "Connect a controller and press a button.", kWhite, Align::Center);
    r.text(0, 160, 98, "The keyboard always plays with J, K, I and L.", kSoft, Align::Center);
    r.shadow_text(0, 312, 163, "Esc: back", kSoft, Align::Right);
    return;
  }
  r.text(1, 160, 22, style_name(pad_), kGold, Align::Center);
  const Buttons b = set_.buttons(pad_);
  for (int i = 0; i < kActions + 2; ++i) {
    const float y = 27 + 13.4f * static_cast<float>(i);
    const bool on = i == item_, asks = on && asking_ >= 0;
    const Color c = on ? rgb(0x0A1226) : kWhite;
    if (on) r.rect(36, y, 248, 13.4f, kGold);
    const std::string name = i == 0 ? "Preset" : i > kActions ? "Rumble" : action_name(static_cast<Action>(i - 1));
    const std::string value = i == 0 ? preset_name(set_.preset[pad_]) : i > kActions ? (set_.rumble ? "On" : "Off") :
                              asks ? "Press the new button" : buttons_for(b, pad_, static_cast<Action>(i - 1));
    r.text(0, 44, y + 10.5f, name, c);
    r.text(0, 276, y + 10.5f, value, on ? c : kSoft, Align::Right);
  }
  r.shadow_text(0, 312, 163, asking_ >= 0 ? "Start: cancel" : hint("Enter: change   Esc: back", "A: change   B: back"), kSoft, Align::Right);
}

std::string Game::remote_text() const {
  if (demo_) return "";
  return std::string(kTeams[teams_[0]].code) + "  " + number(m_.score[0]) + " - " + number(m_.score[1]) + "  " + kTeams[teams_[1]].code + "   " + minutes(m_);
}

void Game::draw_remote(Renderer& r) const {
  r.text(2, 160, 62, "ZEROKICK", kGold, Align::Center);
  r.text(1, 160, 90, "The picture is on the monitor", kWhite, Align::Center);
  r.text(1, 160, 116, remote_text(), kGold, Align::Center);
  r.text(0, 160, 150, pad_ < 0 ? "F Z X C run   J pass   K shoot   I high ball   L sprint" : "Play with the controller or the keyboard", kSoft, Align::Center);
}

}  // namespace zk
