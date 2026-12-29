// The setup of a team: line-up, formation, places, habits, marking, strategies and who takes the kicks. The same
// screens serve before a match, for either side, and in the pause.
#include <algorithm>
#include <cmath>

#include "audio.h"
#include "game.h"

namespace ze {
namespace {

constexpr Color kWhite{255, 255, 255, 255}, kGold{184, 241, 60, 255}, kSoft{176, 206, 210, 255}, kInk{8, 34, 42, 255};
constexpr Color kPanel{8, 30, 38, 218}, kGreen{74, 222, 128, 255}, kRed{240, 82, 82, 255}, kBlue{96, 165, 250, 255}, kAmber{245, 185, 66, 255};

enum Hub { kLineUp, kFormation, kPlaces, kHabits, kMarking, kStrategies, kLevel, kKickers, kReset, kDone, kHubItems };
constexpr const char* kJobNames[kJobs] = {"Captain", "Penalties", "Free kick, near", "Free kick, far", "Corner, left", "Corner, right"};
constexpr const char* kWills[] = {"Stays back", "Balanced", "Goes forward"};

int turn(int value, int by, int count) { return (value + by + count) % count; }
std::string push_name(int push) {
  constexpr const char* kNames[] = {"All in defence", "Defensive", "Balanced", "Attacking", "All in attack"};
  return kNames[push + kMostPush];
}

// Who feels how today: an arrow, up, level or down
void form_arrow(Renderer& r, float x, float y, int form) {
  if (form > 0) r.triangle(x, y + 5, x + 6, y + 5, x + 3, y - (form > 1 ? 1.f : 0), form > 1 ? kRed : kAmber);
  else if (form < 0) r.triangle(x, y, x + 6, y, x + 3, y + (form < -1 ? 6.f : 5.f), form < -1 ? rgb(0x8B8BF0) : kBlue);
  else r.rect(x, y + 2, 6, 2, kGreen);
}

}  // namespace

void Game::open_tactics(int side) {
  live_ = screen_ == Screen::Pause;
  edit_ = side;
  tab_ = Tab::Hub, hub_ = 0, picked_ = -1, person_ = false;
  if (live_) sheets_[side].push = m_.push[side];
  open(Screen::Tactics);
}

void Game::close_tactics() {
  const Team& t = kTeams[teams_[edit_]];
  if (live_) {
    put_on(m_, edit_, t, sheets_[edit_], form_[edit_]);
    std::copy(sheets_[edit_].line, sheets_[edit_].line + kTeam, look_.who + edit_ * kTeam);
  } else {
    set_.keep(teams_[edit_], sheets_[edit_]);
    fill_match(m_);
  }
  back();
}

void Game::key_tactics(int dx, int dy, bool ok, bool esc, bool extra) {
  Sheet& s = sheets_[edit_];
  const Team& t = kTeams[teams_[edit_]];
  if (tab_ == Tab::Places) return key_place(dx, dy, ok, esc, extra);
  if (esc && picked_ >= 0) {
    picked_ = -1;
    return;
  }
  if (esc && tab_ != Tab::Hub) {
    tab_ = Tab::Hub, item_ = hub_, person_ = false;
    return;
  }
  if (tab_ == Tab::Hub) {
    if (esc) return close_tactics();
    item_ = turn(item_, dy, kHubItems);
    const int by = dx ? dx : ok ? 1 : 0;
    if (item_ == kFormation && by) {
      s.formation = static_cast<uint8_t>(turn(s.formation, by, kFormationCount));
      std::fill(s.ahead, s.ahead + kTeam, int8_t{0}), std::fill(s.aside, s.aside + kTeam, int8_t{0});
      if (!live_) line_up(t, s);
    } else if (item_ == kLevel && by) {
      s.push = static_cast<int8_t>(turn(s.push + kMostPush, by, 2 * kMostPush + 1) - kMostPush);
    } else if (ok) {
      hub_ = item_;
      const auto to = [this](Tab tab, int item) { tab_ = tab, item_ = item; };
      switch (item_) {
        case kLineUp: to(Tab::LineUp, 0); break;
        case kPlaces: to(Tab::Places, 1); break;
        case kHabits: to(Tab::Habits, 1); break;
        case kMarking: to(Tab::Marking, 1); break;
        case kStrategies: to(Tab::Strategies, 0); break;
        case kKickers: to(Tab::Kickers, 0); break;
        case kReset:
          if (live_) break;  // the changes of players cannot be undone
          s = best_sheet(t);
          break;
        case kDone: close_tactics(); break;
        default: break;
      }
    }
    return;
  }
  if (tab_ == Tab::LineUp) {
    item_ = turn(item_, dy, kSquad);
    if (dx || extra) person_ = !person_;
    if (!ok) return;
    if (picked_ < 0) picked_ = item_;
    else swap_players(std::min(picked_, item_), std::max(picked_, item_)), picked_ = -1;
  } else if (tab_ == Tab::Habits) {
    item_ = 1 + turn(item_ - 1, dy, kTeam - 1);
    if (dx || ok) s.will[item_] = static_cast<int8_t>(dx ? std::clamp(s.will[item_] + dx, -1, 1) : turn(s.will[item_] + 1, 1, 3) - 1);
  } else if (tab_ == Tab::Marking) {
    item_ = 1 + turn(item_ - 1, dy, kTeam - 1);
    if (dx || ok) s.mark[item_] = static_cast<uint8_t>(turn(s.mark[item_], dx ? dx : 1, kMan + kTeam));
  } else if (tab_ == Tab::Strategies) {
    item_ = turn(item_, dy, kOrderKeys + 2);
    const int by = dx ? dx : ok ? 1 : 0;
    if (!by) return;
    if (item_ < kOrderKeys) s.key[item_] = static_cast<uint8_t>(turn(s.key[item_], by, kOrders));
    else if (item_ == kOrderKeys) s.second = static_cast<uint8_t>(turn(s.second, by, kFormationCount));
    else s.automatic = !s.automatic;
  } else if (tab_ == Tab::Kickers) {
    item_ = turn(item_, dy, kJobs);
    const int by = dx ? dx : ok ? 1 : 0;
    if (!by) return;
    int8_t& who = s.job[item_];  // first of all "Automatic", then the eleven
    int at = -1;
    for (int i = 0; i < kTeam; ++i)
      if (s.line[i] == who) at = i;
    at = turn(at + 1, by, kTeam + 1) - 1;
    who = at < 0 ? int8_t{-1} : static_cast<int8_t>(s.line[at]);
  }
}

// Picks a player on the pitch, then moves him.
void Game::key_place(int dx, int dy, bool ok, bool esc, bool extra) {
  Sheet& s = sheets_[edit_];
  if (picked_ < 0) {
    if (esc) tab_ = Tab::Hub, item_ = hub_;
    else if (extra) s.ahead[item_] = s.aside[item_] = 0;
    else if (ok) picked_ = item_;
    else if (dx || dy) item_ = 1 + turn(item_ - 1, dx ? dx : dy, kTeam - 1);
    return;
  }
  if (ok || esc) picked_ = -1;
  // On the board the attack goes up, and the right side is on the right.
  s.ahead[item_] = static_cast<int8_t>(std::clamp(s.ahead[item_] - dy, -kMostMoved, kMostMoved));
  s.aside[item_] = static_cast<int8_t>(std::clamp(s.aside[item_] - dx, -kMostMoved, kMostMoved));
}

// During a match somebody from the bench replaces a player for good, a few times at most.
void Game::swap_players(int a, int b) {
  Sheet& s = sheets_[edit_];
  if (a == b) return;
  const int first = edit_ * kTeam;
  const auto swap_bits = [&](uint32_t& bits) {
    const uint32_t x = bits >> (first + a) & 1, y = bits >> (first + b) & 1;
    bits = (bits & ~(1u << (first + a)) & ~(1u << (first + b))) | y << (first + a) | x << (first + b);
  };
  if (live_ && a < kTeam && b >= kTeam) {
    if (changes_[edit_] >= set_.most_changes() || (gone_[edit_] >> s.line[b] & 1) || is_off(m_, first + a) || m_.leaving == first + a) return;
    ++changes_[edit_];
    gone_[edit_] |= 1u << s.line[a];
    Player& p = m_.pl[first + a];
    p.stamina = p.energy = 1;
    m_.booked &= ~(1u << (first + a));
  } else if (live_ && b < kTeam) {
    if (is_off(m_, first + a) || is_off(m_, first + b) || m_.leaving == first + a || m_.leaving == first + b) return;
    std::swap(m_.pl[first + a].stamina, m_.pl[first + b].stamina);
    std::swap(m_.pl[first + a].energy, m_.pl[first + b].energy);
    swap_bits(m_.booked);
  } else if (cup_match_ && edit_ == me_ && a < kTeam && b >= kTeam && (set_.cup.banned >> s.line[b] & 1)) {
    return;  // may not play today
  }
  std::swap(s.line[a], s.line[b]);
}

// --- Drawing -----------------------------------------------------------------------

// The eleven on a small pitch, attacking to the top
void Game::draw_board(Renderer& r, int marked) {
  const Team& t = kTeams[teams_[edit_]];
  const Sheet& s = sheets_[edit_];
  const Formation& f = kFormations[tab_ == Tab::Strategies && item_ == kOrderKeys ? s.second : s.formation];
  const bool moved = &f == &kFormations[s.formation];
  r.rect(6, 21, 126, 128, rgb(0x2E7D46, 235));
  const Color line = rgb(0xD8F0DC, 120);
  r.rect(6, 84, 126, 1, line), r.rect(40, 137, 58, 1, line), r.rect(40, 137, 1, 12, line), r.rect(97, 137, 1, 12, line);
  r.rect(40, 32, 58, 1, line), r.rect(40, 21, 1, 11, line), r.rect(97, 21, 1, 11, line);
  for (int i = 0; i < kTeam; ++i) {
    if (live_ && is_off(m_, edit_ * kTeam + i)) continue;
    const Place& p = f.places[i];
    const float depth = p.depth + (moved ? kDepthStep * s.ahead[i] : 0), side = p.y + (moved ? kSideStep * s.aside[i] : 0);
    const float x = std::round(std::clamp(69 - side * 2.35f, 15.f, 123.f)), y = std::round(i ? std::clamp(121 - depth * 88, 28.f, 128.f) : 139);
    if (i == marked || i == picked_) r.rect(x - 9, y - 7, 18, 14, i == picked_ ? kWhite : kGold);
    const uint32_t shirt = (i ? look_.kits[edit_] : look_.keepers[edit_]).shirt;
    r.rect(x - 7, y - 5, 14, 10, rgb(shirt));
    const bool bright = (shirt >> 16 & 255) * 3 + (shirt >> 8 & 255) * 6 + (shirt & 255) > 1500;
    const std::string back = std::to_string(t.squad[s.line[i]].number);
    if (bright) r.text(0, x, y + 4, back, kInk, Align::Center);
    else r.shadow_text(0, x, y + 4, back, kWhite, Align::Center);
    if (i && s.will[i] > 0) r.triangle(x - 4, y - 7, x + 4, y - 7, x, y - 12, kRed);
    if (i && s.will[i] < 0) r.triangle(x - 4, y + 7, x + 4, y + 7, x, y + 12, kBlue);
  }
}

// What one player can do
void Game::draw_person(Renderer& r, int place) {
  const Team& t = kTeams[teams_[edit_]];
  const Sheet& s = sheets_[edit_];
  const int n = s.line[place];
  const Person& p = t.squad[n];
  const Role role = place < kTeam ? kFormations[s.formation].places[place].role : p.role;
  const Skill k = skill_of(p, role);
  r.rect(6, 21, 126, 128, kPanel);
  r.text(0, 12, 33, p.name, kWhite);
  form_arrow(r, 120, 26, form_[edit_][n]);
  r.text(0, 12, 45, std::string(role_name(p.role)) + "  No. " + std::to_string(p.number), kSoft);
  r.text(0, 126, 45, std::to_string(rating_in(p, role)), kGold, Align::Right);
  const std::pair<const char*, uint8_t> rows[] = {{"Speed", k.speed}, {"Stamina", k.stamina}, {"Shooting", k.shot}, {"Passing", k.pass}, {"Control", k.control},
                                                  {"Tackling", k.tackle}, {"Heading", k.heading}, {"Goalkeeping", k.keeping}};
  for (int i = 0; i < 8; ++i) {
    const float y = 49 + 12.2f * static_cast<float>(i);
    const int v = rows[i].second;
    r.text(0, 12, y + 9, rows[i].first, kSoft);
    r.rect(70, y + 3, 40, 5, rgb(0x24424A));
    r.rect(70, y + 3, 40 * std::clamp((static_cast<float>(v) - 20) / 79, .03f, 1.f), 5, v >= 85 ? kRed : v >= 75 ? kAmber : v >= 60 ? kGreen : kBlue);
    r.text(0, 128, y + 9, std::to_string(v), kWhite, Align::Right);
  }
}

void Game::draw_tactics(Renderer& r) {
  const Team& t = kTeams[teams_[edit_]];
  const Team& other = kTeams[teams_[1 - edit_]];
  const Sheet& s = sheets_[edit_];
  const Formation& f = kFormations[s.formation];
  r.rect(0, 0, kScreenW, kScreenH, rgb(0x061A22, 170));
  r.rect(0, 0, kScreenW, 17, kPanel);
  r.text(1, 8, 13, t.name, kWhite);
  constexpr const char* kTitles[] = {"Team setup", "Line-up", "Positions", "Attack or defend", "Marking", "Strategies", "Kick takers"};
  r.text(0, 312, 12, tab_ == Tab::LineUp && live_ ? "Changes " + std::to_string(changes_[edit_]) + " of " + std::to_string(set_.most_changes()) : kTitles[static_cast<int>(tab_)], kSoft, Align::Right);
  const bool people = tab_ == Tab::LineUp || tab_ == Tab::Places || tab_ == Tab::Habits || tab_ == Tab::Marking;
  if (person_ && tab_ == Tab::LineUp) draw_person(r, item_);
  else draw_board(r, people ? item_ : tab_ == Tab::Kickers ? doer(t, s, static_cast<Job>(item_)) : -1);
  r.rect(136, 21, 178, 128, kPanel);
  const auto row = [&](float y, const std::string& name, const std::string& value, bool on, bool arrows) {
    if (on) r.rect(138, y, 174, 12, kGold);
    r.text(0, 143, y + 9.5f, name, on ? kInk : kWhite);
    r.text(0, 307, y + 9.5f, on && arrows ? "< " + value + " >" : value, on ? kInk : kSoft, Align::Right);
  };
  std::string keys = hint("F X: choose   Z C: change", ""), more = hint("Enter: open   Esc: back", "A: open   B: back");

  if (tab_ == Tab::Hub) {
    constexpr const char* kNames[] = {"Line-up", "Formation", "Positions", "Attack or defend", "Marking", "Strategies", "Team stands", "Kick takers", "Best eleven", "Done"};
    for (int i = 0; i < kHubItems; ++i)
      row(23 + 12.5f * static_cast<float>(i), kNames[i],
          i == kFormation ? f.name : i == kLevel ? push_name(s.push) : i == kReset ? (live_ ? "before the match" : "start again") : i == kDone ? "" : "...", i == item_, i == kFormation || i == kLevel);
  } else if (tab_ == Tab::Strategies) {
    const char* const pad[] = {"A", "B", "X", "Y"};
    for (int i = 0; i < kOrderKeys; ++i) row(24 + 13 * static_cast<float>(i), pad_ < 0 ? std::string(1, "QWER"[i]) + " or " + std::to_string(i + 1) : pad[i], order_name(static_cast<Order>(s.key[i])), i == item_, true);
    if (pad_ >= 0)
      for (int i = 0; i < kOrderKeys; ++i) {  // the names that are printed on this controller
        constexpr int kButtonsOf[] = {kBottom, kRight, kLeft, kTop};
        const float y = 24 + 13 * static_cast<float>(i);
        r.rect(140, y + 1, 44, 10, i == item_ ? kGold : rgb(0x0B2A34)), r.text(0, 143, y + 9.5f, button_name(pad_, kButtonsOf[i]), i == item_ ? kInk : kWhite);
      }
    row(78, "Second formation", kFormations[s.second].name, item_ == kOrderKeys, true);
    row(91, "Numbers 2 to 4", s.automatic ? "Computer" : "By hand", item_ == kOrderKeys + 1, true);
    const std::string words = item_ < kOrderKeys ? order_words(static_cast<Order>(s.key[item_])) : item_ == kOrderKeys ? "For the strategy with that name" : s.automatic ? "The computer uses them for you" : "You use all four yourself";
    r.text(0, 225, 118, words, kGold, Align::Center);
    const std::string held = pad_ < 0 ? "" : label(Action::Orders);
    r.text(0, 225, 133, pad_ < 0 ? "In the match: press the key, on or off" : held == "-" ? "Give a button to Strategies first" : "Hold " + held + " and press it", kSoft, Align::Center);
    r.text(0, 225, 145, pad_ < 0 ? "T back, Y forward: the whole team" : "with L1, R1: team back, forward", kSoft, Align::Center);
    more = hint("Esc: back", "B: back");
  } else if (tab_ == Tab::Kickers) {
    for (int i = 0; i < kJobs; ++i) {
      const Person& p = t.squad[s.line[doer(t, s, static_cast<Job>(i))]];
      row(24 + 14 * static_cast<float>(i), kJobNames[i], Renderer::fit(p.name, 84), i == item_, true);
    }
    r.text(0, 225, 126, s.job[item_] < 0 ? "Automatic: whoever does it best" : "Chosen by you", kGold, Align::Center);
    more = hint("Esc: back", "B: back");
  } else {
    // The players: the first eleven, in the line-up the bench too
    const int count = tab_ == Tab::LineUp ? kSquad : kTeam;
    constexpr int kRows = 10;
    const int top = std::clamp(item_ - kRows / 2, count == kTeam ? 1 : 0, count - kRows);
    for (int k = 0; k < kRows; ++k) {
      const int i = top + k, n = s.line[i];
      const Person& p = t.squad[n];
      const float y = 22.5f + 12.5f * static_cast<float>(k);
      const bool on = i == item_;
      const bool out = (live_ && ((gone_[edit_] >> n & 1) || (i < kTeam && is_off(m_, edit_ * kTeam + i)))) || (cup_match_ && edit_ == me_ && (set_.cup.banned >> n & 1));
      if (i == kTeam) r.rect(138, y - 1, 174, 1, kGold);  // the bench begins
      if (on || i == picked_) r.rect(138, y, 174, 12, on ? kGold : rgb(0x3C6670));
      const Color c = on ? kInk : out ? rgb(0x64808A) : kWhite, soft = on ? kInk : kSoft;
      const Role role = i < kTeam ? f.places[i].role : p.role;
      r.text(0, 143, y + 9.5f, i < kTeam ? role_name(role) : "-", soft);
      r.text(0, 180, y + 9.5f, std::to_string(p.number), soft, Align::Right);
      r.text(0, 186, y + 9.5f, Renderer::fit(p.name, tab_ != Tab::LineUp ? 80 : live_ || out ? 70 : 76), c);
      std::string value;
      if (tab_ == Tab::Habits) value = kWills[s.will[i] + 1];
      if (tab_ == Tab::Places) value = s.ahead[i] || s.aside[i] ? "moved" : "";
      if (tab_ == Tab::Marking) {
        if (const int job = s.mark[i]; job > kMan) {
          const Sheet& theirs = sheets_[1 - edit_];
          value = std::to_string(other.squad[theirs.line[job - kMan]].number) + " " + Renderer::fit(other.squad[theirs.line[job - kMan]].name, 78);
        } else {
          value = job == kCover ? "Covers" : "Zone";
        }
      }
      if (tab_ != Tab::LineUp) {
        if (tab_ == Tab::Marking && s.mark[i] > kMan) {  // two names in one line need the room
          r.rect(212, y, 100, 12, on ? kGold : rgb(0x0B2630));
        }
        r.text(0, 307, y + 9.5f, value, on ? kInk : value == "Zone" || value == "Balanced" ? kSoft : kGold, Align::Right);
        continue;
      }
      if (live_ && i < kTeam) {
        const float energy = m_.pl[edit_ * kTeam + i].energy;
        r.rect(268, y + 4, 16, 4, rgb(0x24424A)), r.rect(268, y + 4, 16 * energy, 4, energy > .6f ? kGreen : energy > .35f ? kAmber : kRed);
        if (is_off(m_, edit_ * kTeam + i)) r.rect(259, y + 2, 5, 8, kRed);
        else if (m_.booked >> (edit_ * kTeam + i) & 1) r.rect(259, y + 2, 5, 8, rgb(0xFFE04A));
      } else if (out) {
        r.rect(259, y + 2, 5, 8, kRed);
      } else {
        r.text(0, 281, y + 9.5f, role_name(p.role), soft, Align::Right);
      }
      form_arrow(r, 285, y + 3, form_[edit_][n]);
      r.text(0, 307, y + 9.5f, std::to_string(rating_in(p, role)), c, Align::Right);
    }
    if (tab_ == Tab::LineUp) keys = hint("F X: choose   Z C: skills", "Left, right: skills"), more = hint("Enter: pick   Esc: back", "A: pick   B: back");
    if (tab_ == Tab::Places) keys = picked_ >= 0 ? hint("F X Z C: move", "Move with the directions") : hint("F X: choose   L: put back", "X: put back"), more = picked_ >= 0 ? hint("Enter: leave there", "A: leave there") : hint("Enter: move   Esc: back", "A: move   B: back");
    if (tab_ == Tab::Habits || tab_ == Tab::Marking) more = hint("Esc: back", "B: back");
  }
  r.rect(0, 153, kScreenW, 17, kPanel);
  const bool swapping = picked_ >= 0 && tab_ == Tab::LineUp;
  r.text(0, 8, 165, swapping ? std::string("Change ") + t.squad[s.line[picked_]].name + " with ..." : keys, swapping ? kGold : kSoft);
  r.text(0, 312, 165, more, kSoft, Align::Right);
}

}  // namespace ze
