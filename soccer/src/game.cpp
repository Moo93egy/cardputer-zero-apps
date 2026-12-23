#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "audio.h"
#include "device.h"

namespace zk {
namespace {

constexpr Color kWhite{255, 255, 255, 255}, kGold{255, 216, 74, 255}, kSoft{190, 204, 226, 255};
constexpr Color kPanel{10, 18, 38, 215}, kBlue{58, 130, 246, 255}, kGreen{74, 222, 128, 255}, kRed{240, 82, 82, 255};
constexpr const char* kLevels[] = {"Easy", "Normal", "Hard"};
constexpr const char* kSkies[] = {"Day", "Night", "Rain"};
constexpr size_t kPast = 270;  // steps kept for the replay
constexpr float kReplaySpeed = .55f;
constexpr int kReplayCut = 75;  // steps of the celebration that the replay leaves out

std::string number(int n) { return std::to_string(n); }

int turn(int value, int by, int count) { return (value + by + count) % count; }

const char* player_name(const Settings& s, int player) {
  return kTeams[side_of(player) ? s.rival : s.team].players[player % kTeam];
}

std::string minutes(const Match& m) {
  if (m.phase == Phase::Shootout || (m.phase == Phase::FullTime && m.half > 1)) return "Pens";
  const float length = m.half < 2 ? 45 : 15, shown = (m.half < 2 ? 45.f * m.half : 90.f) + length * m.clock / (m.half < 2 ? kHalfTime : kGoldenTime);
  return number(std::min(static_cast<int>(shown) + 1, static_cast<int>((m.half < 2 ? 45 * m.half : 90) + length))) + "'";
}

}  // namespace

std::string Settings::save() const {
  std::ostringstream out;
  out << "team " << team << "\nrival " << rival << "\nlevel " << level << "\nweather " << weather << "\nsound " << sound << "\n";
  return out.str();
}

void Settings::load(const std::string& text) {
  std::istringstream in(text);
  std::string name;
  int value = 0;
  while (in >> name >> value) {
    if (name == "team" && value >= 0 && value < kTeamCount) team = value;
    if (name == "rival" && value >= 0 && value < kTeamCount) rival = value;
    if (name == "level" && value >= 0 && value < 3) level = value;
    if (name == "weather" && value >= 0 && value < 3) weather = value;
    if (name == "sound") sound = value != 0;
  }
  if (rival == team) rival = turn(team, 1, kTeamCount);
}

Game::Game(uint32_t seed, const Settings& settings) : set_(settings), seed_(seed) {
  past_.reserve(2 * kPast);
  audio::enable(set_.sound);
  demo();
}

void Game::go(Screen s) {
  screen_ = s;
  item_ = 0;
  since_ = 0;
}

// Shirts for the chosen teams. The second team changes if both look alike.
void Game::dress() {
  const Team &a = kTeams[set_.team], &b = kTeams[set_.rival];
  look_.team[0] = set_.team, look_.team[1] = set_.rival;
  look_.kits[0] = a.home;
  look_.kits[1] = clash(a.home, b.home) ? b.away : b.home;
  constexpr Kit kKeepers[4] = {{0x3DC76D, 0x1F3D33, 0x3DC76D}, {0xF7C52A, 0x2A2A30, 0xF7C52A}, {0xF08030, 0x2A2A30, 0xF08030}, {0xB46CF0, 0x2A2440, 0xB46CF0}};
  for (int s = 0; s < 2; ++s)
    for (const Kit& k : kKeepers)
      if (!clash(look_.kits[0], k) && !clash(look_.kits[1], k) && (s == 0 || !clash(look_.keepers[0], k))) {
        look_.keepers[s] = k;
        break;
      }
  look_.weather = static_cast<Weather>(set_.weather);
  m_.stats[0] = stats_of(a), m_.stats[1] = stats_of(b);
}

// The computer plays both sides behind the menus.
void Game::demo() {
  demo_ = true;
  m_ = Match{};
  m_.cpu[0] = m_.cpu[1] = true;
  m_.level[0] = m_.level[1] = Level::Normal;
  dress();
  start_match(m_, seed_ = seed_ * 1664525u + 1013904223u);
  phase_ = m_.phase;
  replay_ = -1;
  past_.clear();
  banner_ = {};
  left_ = 0;
}

void Game::kick_off() {
  demo_ = false;
  m_ = Match{};
  m_.cpu[0] = false, m_.cpu[1] = true;
  m_.level[0] = Level::Normal;
  m_.level[1] = static_cast<Level>(set_.level);
  dress();
  start_match(m_, seed_ = seed_ * 1664525u + 1013904223u);
  phase_ = m_.phase;
  replay_ = -1;
  replayed_ = false;
  past_.clear();
  left_ = 0;
  hint_ = 7;
  cheer_ = .6f;
  go(Screen::Match);
  announce("", kTeams[set_.team].name + std::string("  -  ") + kTeams[set_.rival].name, kWhite, 2.2f);
}

void Game::announce(const std::string& big, const std::string& small, Color c, float seconds) {
  banner_ = {big, small, c, 0, seconds};
}

// --- Keys --------------------------------------------------------------------------

void Game::key(unsigned code) {
  int dx = 0, dy = 0;
  bool ok = false, esc = false;
  switch (code) {
    case key::kF: case key::kUp: dy = -1; break;
    case key::kX: case key::kDown: dy = 1; break;
    case key::kZ: case key::kLeft: dx = -1; break;
    case key::kC: case key::kRight: dx = 1; break;
    case key::kEnter: case key::kSpace: case key::kK: ok = true; break;
    case key::kEsc: case key::kBackspace: esc = true; break;
    default: return;
  }
  if (screen_ == Screen::Result && since_ < .8f) return;  // still playing in the fingers
  if (screen_ == Screen::Match) {
    if (replay_ >= 0) {
      if (ok || esc) replay_ = -1;
    } else if (esc) {
      go(Screen::Pause);
      audio::play(Sfx::Ok);
    }
    return;
  }
  audio::play(ok || esc ? Sfx::Ok : Sfx::Move);
  switch (screen_) {
    case Screen::Title:
      item_ = turn(item_, dy, 4);
      if (item_ == 2 && dx) ok = true;
      if (!ok) break;
      if (item_ == 0) go(Screen::Mine);
      else if (item_ == 1) back_ = Screen::Title, go(Screen::Help);
      else if (item_ == 2) set_.sound = !set_.sound, audio::enable(set_.sound);
      else quit_ = true;
      break;
    case Screen::Mine:
    case Screen::Theirs: {
      const bool mine = screen_ == Screen::Mine;
      if (esc) {
        go(mine ? Screen::Title : Screen::Mine);
        break;
      }
      int& team = mine ? set_.team : set_.rival;
      const int other = mine ? -1 : set_.team;
      if (dx || dy) {
        int group = turn(team / kTeamsPerGroup, dx, kGroupCount), row = turn(team % kTeamsPerGroup, dy, kTeamsPerGroup);
        if (group * kTeamsPerGroup + row == other) row = turn(row, dy ? dy : 1, kTeamsPerGroup);
        team = group * kTeamsPerGroup + row;
        if (set_.rival == set_.team) set_.rival = turn(set_.team, 1, kTeamCount);
        dress();
      }
      if (ok) go(mine ? Screen::Theirs : Screen::Options);
      break;
    }
    case Screen::Options:
      if (esc) go(Screen::Theirs);
      item_ = turn(item_, dy, 3);
      if (item_ == 0) set_.level = turn(set_.level, dx, 3);
      if (item_ == 1) set_.weather = turn(set_.weather, dx, 3), dress();
      if (ok) kick_off();
      break;
    case Screen::Pause:
      if (esc) {
        go(Screen::Match);
        break;
      }
      item_ = turn(item_, dy, 4);
      if (item_ == 2 && dx) ok = true;
      if (!ok) break;
      if (item_ == 0) go(Screen::Match);
      else if (item_ == 1) back_ = Screen::Pause, go(Screen::Help);
      else if (item_ == 2) set_.sound = !set_.sound, audio::enable(set_.sound);
      else demo(), go(Screen::Title);
      break;
    case Screen::Result:
      item_ = turn(item_, dy, 3);
      if (esc) item_ = 2, ok = true;
      if (!ok) break;
      if (item_ == 0) kick_off();
      else if (item_ == 1) demo(), go(Screen::Mine);
      else demo(), go(Screen::Title);
      break;
    case Screen::Help:
      if (ok || esc) go(back_);
      break;
    case Screen::Match: break;
  }
}

// --- The match ---------------------------------------------------------------------

// Sounds and words for what happened in the last step.
void Game::listen() {
  const uint32_t e = m_.events;
  m_.events = 0;
  const Phase before = phase_;
  phase_ = m_.phase;
  if (demo_) return;
  if (e & kEvShot) audio::play(Sfx::Shot, .9f);
  else if (e & kEvKick) audio::play(Sfx::Kick, .7f);
  if (e & kEvBounce) audio::play(Sfx::Bounce, .35f);
  if (e & kEvPost) audio::play(Sfx::Post, .8f), audio::play(Sfx::Ooh, .5f), excite_ = 1;
  if (e & kEvTackle) audio::play(Sfx::Tackle, .7f);
  if (e & kEvSave) audio::play(Sfx::Save, .8f), audio::play(Sfx::Ooh, .4f), excite_ = 1;
  if (e & kEvMiss) audio::play(Sfx::Ooh, .5f);
  if (e & kEvGoal) {
    audio::play(Sfx::Net, .8f);
    audio::play(Sfx::Goal, m_.side == 0 ? .75f : .45f);
    excite_ = 1;
    cheer_ = m_.side == 0 ? 1.f : .5f;
    replayed_ = false;
    if (m_.scorer >= 0) announce("GOAL!", player_name(set_, m_.scorer) + std::string("  ") + minutes(m_), m_.side == 0 ? kGold : kWhite, 3.4f);
  }
  if (e & kEvEnd) audio::play(Sfx::FinalWhistle, .5f);
  else if (e & (kEvWhistle | kEvFoul)) audio::play(m_.phase == Phase::HalfTime ? Sfx::LongWhistle : Sfx::Whistle, .45f);

  if (m_.phase == before && !(e & (kEvWhistle | kEvFoul))) return;
  if (m_.phase == Phase::Restart && before == Phase::Play) {
    const std::string who = kTeams[m_.side ? set_.rival : set_.team].code;
    switch (m_.kind) {
      case Kind::Throw: announce("", "Throw-in  " + who, kWhite, 1.1f); break;
      case Kind::Corner: announce("", "Corner  " + who, kGold, 1.4f); break;
      case Kind::GoalKick: announce("", "Goal kick", kWhite, 1.1f); break;
      case Kind::FreeKick: announce("", "Free kick  " + who, kGold, 1.4f); break;
      case Kind::Penalty: announce("PENALTY", who, kGold, 2); break;
      case Kind::Kickoff: break;
    }
  }
  if (m_.phase != before) {
    if (m_.phase == Phase::HalfTime && m_.half == 0) announce("HALF TIME", "", kWhite, 3.3f);
    if (m_.phase == Phase::HalfTime && m_.half > 0) announce("EXTRA TIME", "The next goal wins", kGold, 3.3f);
    if (m_.phase == Phase::Shootout) announce("PENALTIES", "Aim, then hold and let go of K", kGold, 2.6f);
    if (m_.phase == Phase::FullTime) {
      cheer_ = 1;
      if (winner(m_) == 0) audio::play(Sfx::Goal, .7f);
    }
  }
}

void Game::tick(const Input& in) {
  const Input both[2] = {in, {}};
  step(m_, both);
  if (past_.size() >= 2 * kPast) past_.erase(past_.begin(), past_.begin() + kPast);
  past_.push_back(m_);
  past_.back().events = 0;
  listen();
}

void Game::start_replay() {
  replayed_ = true;
  replay_ = static_cast<float>(past_.size() - std::min(past_.size(), kPast));
  banner_.t = 99;
  const Ball& b = past_[static_cast<size_t>(replay_)].ball;
  camera_.at = {b.x, b.y, 1.2f};
}

void Game::update(float dt, const Held& held) {
  dt = std::min(dt, .1f);
  time_ += dt;
  since_ += dt;
  banner_.t += dt;
  hint_ -= dt;
  const bool playing = screen_ == Screen::Match || demo_;
  if (replay_ >= 0) {
    if (screen_ == Screen::Match) replay_ += dt * kReplaySpeed / kDt;
    if (replay_ >= static_cast<float>(static_cast<int>(past_.size()) - kReplayCut)) replay_ = -1;
  } else if (playing) {
    Input in;
    if (!demo_) {
      const auto any = [&held](unsigned a, unsigned b) { return held(a) || held(b); };
      in.mx = static_cast<int8_t>(any(key::kC, key::kRight) - any(key::kZ, key::kLeft));
      in.my = static_cast<int8_t>(any(key::kF, key::kUp) - any(key::kX, key::kDown));
      in.pass = held(key::kJ);
      in.shoot = held(key::kK);
      in.sprint = held(key::kL);
    }
    left_ += dt;
    while (left_ >= kDt * .5f) {  // half a step of slack keeps one step per picture at 60 pictures a second
      left_ -= kDt;
      tick(in);
      // The celebration has gone on for a while: show the goal again. The state before is kept.
      if (!demo_ && m_.phase == Phase::Goal && !replayed_ && m_.timer > 2.2f && past_.size() > 200) {
        start_replay();
        break;
      }
    }
    if (demo_ && m_.phase == Phase::FullTime) demo();
    if (!demo_ && m_.phase == Phase::FullTime && m_.timer > 2.5f) {
      go(Screen::Result);
      banner_.t = 99;
    }
  }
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
  if (again || demo_ || (m_.phase != Phase::Play && m_.phase != Phase::Restart)) shown.cpu[0] = true;  // no ring
  const float cheer = std::clamp(again ? .4f : cheer_ + .25f * excite_, 0.f, 1.f);
  r.world(shown, look_, camera_, time_, cheer);
  if (look_.weather == Weather::Rain)
    for (int i = 0; i < 46; ++i) {
      const float n = static_cast<float>(i), fall = std::fmod(time_ * (320 + 9 * static_cast<float>(i % 7)) + n * 71, 190.f);
      r.rect(std::fmod(n * 53.7f, 330.f) - fall * .08f, fall - 10, 1, 7, rgb(0xDCE8F8, 70));
    }
  switch (screen_) {
    case Screen::Title: draw_title(r); break;
    case Screen::Mine: draw_choice(r, true); break;
    case Screen::Theirs: draw_choice(r, false); break;
    case Screen::Options: draw_options(r); break;
    case Screen::Match: draw_match(r); break;
    case Screen::Pause: draw_match(r), draw_pause(r); break;
    case Screen::Result: draw_result(r); break;
    case Screen::Help: draw_help(r); break;
  }
}

void Game::draw_menu(Renderer& r, const std::vector<std::string>& items, float x, float y, float w) {
  for (size_t i = 0; i < items.size(); ++i) {
    const float top = y + 19 * static_cast<float>(i);
    const bool on = static_cast<int>(i) == item_;
    if (on) r.rect(x, top, w, 18, kGold);
    r.text(1, x + 8, top + 14, items[i], on ? rgb(0x0A1226) : kWhite);
  }
}

void Game::draw_title(Renderer& r) {
  r.fade(0, 0, 210, kScreenH, rgb(0x08102A, 235), rgb(0x08102A, 0));
  r.shadow_text(2, 14, 44, "ZERO", kWhite);
  r.shadow_text(2, 14 + Renderer::width(2, "ZERO"), 44, "KICK", kGold);
  r.shadow_text(0, 16, 59, "Six-a-side football", kSoft);
  draw_menu(r, {"Play", "Controls", set_.sound ? "Sound: on" : "Sound: off", "Quit"}, 10, 76, 122);
  r.shadow_text(0, 312, 163, "F X: choose   Enter: select", kSoft, Align::Right);
}

void Game::draw_choice(Renderer& r, bool mine) {
  const int chosen = mine ? set_.team : set_.rival, group = chosen / kTeamsPerGroup;
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 120));
  r.rect(0, 0, kScreenW, 22, kPanel);
  r.text(1, 8, 16, mine ? "Your team" : "Your opponent", kWhite);
  if (!mine) r.text(0, 312, 15, std::string("against ") + kTeams[set_.team].name, kSoft, Align::Right);

  r.rect(6, 28, 158, 21, kPanel);
  r.text(1, 85, 43, kGroups[group], kGold, Align::Center);
  r.triangle(18, 33, 18, 44, 12, 38.5f, kWhite);
  r.triangle(152, 33, 152, 44, 158, 38.5f, kWhite);
  r.rect(6, 51, 158, 98, kPanel);
  for (int i = 0; i < kTeamsPerGroup; ++i) {
    const int n = group * kTeamsPerGroup + i;
    const Team& t = kTeams[n];
    const float y = 53 + 19 * static_cast<float>(i);
    const bool on = n == chosen, taken = !mine && n == set_.team;
    if (on) r.rect(8, y, 154, 18, kGold);
    r.rect(13, y + 4, 5, 10, rgb(t.home.shirt));
    r.rect(18, y + 4, 5, 10, rgb(t.home.shorts));
    r.text(1, 29, y + 14, t.name, on ? rgb(0x0A1226) : taken ? rgb(0x64748B) : kWhite);
  }

  const Team& t = kTeams[chosen];
  r.rect(170, 28, 144, 121, kPanel);
  const Kit& kit = mine ? look_.kits[0] : look_.kits[1];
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
    r.text(0, i % 2 ? 241 : 175, 112 + 13 * static_cast<float>(i / 2), t.players[i], kWhite);
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, "Z C: continent   F X: team", kSoft);
  r.text(0, 312, 165, "Enter: next   Esc: back", kSoft, Align::Right);
}

void Game::draw_options(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 110));
  const Team &a = kTeams[set_.team], &b = kTeams[set_.rival];
  r.rect(20, 16, 280, 34, kPanel);
  r.rect(20, 16, 5, 34, rgb(look_.kits[0].shirt));
  r.rect(295, 16, 5, 34, rgb(look_.kits[1].shirt));
  r.text(1, 32, 38, a.name, kWhite);
  r.text(1, 288, 38, b.name, kWhite, Align::Right);
  r.rect(60, 62, 200, 80, kPanel);
  const std::string labels[] = {"Computer", "Stadium", "Kick off"}, values[] = {kLevels[set_.level], kSkies[set_.weather], ""};
  for (int i = 0; i < 3; ++i) {
    const float y = 66 + 24 * static_cast<float>(i);
    const bool on = i == item_;
    const Color c = on ? rgb(0x0A1226) : kWhite;
    if (on) r.rect(64, y, 192, 21, kGold);
    if (i == 2) {
      r.text(1, 160, y + 16, labels[i], c, Align::Center);
      continue;
    }
    r.text(1, 72, y + 16, labels[i], c);
    r.text(1, 205, y + 16, values[i], c, Align::Center);
    if (on) {
      r.triangle(166, y + 6, 166, y + 16, 160, y + 11, c);
      r.triangle(244, y + 6, 244, y + 16, 250, y + 11, c);
    }
  }
  r.rect(0, 153, kScreenW, 17, kPanel);
  r.text(0, 8, 165, "Z C: change   F X: choose", kSoft);
  r.text(0, 312, 165, "Enter: kick off   Esc: back", kSoft, Align::Right);
}

void Game::draw_radar(Renderer& r) {
  constexpr float x = 246, y = 132, w = 70, h = 35;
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
    if (i == m_.sel[0]) dot(p.x, p.y, 5, kGold);
    dot(p.x, p.y, 3, rgb(look_.kits[side_of(i)].shirt));
  }
  dot(m_.ball.x, m_.ball.y, 2, kWhite);
}

// An arrow over the player under control, and the power of the shot.
void Game::draw_marker(Renderer& r) {
  const Player& p = m_.pl[m_.sel[0]];
  float x = 0, y = 0;
  if (!r.project({p.p.x, p.p.y, 2.75f}, x, y)) return;
  x = std::round(std::clamp(x, 8.f, 312.f));
  y = std::round(std::clamp(y, 32.f, 160.f)) + std::round(std::sin(time_ * 6));
  r.triangle(x - 5, y - 6, x + 5, y - 6, x, y + 1, rgb(0x0A1020));
  r.triangle(x - 3.5f, y - 5, x + 3.5f, y - 5, x, y - .5f, kGold);
  if (!m_.charging[0]) return;
  const float w = 28, left = std::clamp(x - w / 2, 4.f, 288.f), k = std::clamp(m_.power[0], 0.f, 1.f), top = std::min(y + 34, 126.f);
  r.rect(left - 1, top - 1, w + 2, 6, rgb(0x0A1020, 230));
  r.fade(left, top, w * k, 4, kGold, k > .85f ? kRed : rgb(0xF59E0B));
}

void Game::draw_shootout(Renderer& r) {
  r.rect(4, 24, 74, 26, kPanel);
  for (int s = 0; s < 2; ++s) {
    const float y = 26 + 11 * static_cast<float>(s);
    r.text(0, 8, y + 9, kTeams[s ? set_.rival : set_.team].code, kWhite);
    const int from = std::max(0, m_.kicks[s] - 5);
    for (int i = 0; i < 5; ++i) {
      const int n = from + i;
      const Color c = n >= m_.kicks[s] ? rgb(0x475569) : n < 8 && !(m_.pen_log[s] >> n & 1) ? kRed : kGreen;
      r.rect(36 + 8 * static_cast<float>(i), y + 3, 6, 6, c);
    }
  }
}

void Game::draw_match(Renderer& r) {
  const Team &a = kTeams[set_.team], &b = kTeams[set_.rival];
  if (replay_ >= 0) {
    r.rect(0, 0, kScreenW, 14, rgb(0x060A18)), r.rect(0, kScreenH - 14, kScreenW, 14, rgb(0x060A18));
    if (std::fmod(time_, 1.f) < .6f) r.rect(8, 4, 6, 6, kRed);
    r.text(0, 19, 11, "Replay", kWhite);
    if (m_.scorer >= 0) r.text(0, 312, 11, player_name(set_, m_.scorer), kGold, Align::Right);
    r.text(0, 312, 166, "K: skip", kSoft, Align::Right);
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
  if (live && !(m_.phase == Phase::Shootout && m_.side == 1 && m_.sel[0] < 0)) draw_marker(r);
  if (m_.phase == Phase::Shootout || (m_.phase == Phase::FullTime && m_.kicks[0])) draw_shootout(r);
  if (m_.phase == Phase::Play || m_.phase == Phase::Restart) {
    draw_radar(r);
    const Player& p = m_.pl[m_.sel[0]];
    r.shadow_text(0, 6, 159, player_name(set_, m_.sel[0]), kWhite);
    r.rect(5, 162, 52, 4, rgb(0x0A1020, 200));
    r.rect(6, 163, 50 * std::clamp(p.stamina, 0.f, 1.f), 2, p.stamina > .3f ? kGreen : kRed);
  }
  if (hint_ > 0 && screen_ == Screen::Match) {
    r.rect(76, 147, 166, 20, kPanel);
    r.text(0, 159, 161, "J pass   K shoot   L sprint", kWhite, Align::Center);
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
  r.text(1, 160, 48, "Paused", kGold, Align::Center);
  draw_menu(r, {"Go on", "Controls", set_.sound ? "Sound: on" : "Sound: off", "End match"}, 96, 56, 128);
}

void Game::draw_result(Renderer& r) {
  const Team &a = kTeams[set_.team], &b = kTeams[set_.rival];
  const int won = winner(m_);
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.shadow_text(2, 160, 34, won == 0 ? "YOU WIN!" : won == 1 ? "YOU LOSE" : "DRAW", won == 0 ? kGold : kWhite, Align::Center);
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
  draw_menu(r, {"Play again", "New teams", "Main menu"}, 170, 76, 128);
  r.shadow_text(0, 312, 163, "F X: choose   Enter: select", kSoft, Align::Right);
}

void Game::draw_help(Renderer& r) {
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x08102A, 150));
  r.rect(14, 6, 292, 146, kPanel);
  r.text(1, 26, 25, "Controls", kGold);
  const char* rows[6][3] = {{"F Z X C", "Run, or the arrow keys", ""},
                            {"J", "Pass", "Without the ball: change player"},
                            {"K", "Shoot: hold for power", "Without the ball: slide"},
                            {"L", "Sprint, uses stamina", ""},
                            {"Penalty", "Aim with F and X, then K", "In goal: F or X to dive"},
                            {"Esc", "Pause, hold for 3 s to leave", ""}};
  float y = 40;
  for (const auto& row : rows) {
    r.text(0, 26, y, row[0], kGold);
    r.text(0, 82, y, row[1], kWhite);
    if (*row[2]) r.text(0, 82, y += 13, row[2], kSoft);
    y += 14;
  }
  r.shadow_text(0, 312, 163, "Enter: back", kSoft, Align::Right);
}

}  // namespace zk
