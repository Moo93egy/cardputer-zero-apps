#include "link.h"

#include <algorithm>
#include <cstring>

#include "teams.h"

namespace ze {
namespace {

// Every datagram: "ZELV", type, session (4), body.
enum Type : uint8_t { kQuery, kOffer, kJoin, kRoom, kKeys, kLeave };
constexpr char kMagic[4] = {'Z', 'E', 'L', 'V'};
constexpr size_t kHead = 9, kName = 16, kRoomBody = kName + 10 + 2 * kSheetBytes;
constexpr double kRoomEvery = .2, kQuiet = 1, kLost = 8, kJoinLimit = 4, kForget = 3.5;

void put_text(std::vector<uint8_t>& out, const std::string& s) {
  for (size_t i = 0; i < kName; ++i) out.push_back(i < s.size() ? static_cast<uint8_t>(s[i]) : 0);
}

// Names come from the network: only what the font can show.
std::string get_text(const uint8_t* in) {
  std::string s;
  for (size_t i = 0; i < kName && in[i]; ++i) s += in[i] >= 32 && in[i] < 127 ? static_cast<char>(in[i]) : '?';
  return s.empty() ? "Player" : s;
}

bool same(const Peer& a, const Peer& b) { return a.ip == b.ip && a.port == b.port; }

}  // namespace

Link::Link(Transport& net, const std::string& name, const std::string& version, uint32_t seed)
    : net_(net), version_(version), seed_(seed), random_(seed | 1) {
  std::vector<uint8_t> clean;
  put_text(clean, name.substr(0, 14));
  mine_.name = get_text(clean.data());
  mine_.sheet = sheets_[0] = sheets_[1] = best_sheet(kTeams[0]);
}

bool Link::open(std::string& error) {
  leave();
  if (!net_.open(error)) return false;
  problem_.clear();
  found_.clear();
  theirs_ = {};
  mine_.ready = false;
  match_ = 0;
  peer_ = {};
  sent_ = asked_ = 0;
  random_ = random_ * 1664525u + 1013904223u;
  return true;
}

bool Link::browse(std::string& error) {
  if (!open(error)) return false;
  state_ = State::Browsing;
  host_ = false;
  session_ = 0;
  return true;
}

bool Link::host(std::string& error) {
  if (!open(error)) return false;
  state_ = State::Hosting;
  host_ = true;
  session_ = random_ | 1;
  return true;
}

void Link::join(size_t index) {
  if (state_ != State::Browsing || index >= found_.size() || !found_[index].same_version) return;
  peer_ = found_[index].peer;
  theirs_.name = found_[index].name;
  state_ = State::Joining;
  asked_ = now_;
  sent_ = 0;
}

void Link::leave() {
  if (state_ == State::Room || state_ == State::Playing || state_ == State::Joining)
    for (int i = 0; i < 3; ++i) send(kLeave, {});  // one may get lost
  net_.close();
  state_ = State::Off;
  begins_ = false;
}

void Link::end(const std::string& why) {
  net_.close();
  state_ = State::Off;
  begins_ = false;
  problem_ = why;
}

std::string Link::take_problem() {
  std::string p;
  p.swap(problem_);
  return p;
}

bool Link::waiting_for_them() const { return state_ >= State::Room && now_ - heard_ > kQuiet; }

bool Link::begins() {
  const bool b = begins_;
  begins_ = false;
  return b;
}

void Link::choose(int team, const Sheet& sheet, bool ready) {
  if (mine_.team == team && mine_.ready == ready && std::memcmp(&mine_.sheet, &sheet, sizeof sheet) == 0) return;
  mine_.team = team, mine_.sheet = sheet, mine_.ready = ready;
  sent_ = 0;
}

void Link::back_to_room() {
  if (state_ != State::Playing) return;
  state_ = State::Room;
  mine_.ready = false;
  sent_ = 0;
}

void Link::send(uint8_t type, const std::vector<uint8_t>& body, const Peer* to) {
  std::vector<uint8_t> out(kMagic, kMagic + 4);
  out.push_back(type);
  uint8_t s[4];
  std::memcpy(s, &session_, 4);
  out.insert(out.end(), s, s + 4);
  out.insert(out.end(), body.begin(), body.end());
  if (type == kQuery) net_.broadcast(out.data(), out.size());
  else net_.send(to ? *to : peer_, out.data(), out.size());
}

void Link::send_room() {
  std::vector<uint8_t> b;
  put_text(b, mine_.name);
  b.push_back(static_cast<uint8_t>(mine_.team));
  b.push_back(mine_.ready);
  b.push_back(static_cast<uint8_t>(weather_));
  b.push_back(match_);
  b.push_back(static_cast<uint8_t>(teams_[0]));
  b.push_back(static_cast<uint8_t>(teams_[1]));
  uint8_t s[4];
  std::memcpy(s, &seed_, 4);
  b.insert(b.end(), s, s + 4);
  // My own line-up, and the joining side's as the host has used it for the match
  for (const Sheet* sheet : {&mine_.sheet, &sheets_[1]}) {
    uint8_t bytes[kSheetBytes];
    std::memcpy(bytes, sheet, sizeof bytes);
    b.insert(b.end(), bytes, bytes + kSheetBytes);
  }
  send(kRoom, b);
}

void Link::start_match() {
  state_ = State::Playing;
  mine_.ready = theirs_.ready = false;
  started_ = false;
  begins_ = true;
  heard_ = now_;
  Match m;
  m.cpu[0] = m.cpu[1] = false;
  m.level[0] = m.level[1] = Level::Normal;
  m.goal_time = 8.f;
  for (int s = 0; s < 2; ++s) put_on(m, s, kTeams[teams_[s]], sheets_[s]);
  ze::start_match(m, seed_);
  game_.start(m, host_ ? 0 : 1);
}

void Link::update(double now) {
  now_ = now;
  if (state_ == State::Off) return;
  uint8_t data[512];
  Peer from;
  for (int n, i = 0; i < 64 && state_ != State::Off && (n = net_.receive(from, data, sizeof data)) >= 0; ++i)
    packet(from, data, static_cast<size_t>(n));

  switch (state_) {
    case State::Off: return;
    case State::Browsing: {
      const auto old = [now](const Found& f) { return now - f.seen > kForget; };
      found_.erase(std::remove_if(found_.begin(), found_.end(), old), found_.end());
      if (now - sent_ > .7) sent_ = now, send(kQuery, {});
      return;
    }
    case State::Hosting: return;
    case State::Joining:
      if (now - asked_ > kJoinLimit) return end(theirs_.name + " does not answer.");
      if (now - sent_ > kRoomEvery) {
        sent_ = now;
        std::vector<uint8_t> b;
        put_text(b, mine_.name);
        put_text(b, version_);
        send(kJoin, b);
      }
      return;
    case State::Room:
      if (host_ && mine_.ready && theirs_.ready) {
        ++match_;
        random_ = random_ * 1664525u + 1013904223u;
        seed_ = random_;
        teams_[0] = mine_.team, teams_[1] = theirs_.team;
        sheets_[0] = mine_.sheet, sheets_[1] = theirs_.sheet;
        start_match();
        send_room();
        return;
      }
      break;
    case State::Playing: {
      uint8_t keys[1 + Rollback::kMaxPacket];
      keys[0] = match_;
      const size_t n = game_.write(keys + 1);
      send(kKeys, {keys, keys + 1 + n});
      if (game_.apart()) return leave(), problem_ = "The two games no longer match.", void();
      if (started_ || !host_) break;  // the first keys show that the other side has begun
      if (now - sent_ > kRoomEvery) sent_ = now, send_room();
      break;
    }
  }
  if (state_ == State::Room && now - sent_ > kRoomEvery) sent_ = now, send_room();
  if (now - heard_ > kLost) end("The connection to " + theirs_.name + " is lost.");
}

void Link::packet(const Peer& from, const uint8_t* data, size_t len) {
  if (len < kHead || std::memcmp(data, kMagic, 4) != 0) return;
  const uint8_t type = data[4];
  uint32_t session = 0;
  std::memcpy(&session, data + 5, 4);
  const uint8_t* body = data + kHead;
  const size_t size = len - kHead;

  if (type == kQuery) {
    if (state_ != State::Hosting) return;
    std::vector<uint8_t> b;
    put_text(b, mine_.name);
    put_text(b, version_);
    send(kOffer, b, &from);
    return;
  }
  if (type == kOffer) {
    if (state_ != State::Browsing || size < 2 * kName) return;
    const bool same_version = get_text(body + kName) == version_;
    for (Found& f : found_)
      if (same(f.peer, from)) {
        f.seen = now_, f.name = get_text(body), f.same_version = same_version;
        return;
      }
    if (found_.size() < 5) found_.push_back({from, get_text(body), same_version, now_});
    return;
  }
  if (type == kJoin) {
    if (!host_ || size < 2 * kName || session != 0 || get_text(body + kName) != version_) return;
    if (state_ == State::Hosting) {
      peer_ = from;
      theirs_ = {get_text(body), 0, false};
      state_ = State::Room;
      heard_ = now_;
      send_room();
    } else if (!same(from, peer_)) {
      // Someone else was faster.
      std::vector<uint8_t> none;
      send(kLeave, none, &from);
    }
    return;
  }

  // Everything else only counts from the opponent.
  if (!same(from, peer_)) return;
  if (state_ == State::Joining && type == kRoom && session != 0) session_ = session, state_ = State::Room;
  if (state_ == State::Joining && type == kLeave) return end(theirs_.name + " already has an opponent.");
  if (state_ < State::Room || session != session_) return;
  heard_ = now_;

  if (type == kLeave) return end(theirs_.name + " has left.");
  if (type == kRoom && size == kRoomBody) {
    const uint8_t* b = body + kName;
    const uint8_t match = b[3];
    theirs_.name = get_text(body);
    Sheet sheets[2];
    std::memcpy(sheets, b + 10, sizeof sheets);
    if (!valid(sheets[0])) return;
    if (b[0] < kTeamCount) theirs_.team = b[0], theirs_.sheet = sheets[0];
    theirs_.ready = b[1] == 1 && match == match_;  // not one from before the last match
    if (host_) return;
    if (b[2] < kWeathers) weather_ = b[2];
    if (state_ == State::Room && match == static_cast<uint8_t>(match_ + 1) && b[4] < kTeamCount && b[5] < kTeamCount && valid(sheets[1])) {
      match_ = match;
      sheets_[0] = sheets[0], sheets_[1] = sheets[1];
      teams_[0] = b[4], teams_[1] = b[5];
      std::memcpy(&seed_, b + 6, 4);
      start_match();
    }
    return;
  }
  if (type == kKeys && size > 1 && body[0] == match_ && state_ == State::Playing) {
    if (game_.read(body + 1, size - 1)) started_ = true;
  }
}

}  // namespace ze
