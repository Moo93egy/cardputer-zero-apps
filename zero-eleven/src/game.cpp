#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "audio.h"
#include "device.h"
#include "smooth.h"

namespace ze {
namespace {

constexpr Color kWhite{255, 255, 255, 255}, kGold{184, 241, 60, 255}, kSoft{176, 206, 210, 255};
constexpr Color kPanel{8, 30, 38, 218}, kBlue{58, 130, 246, 255}, kGreen{74, 222, 128, 255}, kRed{240, 82, 82, 255};
constexpr Color kSecond{124, 200, 255, 255};  // player 2, as the ring under his player
constexpr const char* kSkies[] = {"Day", "Night", "Rain", "Rainy night"};
constexpr float kAfterGoal = 1.6f;  // seconds until the replay
constexpr size_t kPast = 234;  // steps kept for the replay
constexpr float kReplaySpeed = .55f;
constexpr int kReplayCut = 39;  // steps after the goal that the replay leaves out

std::string number(int n) { return std::to_string(n); }

int turn(int value, int by, int count) { return (value + by + count) % count; }

// Where this half begins and how long it is, in minutes of a real match
float from_minute(const Match& m) { return m.half < 2 ? 45.f * static_cast<float>(m.half) : 90.f + 15 * static_cast<float>(m.half - 2); }
float minutes_long(const Match& m) { return m.half < 2 ? 45 : 15; }

std::string minutes(const Match& m) {
  if (m.kicks[0]) return "Pens";
  const float shown = from_minute(m) + minutes_long(m) * m.clock / half_length(m);
  return number(std::min(static_cast<int>(shown) + 1, static_cast<int>(from_minute(m) + minutes_long(m)))) + "'";
}

// 1st 17:40, as on the board of a stadium
std::string match_clock(const Match& m) {
  if (m.drill != Drill::None) return "Training";
  if (m.phase == Phase::Shootout || m.kicks[0]) return "Penalties";
  const int s = static_cast<int>(60 * (from_minute(m) + std::min(1.f, m.clock / half_length(m)) * minutes_long(m)));
  return std::string(m.half == 0 ? "1st " : m.half == 1 ? "2nd " : "Extra ") + number(s / 60) + (s % 60 < 10 ? ":0" : ":") + number(s % 60);
}

struct View {
  float away, along, z, at, width, side, near, far, aslant;  // the camera stands `along` times the ball's side and `away` in front of it
};
constexpr View kViews[] = {{-58, .45f, 29, -.5f, 37, .8f, -15, 17, 0}, {-46, .55f, 33, -1, 34, .9f, -20, 18, 0}, {-60, .4f, 33, -.5f, 50, .6f, -10, 12, 0},
                           {-58, .45f, 29, 0, 26, .95f, -22, 20, 0},   {-50, .5f, 14, 0, 34, .85f, -17, 18, 0},  {-46, .5f, 27, 0, 38, .8f, -16, 17, -24}};

}  // namespace

const char* Game::player_name(int player) const { const int s = side_of(player); return kTeams[teams_[s]].squad[sheets_[s].line[player % kTeam]].name; }

Game::Game(uint32_t seed, const Settings& settings, Link* link) : set_(settings), seed_(seed), link_(link) {
  past_.reserve(2 * kPast);
  audio::enable(set_.sound);
  audio::volume(.125f * static_cast<float>(set_.effects), .125f * static_cast<float>(set_.crowd));
  look_.size = 1 - .1f * static_cast<float>(set_.players);
  demo();
}

void Game::go(Screen s) {
  screen_ = s;
  item_ = 0;
  since_ = 0;
  waiting_ = false;
  if (s == Screen::Title || s == Screen::Match || s == Screen::Lobby) way_.clear();
}

void Game::open(Screen s) {
  way_.push_back({screen_, item_});
  go(s);
}

void Game::back() {
  const auto [screen, item] = way_.empty() ? std::pair{Screen::Title, 0} : way_.back();
  if (!way_.empty()) way_.pop_back();
  go(screen);
  item_ = item;
}

std::string Game::hint(const char* keys, const char* buttons) const {
  static constexpr char kLetters[] = "ABXY";
  if (pad_ < 0) return keys;
  std::string out;
  for (const char* p = buttons; *p; ++p) {
    const char* const found = p[1] == ':' && (p == buttons || p[-1] == ' ') ? std::strchr(kLetters, *p) : nullptr;
    // A means yes on copies of the NES controller, and it is the right one.
    if (found) out += button_name(pad_, pad_ == kRetroStyle && *p != 'X' ? (*p == 'A' ? kRight : kBottom) : static_cast<int>(found - kLetters));
    else out += *p;
  }
  return out;
}

std::string Game::label(Action a, int pad) const { return button_for(set_.buttons(std::max(pad, 0)), std::max(pad, 0), a); }

// What to press, in one line
std::string Game::main_keys(int pad) const {
  if (pad < 0) return "J pass  K shoot  I high ball  L sprint";
  return label(Action::Pass, pad) + " pass  " + label(Action::Shoot, pad) + " shoot  " + label(Action::High, pad) + " high  " +
         (pad == kRetroStyle ? "Direction twice: sprint" : label(Action::Sprint, pad) + " sprint");
}

void Game::set_pad(const Pad* pad) {
  pad_ = pad ? static_cast<int>(pad->style()) : -1;
  one_.pad = pad_, one_.x = one_.y = 0;
  if (pad) pad->stick(one_.x, one_.y);
}

void Game::set_hand(int side, bool there, const Pad* pad, const Held& held) {
  Hand& h = hands_[side];
  h.there = there, h.held = held;
  h.pad = pad ? static_cast<int>(pad->style()) : -1, h.x = h.y = 0;
  if (pad) pad->stick(h.x, h.y);
}

void Game::shake(int side, float force, int ms) {
  Rumble& r = rumble_[two_ ? side : 0];
  if (set_.rumble && force >= r.force) r = {force, ms, two_ ? hands_[side].from : -1};
}

// Shirts for the chosen teams. The second team changes if both look alike.
void Game::dress(int shirts) {
  const Team &a = kTeams[teams_[0]], &b = kTeams[teams_[1]];
  look_.team[0] = teams_[0], look_.team[1] = teams_[1];
  look_.me = me_;
  look_.kits[0] = a.home;
  look_.kits[1] = clash(a.home, b.home) ? b.away : b.home;
  if (shirts) look_.kits[0] = shirts < 3 ? a.home : a.away, look_.kits[1] = shirts % 2 ? b.home : b.away;
  constexpr Kit kKeepers[4] = {{0x3DC76D, 0x1F3D33, 0x3DC76D}, {0xF7C52A, 0x2A2A30, 0xF7C52A}, {0xF08030, 0x2A2A30, 0xF08030}, {0xB46CF0, 0x2A2440, 0xB46CF0}};
  for (int s = 0; s < 2; ++s)
    for (const Kit& k : kKeepers)
      if (!clash(look_.kits[0], k) && !clash(look_.kits[1], k) && (s == 0 || !clash(look_.keepers[0], k))) {
        look_.keepers[s] = k;
        break;
      }
  load_sheets();
  fill_match(m_);
}

// Every side plays as it was set up, over Wi-Fi as both have agreed.
void Game::load_sheets() {
  for (int s = 0; s < 2; ++s) {
    sheets_[s] = online_ ? link_->sheet(s) : set_.sheet(teams_[s]);
    std::fill(form_[s], form_[s] + kSquad, int8_t{0});
  }
}

void Game::fill_match(Match& m) {
  for (int s = 0; s < 2; ++s) {
    put_on(m, s, kTeams[teams_[s]], sheets_[s], form_[s]);
    std::copy(sheets_[s].line, sheets_[s].line + kTeam, look_.who + s * kTeam);
  }
}

void Game::reset_match() {
  phase_ = m_.phase;
  replay_ = -1;
  replayed_ = false;
  past_.clear();
  for (int s = 0; s < 2; ++s) told_[s] = static_cast<uint16_t>(m_.active[s] | (m_.push[s] + kMostPush) << 12), order_shown_[s] = 99;
  banner_ = {};
  left_ = 0;
  before_ = shown_ = m_;
}

// The computer plays both sides behind the menus.
void Game::demo() {
  demo_ = true;
  cup_match_ = training_ = false;
  online_ = false;
  me_ = 0;
  teams_[0] = set_.team, teams_[1] = set_.rival;
  look_.stadium = set_.stadium;
  look_.weather = static_cast<Weather>(set_.weather());
  m_ = Match{};
  m_.cpu[0] = m_.cpu[1] = true;
  m_.level[0] = m_.level[1] = Level::Normal;
  m_.half_time = 120;
  dress();
  start_match(m_, seed_ = seed_ * 1664525u + 1013904223u);
  reset_match();
}

// Line-ups, form and shirts. The demo goes on behind the menu with these teams.
void Game::arrange(int mine, int theirs) {
  online_ = false;
  me_ = 0;
  teams_[0] = mine, teams_[1] = theirs;
  dress(cup_match_ ? 0 : set_.shirts);
  if (cup_match_) {  // whoever has too many cards makes room for the best one of the bench
    Sheet& s = sheets_[0];
    for (int i = 0; i < kTeam; ++i) {
      if (!(set_.cup.banned >> s.line[i] & 1)) continue;
      const Role role = kFormations[s.formation].places[i].role;
      int best = -1;
      for (int k = kTeam; k < kSquad; ++k)
        if (!(set_.cup.banned >> s.line[k] & 1) && (best < 0 || rating_in(kTeams[mine].squad[s.line[k]], role) > rating_in(kTeams[mine].squad[s.line[best]], role))) best = k;
      if (best >= 0) std::swap(s.line[i], s.line[best]);
    }
  }
  if (set_.form)
    for (auto& side : form_)
      for (int8_t& f : side) {
        constexpr int8_t kFeels[] = {-2, -1, -1, 0, 0, 0, 0, 1, 1, 2};
        f = kFeels[(seed_ = seed_ * 1664525u + 1013904223u) / 7919 % 10];
      }
}

void Game::prepare() {
  if (training_) arrange(set_.team, set_.rival);
  else if (cup_match_) arrange(set_.team = set_.cup.team[set_.cup.me], set_.cup.my_rival());
  else arrange(set_.team, set_.rival);
  // Shirts and sky of the match to come
  look_.stadium = set_.stadium;
  look_.weather = static_cast<Weather>(set_.weather());
  if (screen_ != Screen::Ready) go(Screen::Ready);
}

void Game::kick_off() {
  const std::string names = kTeams[teams_[0]].name + std::string("  -  ") + kTeams[teams_[1]].name;
  if (cup_match_) {
    const Cup& cup = set_.cup;
    // The sky changes from match to match; the final is at night.
    const int weather = cup.round == kCupRounds - 1 ? static_cast<int>(Weather::Night) : (cup.round + cup.me) % 3;
    look_.stadium = (cup.round + cup.me) % kStadiums;
    look_.weather = static_cast<Weather>(weather);
    begin(cup.level, cup.knockout() ? Ending::Golden : Ending::Draw);
    announce(cup.knockout() ? round_name(cup.round) : "", names, kWhite, 2.6f);
    return;
  }
  look_.stadium = set_.stadium;
  look_.weather = static_cast<Weather>(set_.weather());
  begin(set_.level, static_cast<Ending>(set_.ending));
  announce("", training_ ? choice(&Settings::exercise).words(set_.exercise) : names, kWhite, 2.2f);
}

// A match on this device alone, with the line-ups of arrange()
void Game::begin(int level, Ending ending) {
  demo_ = online_ = false;
  me_ = 0;
  m_ = Match{};
  m_.cpu[0] = false, m_.cpu[1] = !two_;
  m_.level[0] = Level::Normal;
  m_.level[1] = two_ ? Level::Normal : static_cast<Level>(level);
  m_.ending = ending;
  m_.cards = set_.cards && !training_;
  if (training_) {
    m_.drill = static_cast<Drill>(set_.exercise + 1);
    if (!set_.opponents) m_.off = ((1u << (kTeam - 1)) - 1) << (kTeam + 1);
  }
  m_.half_time = static_cast<float>(set_.half());
  m_.offside = set_.offside;
  changes_[0] = changes_[1] = 0, gone_[0] = gone_[1] = yellow_ = red_ = 0;
  sheets_[0].manual = set_.manual != 0;
  if (two_) sheets_[1].manual = set_.manual != 0;
  fill_match(m_);
  seed_ = seed_ * 1664525u + 1013904223u;
  if (set_.kind == 1 && !cup_match_ && !training_) start_penalties(m_, seed_);
  else start_match(m_, seed_);
  reset_match();
  hint_ = 7;
  cheer_ = .6f;
  go(Screen::Match);
}

// --- The cup ------------------------------------------------------------------------

void Game::open_cup() {
  if (!demo_) demo();
  for_cup_ = true, giving_up_ = training_ = cup_match_ = false;
  cup_page_ = set_.cup.knockout() ? kCupGroups : set_.cup.me / 4;
  go(set_.cup.running ? Screen::Cup : Screen::Mine);
}

void Game::cup_kick_off() {
  training_ = false, cup_match_ = true;
  prepare();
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

// --- Two people, one device ----------------------------------------------------------

// Whoever presses a button first is player 1.
void Game::key_join(unsigned code, int from, bool ok, bool esc) {
  Hand* const mine = from == hands_[0].from ? &hands_[0] : from == hands_[1].from ? &hands_[1] : nullptr;
  if (mine && esc) mine->from = -1;
  else if (mine && ok && hands_[0].from >= 0 && hands_[1].from >= 0) return go(Screen::Mine);
  if (mine ? esc && hands_[0].from < 0 && hands_[1].from < 0 : esc && from == 0) return go(Screen::Title), item_ = 3, void();
  if (mine || (from == 0 ? !ok : code < key::kSouth || code > key::kStart)) return;
  for (Hand& h : hands_) {
    if (h.from >= 0) continue;
    h = {}, h.from = from, h.pad = pad_;
    audio::play(Sfx::Whistle, .3f);
    return;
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
  demo_ = cup_match_ = training_ = false;
  online_ = true;
  me_ = link_->hosting() ? 0 : 1;
  teams_[0] = link_->team(0), teams_[1] = link_->team(1);
  look_.weather = static_cast<Weather>(link_->weather());
  look_.stadium = static_cast<int>(link_->seed() / 16 % kStadiums);
  dress();
  m_ = link_->game().now();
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
    if (online_ || screen_ == Screen::Lobby || screen_ == Screen::Room || (!way_.empty() && way_.front().first == Screen::Room)) open_lobby();
    return;
  }
  const bool any = !link_->found().empty();
  if (screen_ == Screen::Lobby && any && !found_any_ && item_ == 0) item_ = 1;  // most likely the one to join
  found_any_ = any;
  if (screen_ == Screen::Lobby && link_->state() == Link::State::Room) {
    notice_.clear();
    choose_online(false);
    link_->set_weather(set_.weather());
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
  const Input keys = screen_ == Screen::Match ? read_keys(held, one_, me_) : Input{};
  left_ += dt;
  while (left_ >= kDt * .5f) {
    left_ -= kDt;
    if (g.should_wait()) continue;
    before_ = g.now();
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
    if (m->phase == Phase::Goal && !replayed_ && m->timer > kAfterGoal && past_.size() > 200) start_replay();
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

void Game::key(unsigned code, int from) {
  int dx = 0, dy = 0;
  bool ok = false, esc = false, weather = false, pause = false, setup = false;
  if (screen_ == Screen::Buttons && asking_ >= 0) return key_buttons(code, 0, 0, false, code == key::kEsc || code == key::kStart);
  if (two_ && from > 0 && from != hands_[0].from && from != hands_[1].from && code >= key::kSouth && code <= key::kStart)
    for (Hand& h : hands_)
      if (h.from >= 0 && !h.there) {  // his controller is gone; this is the new one, or the same one connected again
        h = {}, h.from = from, h.pad = pad_;
        audio::play(Sfx::Ok);
        return;
      }
  const unsigned raw = code;
  if (pad_ == kRetroStyle && screen_ != Screen::Match) {  // A means yes on these, and it is the right one
    if (code == key::kSouth) code = key::kEast;
    else if (code == key::kEast) code = key::kSouth;
  }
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
    case key::kJ: case key::kNorth: setup = true; break;
    default: if (screen_ != Screen::Join) return;
  }
  if (screen_ == Screen::Join) return key_join(raw, from, ok, esc);
  if (weather && screen_ != Screen::Room && screen_ != Screen::Cup && screen_ != Screen::Tactics) return;
  if (setup && screen_ != Screen::Room) return;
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
  // Each of two people chooses his own team.
  if (two_ && ((screen_ == Screen::Mine && from == hands_[1].from) || (screen_ == Screen::Theirs && from == hands_[0].from))) return;
  audio::play(ok || esc ? Sfx::Ok : Sfx::Move);
  switch (screen_) {
    case Screen::Title:
      item_ = turn(item_, dy, 8);
      if (!ok) break;
      if (item_ < 5) training_ = cup_match_ = for_cup_ = two_ = false;
      if (item_ == 0) go(Screen::Mine);
      else if (item_ == 1) open_cup();
      else if (item_ == 2) training_ = true, go(Screen::Mine);
      else if (item_ == 3) two_ = true, go(Screen::Join);
      else if (item_ == 4 && link_) notice_.clear(), open_lobby();
      else if (item_ == 5) page_ = pad_ >= 0, open(Screen::Help);
      else if (item_ == 6) open(Screen::Setup);
      else if (item_ == 7) quit_ = true;
      break;
    case Screen::Mine:
    case Screen::Theirs: {
      const bool mine = screen_ == Screen::Mine;
      if (esc) {
        go(!mine ? Screen::Mine : two_ ? Screen::Join : Screen::Title);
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
      if (ok) go(mine && !for_cup_ && !training_ ? Screen::Theirs : Screen::Options);
      break;
    }
    case Screen::Options: {
      if (esc) {
        go(for_cup_ || training_ ? Screen::Mine : Screen::Theirs);
        break;
      }
      const std::vector<int Settings::*> rows = choices();
      item_ = turn(item_, dy, static_cast<int>(rows.size()) + 1);
      if (dx && item_ < static_cast<int>(rows.size())) change(rows[static_cast<size_t>(item_)], dx);
      if (ok && for_cup_) {
        set_.cup.start(set_.team, set_.level, seed_ = seed_ * 1664525u + 1013904223u);
        open_cup();
      } else if (ok) {
        prepare();
      }
      break;
    }
    case Screen::Ready: {
      if (esc) {
        if (cup_match_) open_cup();
        else {
          const bool training = training_;
          demo(), training_ = training, go(Screen::Options), item_ = static_cast<int>(choices().size());
        }
        break;
      }
      const bool both = !cup_match_ && !training_;  // the opponent of a cup sets up his team himself
      item_ = turn(item_, dy, both ? 5 : 4);
      if (!ok) break;
      switch (item_ + (!both && item_ > 1)) {
        case 0: kick_off(); break;
        case 1: open_tactics(0); break;
        case 2: open_tactics(1); break;
        case 3: open(Screen::Setup); break;
        default: page_ = pad_ >= 0, open(Screen::Help);
      }
      break;
    }
    case Screen::Pause:
      if (esc) {
        go(Screen::Match);
        break;
      }
      item_ = turn(item_, dy, online_ ? 4 : two_ ? 6 : 5);
      if (!ok) break;
      // Over Wi-Fi the match goes on, so the setup is done before it; strategies work there too.
      switch (online_ && item_ > 0 ? item_ + 1 : two_ && item_ > 1 ? item_ - 1 : item_) {
        case 0: go(Screen::Match); break;
        case 1: open_tactics(two_ ? item_ - 1 : me_); break;
        case 2: page_ = pad_ >= 0, open(Screen::Help); break;
        case 3: open(Screen::Setup); break;
        default:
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
      if (item_ == 0) prepare();
      else if (item_ == 1) demo(), for_cup_ = false, go(Screen::Mine);
      else demo(), go(Screen::Title);
      break;
    case Screen::Help:
      if (dx) page_ = !page_;
      if (ok || esc) back();
      break;
    case Screen::Setup: {
      const std::vector<int Settings::*> rows = choices();
      item_ = turn(item_, dy, static_cast<int>(rows.size()) + 1);
      if (esc) {
        for (int s = 0; s < 2; ++s)
          if (!online_ && person(s)) sheets_[s].manual = m_.plan[s].manual = set_.manual != 0;
        back();
      } else if (item_ < static_cast<int>(rows.size())) {
        if (dx || ok) change(rows[static_cast<size_t>(item_)], dx ? dx : 1);
      } else if (ok) {
        open(Screen::Buttons);
      }
      break;
    }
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
        notice_ = "Both need the same version of Zero Eleven.";
      } else {
        link_->join(static_cast<size_t>(item_ - 1));
      }
      break;
    }
    case Screen::Room: {
      const bool ready = link_->mine().ready;
      if (esc) {
        if (ready) choose_online(false);
        else notice_.clear(), open_lobby();
        break;
      }
      if (weather && link_->hosting()) {
        const int next = turn(set_.weather(), 1, kWeathers);
        set_.daytime = next % 2, set_.rain = next / 2;
        link_->set_weather(next);
      }
      if (setup && !ready) {
        open_tactics(link_->hosting() ? 0 : 1);
        break;
      }
      if ((dx || dy) && !ready) {
        const int group = turn(set_.team / kTeamsPerGroup, dx, kGroupCount), row = turn(set_.team % kTeamsPerGroup, dy, kTeamsPerGroup);
        set_.team = group * kTeamsPerGroup + row;
        if (set_.rival == set_.team) set_.rival = turn(set_.team, 1, kTeamCount);
      }
      choose_online(ok ? !ready : ready);
      break;
    }
    case Screen::Cup: key_cup(dx, ok, esc, weather); break;
    case Screen::Tactics: key_tactics(dx, dy, ok, esc, weather); break;
    case Screen::Match: case Screen::Join: break;
  }
}

// The line-up goes along, so that both devices reckon with the same.
void Game::choose_online(bool ready) {
  Sheet sheet = set_.sheet(set_.team);
  sheet.manual = set_.manual != 0;
  link_->choose(set_.team, sheet, ready);
}

std::vector<int Settings::*> Game::choices() const {
  using S = Settings;
  if (screen_ == Screen::Setup)
    return {&S::camera, &S::zoom, &S::height, &S::players, &S::map, &S::names, &S::score, &S::orders, &S::speed, &S::manual, &S::sound, &S::effects, &S::crowd, &S::tv, &S::tv_sound};
  if (training_) return {&S::exercise, &S::opponents, &S::level, &S::daytime, &S::rain, &S::stadium};
  if (for_cup_) return {&S::level, &S::length, &S::cards, &S::offside, &S::form, &S::changes};
  if (two_ && set_.kind == 1) return {&S::kind, &S::daytime, &S::rain, &S::stadium, &S::shirts, &S::form};
  if (two_) return {&S::kind, &S::length, &S::ending, &S::daytime, &S::rain, &S::stadium, &S::shirts, &S::form, &S::cards, &S::offside, &S::changes};
  if (set_.kind == 1) return {&S::kind, &S::level, &S::daytime, &S::rain, &S::stadium, &S::shirts, &S::form};
  return {&S::kind, &S::level, &S::length, &S::ending, &S::daytime, &S::rain, &S::stadium, &S::shirts, &S::form, &S::cards, &S::offside, &S::changes};
}

void Game::change(int Settings::*value, int by) {
  const Choice& c = choice(value);
  int& v = set_.*value;
  v = c.low + turn(v - c.low, by, c.high - c.low + 1);
  audio::enable(set_.sound);
  audio::volume(.125f * static_cast<float>(set_.effects), .125f * static_cast<float>(set_.crowd));
  look_.size = 1 - .1f * static_cast<float>(set_.players);
  if (screen_ == Screen::Options && !for_cup_) look_.stadium = set_.stadium, look_.weather = static_cast<Weather>(set_.weather());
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
    back();
    return;
  }
  if (pad_ < 0 && !(dy || dx)) return;  // these belong to a controller
  item_ = turn(item_, dy, kActions + 2);
  if (pad_ < 0) return;
  if (item_ == 0 && (dx || ok)) set_.preset[pad_] = turn(set_.preset[pad_], dx ? dx : 1, kPresets + 1);
  else if (item_ == kActions + 1 && (dx || ok)) set_.rumble = !set_.rumble, shake(0, .7f, 200), rumble_[0].from = -1;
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
  for (int s = 0; s < 2; ++s) {
    if (!person(s)) continue;
    const Player& mine = m.pl[std::max<int>(m.sel[s], 0)];
    if (e & kEvShot && side_of(std::max<int>(m.ball.last, 0)) == s) shake(s, .35f, 90);
    if (e & (kEvTackle | kEvFoul) && (mine.act == Act::Slide || mine.act == Act::Fall)) shake(s, .6f, 180);
    // Two controllers on one port never shake at the same time: together they may need more power than it has.
    if (two_ && s != (e & kEvGoal ? m.side : side_of(std::max<int>(m.ball.last, 0)))) continue;
    if (e & kEvPost) shake(s, .6f, 220);
    if (e & kEvSave) shake(s, .4f, 150);
    if (e & kEvGoal) shake(s, m.side == s ? 1.f : .6f, m.side == s ? 600 : 300);
  }
  const bool ours = person(m.side);
  if (e & kEvBounce) audio::play(Sfx::Bounce, .35f);
  if (e & kEvPost) audio::play(Sfx::Post, .8f), excite_ = 1;
  if (e & kEvTackle) audio::play(Sfx::Tackle, .7f);
  if (e & kEvSave) audio::play(Sfx::Save, .8f), excite_ = 1;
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

  if (e & kEvOffside) {
    announce("", std::string("Offside  ") + kTeams[teams_[1 - m.side]].code, kWhite, 1.6f);
    return;
  }
  if (e & (kEvYellow | kEvRed) && m.carded >= 0) {
    if (side_of(m.carded) == me_) (e & kEvRed ? red_ : yellow_) |= 1u << sheets_[me_].line[m.carded % kTeam];
    announce("", std::string(e & kEvYellow && e & kEvRed ? "Second yellow card  " : e & kEvRed ? "Red card  " : "Yellow card  ") + player_name(m.carded), e & kEvRed ? kRed : rgb(0xFFE04A), 2.2f);
    return;
  }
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
    if (m.phase == Phase::HalfTime && m.half == 1) announce("EXTRA TIME", m.ending == Ending::Golden ? "The next goal wins" : "Twice 15 minutes", kGold, 3.3f);
    if (m.phase == Phase::HalfTime && m.half == 2) announce("CHANGE OF ENDS", "", kWhite, 3.3f);
    if (m.phase == Phase::Shootout && m.kicks[0] == 0) announce("PENALTIES", std::string("Aim, then hold and let go of ") + (two_ ? "shoot" : hint("K", label(Action::Shoot).c_str())), kGold, 2.6f);
    if (m.phase == Phase::FullTime) cheer_ = 1;
  }
}

void Game::tick(const Input in[2]) {
  before_ = m_;
  step(m_, in);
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
  // Strategies: keys of their own, or the buttons while another one is held
  for (unsigned i = 0; i < 6; ++i)
    if (held(key::k1 + i) || held(key::kQ + i)) in.order = static_cast<uint8_t>(i + 1);
  if (does[static_cast<size_t>(Action::Orders)]) {
    constexpr unsigned kOrdersOn[] = {kBottom, kRight, kLeft, kTop, kL1, kR1};
    for (unsigned i = 0; i < 6; ++i)
      if (held(key::kSouth + kOrdersOn[i])) in.order = static_cast<uint8_t>(i + 1);
    std::fill(std::begin(does), std::end(does), false);
  }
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
  if (down && !hand.sprint_down) hand.since = clock_, hand.running = !hand.running;
  if (!down && hand.sprint_down && clock_ - hand.since > .25) hand.running = false;
  hand.sprint_down = down;
  const int who = m_.sel[side];
  if ((!in.mx && !in.my) || (!down && who >= 0 && m_.pl[who].stamina < .04f)) hand.running = false;
  in.sprint = down || hand.running;
  return in;
}

void Game::solo(float dt, const Held& held) {
  if (replay_ >= 0 || !(screen_ == Screen::Match || demo_)) return;
  Input in[2];
  for (int s = 0; s < 2; ++s) {
    if (!person(s)) continue;
    if (!two_) in[s] = read_keys(held, one_, s);
    else if (hands_[s].held) in[s] = read_keys(hands_[s].held, hands_[s], s);
  }
  left_ += demo_ ? dt : dt * (1 + .1f * static_cast<float>(set_.speed));
  while (left_ >= kDt * .5f) {  // half a step of slack keeps one step per picture at 60 pictures a second
    left_ -= kDt;
    tick(in);
    // Show the goal again. The state before is kept.
    if (!demo_ && !training_ && m_.phase == Phase::Goal && !replayed_ && m_.timer > kAfterGoal && past_.size() > 200) {
      start_replay();
      break;
    }
  }
  if (demo_ && m_.phase == Phase::FullTime) demo();
  if (!demo_ && m_.phase == Phase::FullTime && m_.timer > 2.5f) {
    if (cup_match_) set_.cup.punish(yellow_, red_), set_.cup.finish(m_.score[0], m_.score[1], m_.pens[0], m_.pens[1]);
    go(Screen::Result);
    banner_.t = 99;
  }
}

void Game::update(float dt, const Held& held) {
  clock_ += dt;
  dt = std::min(dt, .1f);
  time_ += dt;
  since_ += dt;
  banner_.t += dt;
  hint_ -= dt;
  if (link_) watch_link();
  for (Hand& h : hands_) {
    if (!two_ || h.from < 0 || h.there) continue;
    if (screen_ == Screen::Join) h.from = -1;
    if (screen_ == Screen::Match) go(Screen::Pause), waiting_ = true;  // until he has a controller again
    back_ = 0;
  }
  if (waiting_ && (back_ += dt) > 1) go(Screen::Match);
  if (replay_ >= 0) {
    if (online_ || screen_ == Screen::Match) replay_ += dt * kReplaySpeed / kDt;
    if (replay_ >= static_cast<float>(static_cast<int>(past_.size()) - kReplayCut)) replay_ = -1;
  }
  if (online_) online(dt, held);
  else solo(dt, held);
  // The crowd follows the ball towards the goals.
  const float close = std::clamp((std::fabs(m_.ball.x) - 20) / 20, 0.f, 1.f);
  excite_ = std::max(excite_ - dt * .35f, m_.phase == Phase::Play ? close * .6f : 0.f);
  cheer_ = std::max(0.f, cheer_ - dt * .2f);
  audio::crowd(m_.phase == Phase::Goal && !demo_ && !replayed_ ? .6f : 0);  // the crowd is only heard after a goal
  for (int s = 0; s < 2; ++s) {  // an order was given or taken back: say so
    order_shown_[s] += dt;
    if (!person(s)) continue;
    uint16_t& told = told_[s];
    const uint16_t now = static_cast<uint16_t>(m_.active[s] | (m_.push[s] + kMostPush) << 12);
    if (now != told && m_.timer > .1f) {
      const int changed = (now ^ told) & 0xFFF & now, gone = (now ^ told) & 0xFFF & told;
      constexpr const char* kStands[] = {"All in defence", "Defensive", "Balanced", "Attacking", "All in attack"};
      for (int o = 1; o < kOrders; ++o)
        if ((changed ? changed : gone) >> o & 1) order_text_[s] = order_name(static_cast<Order>(o)) + std::string(changed ? "" : ": off");
      if (now >> 12 != told >> 12) order_text_[s] = kStands[now >> 12];
      order_shown_[s] = 0;
    }
    told = now;
  }
  choose_shown();
  aim_camera(dt);
}

void Game::choose_shown() {
  if (replay_ >= 0) {
    const size_t i = static_cast<size_t>(replay_);
    shown_ = between(past_[i], past_[std::min(i + 1, past_.size() - 1)], replay_ - static_cast<float>(i));
  } else {
    shown_ = between(before_, m_, left_ / kDt + .5f);
  }
}

void Game::aim_camera(float dt) {
  if (replay_ >= 0) {  // low, from the grass beside the penalty area, following the ball
    const Match& r = shown_;
    const float goal = m_.ball.x > 0 ? 1.f : -1.f;
    camera_.eye = {goal * (kHalfX - 17), -20, 4.2f};
    const V3 at{r.ball.x * .8f + goal * 6, r.ball.y * .6f, 1.4f};
    const float k = 1 - std::exp(-dt * 6);
    camera_.at = {camera_.at.x + (at.x - camera_.at.x) * k, camera_.at.y + (at.y - camera_.at.y) * k, at.z};
    camera_.focal = 330;
    return;
  }
  if (demo_ && screen_ != Screen::Setup) {
    const float a = time_ * .11f;
    const float k = 1 - std::exp(-dt * 1.5f);
    cam_x_ += (shown_.ball.x * .75f - cam_x_) * k;
    cam_y_ += (shown_.ball.y * .5f - cam_y_) * k;
    camera_ = {{cam_x_ + 9 * std::sin(a), cam_y_ - 27, 9.5f + 1.5f * std::sin(a * 1.7f)}, {cam_x_, cam_y_, .8f}, 330};
    return;
  }
  // From the near stand; which way the settings say
  const View& view = kViews[set_.camera];
  const float ahead = std::clamp(shown_.ball.x + std::clamp(shown_.ball.vx, -12.f, 12.f) * .35f, -kHalfX + 12, kHalfX - 12);
  const float side = std::clamp(shown_.ball.y * view.side, view.near, view.far);
  const float k = 1 - std::exp(-dt * 3.2f);
  cam_x_ += (ahead - cam_x_) * k;
  cam_y_ += (side - cam_y_) * k;
  const V3 eye{cam_x_ * .84f + view.aslant, cam_y_ * view.along + view.away, view.z * (1 + .14f * static_cast<float>(set_.height))}, at{cam_x_, cam_y_ + view.at, .5f};
  const V3 way = at - eye;
  const float width = view.width * (1 - .09f * static_cast<float>(set_.zoom));  // metres across the middle of the picture
  camera_ = {eye, at, kScreenW / width * std::sqrt(dot(way, way))};
}

// --- Drawing -----------------------------------------------------------------------

void Game::draw(Renderer& r) {
  const bool again = replay_ >= 0;
  Match shown = shown_;
  if (again || demo_ || (m_.phase != Phase::Play && m_.phase != Phase::Restart)) shown.cpu[0] = shown.cpu[1] = true;  // no rings
  const float cheer = std::clamp(again ? .4f : cheer_ + .25f * excite_, 0.f, 1.f);
  r.world(shown, look_, camera_, time_, cheer);
  if (rains(look_.weather))
    for (int i = 0; i < 46; ++i) {
      const float n = static_cast<float>(i), fall = std::fmod(time_ * (320 + 9 * static_cast<float>(i % 7)) + n * 71, 190.f);
      r.rect(std::fmod(n * 53.7f, 330.f) - fall * .08f, fall - 10, 1, 7, rgb(0xDCE8F8, 70));
    }
  switch (screen_) {
    case Screen::Title: draw_title(r); break;
    case Screen::Mine:
      draw_choice(r, 0, set_.team, -1, two_ ? "Player 1" : "Your team", two_ ? "choose your team" : for_cup_ ? "for the cup" : training_ ? "for the training" : "", hint("Z C: continent   F X: team", "Left, right: continent"), hint("Enter: next   Esc: back", "A: next   B: back"));
      break;
    case Screen::Theirs:
      draw_choice(r, 1, set_.rival, set_.team, two_ ? "Player 2" : "Your opponent", std::string("against ") + kTeams[set_.team].name,
                  hint("Z C: continent   F X: team", "Left, right: continent"), hint("Enter: next   Esc: back", "A: next   B: back"));
      break;
    case Screen::Join: draw_join(r); break;
    case Screen::Lobby: draw_lobby(r); break;
    case Screen::Room: draw_room(r); break;
    case Screen::Options: draw_options(r); break;
    case Screen::Match: draw_match(r); break;
    case Screen::Pause: draw_match(r), draw_pause(r); break;
    case Screen::Result: draw_result(r); break;
    case Screen::Help: draw_help(r); break;
    case Screen::Setup: draw_match(r), draw_setup(r); break;
    case Screen::Buttons: draw_buttons(r); break;
    case Screen::Cup: draw_cup(r); break;
    case Screen::Tactics: draw_tactics(r); break;
    case Screen::Ready: draw_ready(r); break;
  }
}

void Game::draw_menu(Renderer& r, const std::vector<std::string>& items, float x, float y, float w, float step) {
  for (size_t i = 0; i < items.size(); ++i) {
    const float top = y + step * static_cast<float>(i);
    const bool on = static_cast<int>(i) == item_;
    if (on) r.rect(x, top, w, step - 1, kGold);
    r.text(1, x + 8, top + step - 5 + (step < 19 ? 1.f : 0.f), items[i], on ? rgb(0x08222A) : kWhite);
  }
}

void Game::draw_title(Renderer& r) {
  r.fade(0, 0, 210, kScreenH, rgb(0x061A22, 235), rgb(0x061A22, 0));
  r.shadow_text(2, 14, 44, "ZERO", kWhite);
  r.shadow_text(2, 22 + Renderer::width(2, "ZERO"), 44, "ELEVEN", kGold);
  draw_menu(r, {"Match", "Cup", "Training", "Two players", "Wi-Fi match", "Controls", "Settings", "Quit"}, 10, 51, 122, 14.5f);
  r.shadow_text(0, 312, 163, hint("F X: choose   Enter: select", "A: select"), kSoft, Align::Right);
}

void Game::draw_choice(Renderer& r, int side, int chosen, int taken, const std::string& title, const std::string& note,
                       const std::string& keys, const std::string& more) {
  const int group = chosen / kTeamsPerGroup;
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 120));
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
    const float y = 52 + 16 * static_cast<float>(i);
    const bool on = n == chosen;
    if (on) r.rect(8, y, 154, 16, kGold);
    r.rect(13, y + 3, 5, 10, rgb(t.home.shirt));
    r.rect(18, y + 3, 5, 10, rgb(t.home.shorts));
    r.text(1, 29, y + 13, t.name, on ? rgb(0x08222A) : n == taken ? rgb(0x64748B) : kWhite);
  }

  const Team& t = kTeams[chosen];
  r.rect(170, 28, 144, 121, kPanel);
  const Kit& kit = look_.kits[side];
  r.rect(176, 34, 4, 22, rgb(kit.shirt));
  r.rect(180, 34, 4, 22, rgb(kit.shorts));
  r.text(1, 190, 50, t.code, kWhite);
  const Bars bars = bars_of(t);
  r.text(1, 306, 50, number(bars.overall), kGold, Align::Right);
  const char* names[] = {"Attack", "Midfield", "Defence"};
  const int values[] = {bars.attack, bars.midfield, bars.defence};
  for (int i = 0; i < 3; ++i) {
    const float y = 60 + 13 * static_cast<float>(i);
    r.text(0, 176, y + 9, names[i], kSoft);
    r.rect(226, y + 2, 64, 6, rgb(0x24424A));
    r.rect(226, y + 2, 64 * std::clamp((static_cast<float>(values[i]) - 45) / 50, .04f, 1.f), 6, kGreen);
    r.text(0, 308, y + 9, number(values[i]), kWhite, Align::Right);
  }
  // The best four
  int order[kSquad];
  for (int i = 0; i < kSquad; ++i) order[i] = i;
  std::stable_sort(order, order + kSquad, [&t](int a, int b) { return t.squad[a].rating > t.squad[b].rating; });
  for (int i = 0; i < 4; ++i) {
    const Person& p = t.squad[order[i]];
    const float y = 111 + 11.5f * static_cast<float>(i);
    r.text(0, 176, y, role_name(p.role), kSoft);
    r.text(0, 198, y, Renderer::fit(p.name, 88), kWhite);
    r.text(0, 308, y, number(p.rating), kGold, Align::Right);
  }
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, keys, kSoft);
  r.text(0, 312, 165, more, kSoft, Align::Right);
}

void Game::draw_join(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 120));
  r.rect(0, 0, kScreenW, 22, kPanel);
  r.text(1, 8, 16, "Two players", kWhite);
  r.text(0, 312, 15, "on this Zero", kSoft, Align::Right);
  for (int s = 0; s < 2; ++s) {
    const Hand& h = hands_[s];
    const float x = s ? 164.f : 8.f;
    r.rect(x, 30, 148, 84, kPanel);
    r.rect(x, 30, 148, 3, s ? kSecond : kGold);
    r.text(1, x + 74, 52, s ? "Player 2" : "Player 1", s ? kSecond : kGold, Align::Center);
    if (h.from < 0) {
      if (std::fmod(time_, 1.f) < .7f) r.text(0, x + 74, 80, "Press a button", kWhite, Align::Center);
    } else {
      r.text(0, x + 74, 76, h.pad < 0 ? "Keyboard" : style_name(h.pad), kWhite, Align::Center);
      r.text(0, x + 74, 96, "Ready", kGreen, Align::Center);
    }
  }
  const bool ready = hands_[0].from >= 0 && hands_[1].from >= 0;
  r.text(0, 160, 128, "Two controllers on a USB hub or by Bluetooth,", kSoft, Align::Center);
  r.text(0, 160, 141, "or one controller and the keyboard (Enter).", kSoft, Align::Center);
  r.rect(0, 153, kScreenW, 17, kPanel);
  if (ready) r.text(0, 8, 165, hint("Enter: next", "A: next"), kGold);
  r.text(0, 312, 165, hint("Esc: back", "B: back"), kSoft, Align::Right);
}

void Game::draw_lobby(Renderer& r) {
  const Link::State state = link_->state();
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 120));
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
              hint("J: team setup   ", "Y: team setup   ") + (link_->hosting() ? hint("L: ", "X: ") + sky : sky),
              mine.ready ? hint("Esc: change", "B: change") : hint("Enter: ready   Esc: leave", "A: ready   B: leave"));
  const std::string line = link_->waiting_for_them() ? "No answer from " + theirs.name : mine.ready ? "Ready. Waiting for " + theirs.name : "";
  if (line.empty()) return;
  const float w = Renderer::width(1, line) + 24;
  r.rect(160 - w / 2, 74, w, 24, rgb(0x061A22));
  r.rect(160 - w / 2, 74, w, 1, kGold), r.rect(160 - w / 2, 97, w, 1, kGold);
  r.text(1, 160, 91, line, kGold, Align::Center);
}

void Game::draw_rows(Renderer& r, const std::vector<Row>& rows, float x, float y, float w, int visible) {
  constexpr float kStep = 14;
  const int count = static_cast<int>(rows.size()), top = std::clamp(item_ - visible / 2, 0, std::max(0, count - visible));
  for (int k = 0; k < std::min(count, visible); ++k) {
    const int i = top + k;
    const auto& [label, value] = rows[static_cast<size_t>(i)];
    const bool on = i == item_;
    const float line = y + kStep * static_cast<float>(k);
    const Color c = on ? rgb(0x08222A) : kWhite;
    if (on) r.rect(x, line, w, kStep, kGold);
    r.text(0, x + 7, line + 10.5f, label, c);
    if (value.empty()) continue;
    const bool changes = value != "...";
    r.text(0, x + w - (changes ? 15 : 7), line + 10.5f, value, on ? c : kSoft, Align::Right);
    if (!on || !changes) continue;
    r.triangle(x + w - 9, line + 3, x + w - 9, line + 11, x + w - 5, line + 7, c);
  }
  if (count <= visible) return;
  const float h = kStep * static_cast<float>(visible), part = h * static_cast<float>(visible) / static_cast<float>(count);
  r.rect(x + w + 1, y + (h - part) * static_cast<float>(top) / static_cast<float>(count - visible), 2, part, kSoft);
}

void Game::draw_options(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 90));
  const Team &a = kTeams[set_.team], &b = kTeams[set_.rival];
  r.rect(20, 6, 280, 24, kPanel);
  r.rect(20, 6, 5, 24, rgb(look_.kits[0].shirt));
  r.text(1, 32, 23, a.name, kWhite);
  if (for_cup_ || training_) {
    r.text(0, 292, 22, training_ ? "Training" : "16 teams, groups, then knockout", kSoft, Align::Right);
  } else {
    r.rect(295, 6, 5, 24, rgb(look_.kits[1].shirt));
    r.text(1, 288, 23, b.name, kWhite, Align::Right);
  }
  std::vector<Row> rows;
  for (int Settings::*v : choices()) rows.push_back({choice(v).label, choice(v).words(set_.*v)});
  rows.push_back({for_cup_ ? "Start the cup" : "Go on", "..."});
  const int visible = std::min<int>(8, static_cast<int>(rows.size()));
  r.rect(50, 34, 220, 6 + 14 * static_cast<float>(visible), kPanel);
  draw_rows(r, rows, 53, 37, 212, visible);
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, hint("F X: choose   Z C: change", "Left, right: change"), kSoft);
  r.text(0, 312, 165, hint("Enter: next   Esc: back", "A: next   B: back"), kSoft, Align::Right);
}

// Both teams as they line up, before the first whistle
void Game::draw_ready(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 110));
  r.rect(0, 0, kScreenW, 22, kPanel);
  for (int s = 0; s < 2; ++s) {
    const Team& t = kTeams[teams_[s]];
    const Sheet& sheet = sheets_[s];
    const bool right = s == 1;
    r.rect(right ? 315 : 0, 0, 5, 22, rgb(look_.kits[s].shirt));
    r.text(1, right ? 309 : 11, 16, t.name, kWhite, right ? Align::Right : Align::Left);
    const float x = right ? 218 : 4;
    r.rect(x, 26, 98, 123, kPanel);
    r.text(0, x + 5, 36, kFormations[sheet.formation].name, kGold);
    if (training_ && right && !set_.opponents) {
      r.text(0, x + 5, 50, "Goalkeeper only", kSoft);
      continue;
    }
    for (int i = 0; i < kTeam; ++i) {
      const Person& p = t.squad[sheet.line[i]];
      const float y = 46 + 10 * static_cast<float>(i);
      const int feels = form_[s][sheet.line[i]];
      r.text(0, x + 5, y, role_name(kFormations[sheet.formation].places[i].role), kSoft);
      r.text(0, x + 24, y, Renderer::fit(p.name, feels ? 62 : 72), doer(t, sheet, Job::Captain) == i ? kGold : kWhite);
      if (feels > 0) r.triangle(x + 88, y - 2, x + 94, y - 2, x + 91, y - 7, feels > 1 ? kRed : rgb(0xF5B942));
      if (feels < 0) r.triangle(x + 88, y - 7, x + 94, y - 7, x + 91, y - 2, feels < -1 ? rgb(0x8B8BF0) : kBlue);
    }
  }
  r.rect(106, 26, 108, 123, kPanel);
  const std::string over = cup_match_ ? round_name(set_.cup.round) : training_ ? choice(&Settings::exercise).words(set_.exercise) : stadium_name(set_.stadium);
  r.text(0, 160, 37, over, kGold, Align::Center);
  std::vector<std::string> items{training_ ? "Start" : "Kick off", "Team setup", "Rival's setup", "Settings", "Controls"};
  if (two_) items[1] = "P1 setup", items[2] = "P2 setup";
  if (cup_match_ || training_) items.erase(items.begin() + 2);
  draw_menu(r, items, 108, 46, 104, 17);
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, set_.form ? "Arrows: form of the day" : hint("F X: choose", ""), kSoft);
  r.text(0, 312, 165, hint("Enter: select   Esc: back", "A: select   B: back"), kSoft, Align::Right);
}

void Game::draw_radar(Renderer& r) {
  constexpr float x = 127, y = 122, w = 66, h = 44;
  r.rect(x, y, w, h, rgb(0x0A1E1C, 90));
  const Color line = rgb(0xE6F0DC, 170);
  r.rect(x + 2, y + 2, w - 4, 1, line), r.rect(x + 2, y + h - 3, w - 4, 1, line);
  r.rect(x + 2, y + 3, 1, h - 6, line), r.rect(x + w - 3, y + 3, 1, h - 6, line);
  r.rect(x + w / 2, y + 3, 1, h - 6, line);
  const auto dot = [&](float px, float py, float s, Color c) {
    r.rect(std::round(x + w / 2 + px / kHalfX * (w / 2 - 4) - s / 2), std::round(y + h / 2 - py / kHalfY * (h / 2 - 4) - s / 2), s, s, c);
  };
  for (int i = 0; i < kPlayers; ++i) {
    if (is_off(m_, i)) continue;
    const V2 p = m_.pl[i].p;
    const int s = side_of(i);
    if (i == m_.sel[s] && (person(s) || s == me_)) dot(p.x, p.y, 4, s == me_ ? kGold : kSecond);
    else dot(p.x, p.y, 2, rgb(look_.kits[s].shirt));
  }
  dot(m_.ball.x, m_.ball.y, 2, kWhite);
}

// An arrow over the player under control, and the power of the shot.
void Game::draw_marker(Renderer& r, int side) {
  if (m_.sel[side] < 0) return;
  const Player& p = shown_.pl[m_.sel[side]];
  float x = 0, y = 0;
  if (!r.project({p.p.x, p.p.y, 2.3f}, x, y)) return;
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
  // The score on the left, the clock on the right; no panels, so that the pitch stays open.
  if (set_.score) {
    r.rect(6, 5, 8, 9, rgb(0x0A1020, 200)), r.rect(7, 6, 6, 7, rgb(look_.kits[0].shirt));
    r.shadow_text(0, 18, 13, a.code, kWhite);
    r.shadow_text(0, 60, 13, number(m_.score[0]) + " - " + number(m_.score[1]), kGold, Align::Center);
    r.shadow_text(0, 102, 13, b.code, kWhite, Align::Right);
    r.rect(106, 5, 8, 9, rgb(0x0A1020, 200)), r.rect(107, 6, 6, 7, rgb(look_.kits[1].shirt));
    r.shadow_text(0, 314, 13, match_clock(m_), kWhite, Align::Right);
  }

  const bool live = m_.phase == Phase::Play || m_.phase == Phase::Restart || m_.phase == Phase::Shootout;
  for (int s = 0; s < 2; ++s)
    if (live && person(s)) draw_marker(r, s);
  if (m_.phase == Phase::Shootout || (m_.phase == Phase::FullTime && m_.kicks[0])) draw_shootout(r);
  if (m_.phase == Phase::Play || m_.phase == Phase::Restart) {
    if (set_.map) draw_radar(r);
    for (int s = 0; s < 2; ++s)
      if (set_.orders && person(s)) draw_orders(r, s);
    // Who has the ball, or goes for it: his position, name and breath, one corner for each side
    for (int side = 0; side < 2 && set_.names; ++side) {
      const int who = m_.sel[side];
      if (who < 0 || is_off(m_, who)) continue;
      const std::string name = Renderer::fit(player_name(who), 90);  // the small map begins there
      const float w = std::max(98.f, Renderer::width(0, name) + 31), x = side ? kScreenW - 5 - w : 5, y = 153;
      const Role role = kFormations[m_.formation[side]].places[who % kTeam].role;
      const float breath = std::clamp(m_.pl[who].stamina, 0.f, 1.f);
      r.rect(x, y, w, 13, rgb(0x0A1418, 170));
      r.rect(side ? x + w - 21 : x, y, 21, 13, rgb(role == Role::GK ? 0x8A7A1E : role <= Role::RB ? 0x2A5C9A : role >= Role::LW ? 0x9A2E38 : 0x2E7A44));
      r.text(0, side ? x + w - 10.5f : x + 10.5f, y + 10, role_name(role), kWhite, Align::Center);
      if (m_.booked >> who & 1) r.rect(side ? x - 6 : x + w + 2, y + 3, 4, 7, rgb(0xFFE04A));
      r.text(0, side ? x + w - 25 : x + 25, y + 9, name, two_ ? (side ? kSecond : kGold) : side == me_ ? kWhite : kSoft, side ? Align::Right : Align::Left);
      const float bar = 70 * breath, left = side ? x + w - 24 - bar : x + 25;
      r.rect(left, y + 11, bar, 1, breath > .3f ? kGreen : kRed);
    }
  }
  if (online_ && link_->waiting_for_them() && screen_ == Screen::Match) {
    const std::string line = "Waiting for " + link_->theirs().name;
    const float w = Renderer::width(1, line) + 20;
    r.rect(160 - w / 2, 50, w, 19, kPanel);
    r.text(1, 160, 64, line, kRed, Align::Center);
  }
  if (hint_ > 0 && screen_ == Screen::Match) {
    for (int s = 0; s < (two_ ? 2 : 1); ++s) {
      const std::string keys = main_keys(two_ ? hands_[s].pad : pad_);
      const float w = Renderer::width(0, keys) + 14;
      const float x = 160, y = two_ ? 82 + 18 * static_cast<float>(s) : 101;
      r.rect(x - w / 2, y, w, 17, kPanel);
      r.text(0, x, y + 12, keys, two_ ? (s ? kSecond : kGold) : kWhite, Align::Center);
    }
  }
  if (banner_.t < banner_.length && screen_ == Screen::Match) {
    const float in = std::clamp(banner_.t / .18f, 0.f, 1.f), out = std::clamp((banner_.length - banner_.t) / .25f, 0.f, 1.f);
    const int alpha = static_cast<int>(255 * std::min(in, out));
    const auto faded = [alpha](Color c) { return Color{c.r, c.g, c.b, static_cast<uint8_t>(c.a * alpha / 255)}; };
    if (!banner_.big.empty()) {
      const float x = 160 - (1 - in) * 60;
      r.fade(0, 62, 160, 48, rgb(0x061A22, 0), rgb(0x061A22, 200 * alpha / 255));
      r.fade(160, 62, 160, 48, rgb(0x061A22, 200 * alpha / 255), rgb(0x061A22, 0));
      r.shadow_text(2, x, banner_.small.empty() ? 98.f : 91.f, banner_.big, faded(banner_.color), Align::Center);
      if (!banner_.small.empty()) r.shadow_text(1, 160, 107, banner_.small, faded(kWhite), Align::Center);
    } else {
      const float w = Renderer::width(1, banner_.small) + 20;
      r.rect(160 - w / 2, 28, w, 19, faded(kPanel));
      r.text(1, 160, 42, banner_.small, faded(banner_.color), Align::Center);
    }
  }
}

// The four strategies, lit while they are on, and how far forward the team stands
void Game::draw_orders(Renderer& r, int side) {
  const Plan& plan = m_.plan[side];
  const float y = set_.names ? 142 : 156;
  const bool right = two_ && side == 1;
  float x = 5;
  if (right) {
    x = kScreenW - 5 - 5 * (2 * kMostPush + 1);
    for (const Order o : plan.key) x -= o == Order::None ? 0 : 11;
  }
  for (int i = 0; i < kOrderKeys; ++i) {
    if (plan.key[i] == Order::None) continue;
    const bool on = has(m_, side, plan.key[i]);
    r.rect(x, y, 9, 9, on ? kGold : rgb(0x0A1418, 150));
    r.text(0, x + 4.5f, y + 8, number(i + 1), on ? rgb(0x08222A) : kSoft, Align::Center);
    x += 11;
  }
  for (int i = -kMostPush; i <= kMostPush; ++i, x += 5) r.rect(x, y + 3, 4, 4, i == m_.push[side] ? kWhite : rgb(0x0A1418, 150));
  if (order_shown_[side] < 2) r.shadow_text(0, right ? kScreenW - 5 : 5, y - 3, order_text_[side], right ? kSecond : kGold, right ? Align::Right : Align::Left);
}

void Game::draw_pause(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 140));
  r.rect(90, 22, 140, 126, kPanel);
  r.text(1, 160, 40, online_ ? "Match goes on" : "Paused", kGold, Align::Center);
  std::vector<std::string> items{"Go on", "Team setup", "Controls", "Settings", training_ ? "End training" : online_ || cup_match_ ? "Leave match" : "End match"};
  if (online_) items.erase(items.begin() + 1);
  if (two_) items[1] = "Player 1 setup", items.insert(items.begin() + 2, "Player 2 setup");
  draw_menu(r, items, 96, 48, 128, two_ ? 16 : 19);
  for (int s = 0; s < 2; ++s)
    if (two_ && !hands_[s].there) {
      r.rect(20, 151, 280, 17, rgb(0x061A22));
      r.text(0, 160, 163, std::string("Controller gone. Player ") + number(s + 1) + ": press a button on yours.", s ? kSecond : kGold, Align::Center);
      break;
    }
}

void Game::draw_result(Renderer& r) {
  const Team &a = kTeams[teams_[0]], &b = kTeams[teams_[1]];
  const int won = winner(m_);
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 150));
  r.shadow_text(2, 160, 34, two_ && won >= 0 ? (won ? "PLAYER 2 WINS!" : "PLAYER 1 WINS!") : won == me_ && cup_match_ && set_.cup.champion() == set_.cup.me ? "CHAMPIONS!" : won == me_ ? "YOU WIN!" : won >= 0 ? "YOU LOSE" : "DRAW", won == me_ ? kGold : two_ && won == 1 ? kSecond : kWhite, Align::Center);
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

void Game::draw_cup(Renderer& r) {
  const Cup& cup = set_.cup;
  const bool over = cup.round >= kCupRounds;
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 150));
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
    const Color c = mine ? rgb(0x08222A) : kWhite;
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
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 150));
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
    if (label(Action::Orders) != "-") rows.push_back({"Hold " + label(Action::Orders), "Strategies: the four buttons, L1 and R1", ""});
    if (style != kRetroStyle) rows.push_back({"Right stick", "Pass that way", "change that way"});
    rows.erase(std::remove_if(rows.begin(), rows.end(), [](const Row& row) { return row.key == "-"; }), rows.end());
  } else {
    rows = {{"F Z X C", "Run, or the arrow keys", ""},
            {"J", "Pass, hold: further", "change, hold: press"},
            {"K", "Shoot, hold for power", "slide"},
            {"I", "High ball, cross", "call for help"},
            {"L", "Sprint: hold, or tap to keep running", ""},
            {"Q W E R", "Strategies 1 to 4, on or off", ""},
            {"T Y", "Team further back, further forward", ""},
            {"Penalty", "Aim up or down, then shoot. In goal: dive", ""},
            {"Esc", "Pause, hold for 3 s to leave", ""}};
  }
  r.text(0, 201, 33, "without the ball", kSoft);
  float y = 45;
  for (const Row& row : rows) {
    r.text(0, 20, y, row.key, kGold);
    r.text(0, 84, y, row.with, kWhite);
    r.text(0, 201, y, row.without, kSoft);
    y += rows.size() > 9 ? 11.5f : 12;
  }
  r.shadow_text(0, 312, 165, hint("Z C: page   Enter: back", "Left, right: page   A: back"), kSoft, Align::Right);
}

// On the right, so that the picture beside it shows what the choice does
void Game::draw_setup(Renderer& r) {
  constexpr float x = 146;
  r.rect(x, 4, 170, 162, kPanel);
  r.text(1, x + 9, 20, "Settings", kGold);
  std::vector<Row> rows;
  for (int Settings::*v : choices()) rows.push_back({choice(v).label, choice(v).words(set_.*v)});
  rows.push_back({"Controller buttons", "..."});
  draw_rows(r, rows, x + 2, 25, 163, 8);
  const int first = static_cast<int>(rows.size()) - 3;  // the choices for the monitor
  if (item_ < first || item_ > first + 1) {
    r.text(0, x + 85, 155, hint("Z C: change   Esc: back", "Left, right: change   B: back"), kSoft, Align::Center);
  } else {
    const std::string note = tv_.empty() ? "No HDMI monitor connected" : tv_;
    const float wide = static_cast<float>(Renderer::width(0, note)) + 12;
    if (wide > 170) r.rect(316 - wide, 144, wide - 170, 22, kPanel);
    r.text(0, 310, 155, note, kSoft, Align::Right);
  }
}

void Game::draw_buttons(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 150));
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
    const float y = 26 + 12.2f * static_cast<float>(i);
    const bool on = i == item_, asks = on && asking_ >= 0;
    const Color c = on ? rgb(0x08222A) : kWhite;
    if (on) r.rect(36, y, 248, 12.2f, kGold);
    const std::string name = i == 0 ? "Preset" : i > kActions ? "Rumble" : action_name(static_cast<Action>(i - 1));
    const std::string value = i == 0 ? preset_name(set_.preset[pad_]) : i > kActions ? (set_.rumble ? "On" : "Off") :
                              asks ? "Press the new button" : buttons_for(b, pad_, static_cast<Action>(i - 1));
    r.text(0, 44, y + 9.5f, name, c);
    r.text(0, 276, y + 9.5f, value, on ? c : kSoft, Align::Right);
  }
  r.shadow_text(0, 312, 163, asking_ >= 0 ? "Start: cancel" : hint("Enter: change   Esc: back", "A: change   B: back"), kSoft, Align::Right);
}

std::string Game::remote_text() const {
  if (demo_) return "";
  return std::string(kTeams[teams_[0]].code) + "  " + number(m_.score[0]) + " - " + number(m_.score[1]) + "  " + kTeams[teams_[1]].code + "   " + minutes(m_);
}

void Game::draw_remote(Renderer& r) const {
  r.text(2, 160, 62, "ZERO ELEVEN", kGold, Align::Center);
  r.text(1, 160, 90, "The picture is on the monitor", kWhite, Align::Center);
  r.text(1, 160, 116, remote_text(), kGold, Align::Center);
  r.text(0, 160, 150, pad_ < 0 ? "F Z X C run   J pass   K shoot   I high ball   L sprint" : "Play with the controller or the keyboard", kSoft, Align::Center);
}

}  // namespace ze
