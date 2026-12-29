// Finding another Zero on the network, agreeing on a match, and carrying the match (rollback.h) over UDP.
// One side opens a match (the host, first team), the other joins (second team). Afterwards both are equal.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "net.h"
#include "rollback.h"
#include "teams.h"

namespace ze {

class Link {
 public:
  enum class State : uint8_t { Off, Browsing, Hosting, Joining, Room, Playing };
  struct Found {
    Peer peer;
    std::string name;
    bool same_version;
    double seen;
  };
  struct Side {
    std::string name;
    int team = 0;
    Sheet sheet;
    bool ready = false;
  };

  // `version` decides who can play together: both must run exactly the same rules.
  Link(Transport& net, const std::string& name, const std::string& version, uint32_t seed);

  bool browse(std::string& error);  // look for open matches
  bool host(std::string& error);    // open one
  void join(size_t found);
  void leave();                     // says goodbye and closes
  void update(double now);          // receives and sends; call it for every picture

  void choose(int team, const Sheet& sheet, bool ready);
  void set_weather(int weather) { weather_ = weather; }  // the host's choice counts
  // After a match: back to choosing teams with the same opponent.
  void back_to_room();
  // True once for every match that begins. Then teams(), weather() and seed() are settled.
  bool begins();
  int team(int side) const { return teams_[side]; }
  const Sheet& sheet(int side) const { return sheets_[side]; }
  int weather() const { return weather_; }
  uint32_t seed() const { return seed_; }

  State state() const { return state_; }
  bool hosting() const { return host_; }
  const std::vector<Found>& found() const { return found_; }
  const Side& mine() const { return mine_; }
  const Side& theirs() const { return theirs_; }
  bool waiting_for_them() const;     // nothing heard for a moment
  std::string take_problem();        // why the link ended, once
  Rollback& game() { return game_; }

 private:
  void packet(const Peer& from, const uint8_t* data, size_t len);
  void send(uint8_t type, const std::vector<uint8_t>& body, const Peer* to = nullptr);
  void send_room();
  void start_match();
  void end(const std::string& why);
  bool open(std::string& error);

  Transport& net_;
  std::string version_;
  State state_ = State::Off;
  bool host_ = false, begins_ = false, started_ = false;
  double now_ = 0, sent_ = 0, heard_ = 0, asked_ = 0;
  uint32_t session_ = 0, seed_, random_;
  uint8_t match_ = 0;
  int weather_ = 0, teams_[2] = {0, 0};
  Peer peer_;
  Side mine_, theirs_;
  Sheet sheets_[2];
  std::vector<Found> found_;
  std::string problem_;
  Rollback game_;
};

}  // namespace ze
