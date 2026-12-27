// The name server: answers for the configured zones, asks an upstream server for everything else, copies
// zones to secondary servers and keeps track of the machines that ask. Single-threaded, never blocks.
#pragma once

#include <array>
#include <deque>
#include <list>
#include <unordered_map>

#include "dns/env.h"
#include "dns/loop.h"
#include "dns/zones.h"

namespace zonekeeper::dns {

class Server {
 public:
  // `save` stores the configuration; false: it could not be written.
  Server(Loop& loop, Env env, Config config, std::function<bool(const Config&)> save);
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  void tick();                 // call at least once a second, and every 100 ms while busy()
  bool busy() const;           // questions are waiting for an upstream answer, or a search is running
  bool enabled() const { return config_.enabled; }
  const Config& config() const { return config_; }

  // The app's requests: {"do": "status" | "config" | "set" | "machines" | "questions" | "search" | "lookup" |
  // "export", ...}. `reply` may be called later (lookup). Never throws.
  void request(const nlohmann::json& r, std::function<void(nlohmann::json)> reply);

  // One question. `reply` gets the packets to send back (more than one for a zone transfer); it is not called
  // when the question is ignored.
  using Reply = std::function<void(std::vector<std::string>)>;
  void ask(const uint8_t* p, size_t n, uint32_t from, uint32_t here, bool tcp, Reply reply);

  // For the demo and tests: what an upstream server would say. Only used when env.sockets is off.
  std::function<bool(const Message& question, Message& answer)> fake_upstream;

 private:
  enum class How { Local, Cache, Upstream, NotFound, Refused, Failed };
  struct Listener {
    Interface net;
    uint64_t udp = 0, tcp = 0;
    std::string error;
  };
  struct Connection {
    uint64_t io = 0;
    uint32_t from = 0, here = 0;
    std::string in, out;
    int64_t last = 0;
    int waiting = 0;
  };
  struct Question {
    int64_t id = 0, time = 0;
    uint32_t from = 0;
    std::string name, answer;
    uint16_t type = 0;
    How how = How::Local;
  };
  struct Seen {
    int64_t last_question = 0, last_seen = 0;  // unix time; 0: never
    uint64_t questions = 0;
    std::string mac, hint;
    bool asked_hint = false;
  };
  struct Cached {
    Message m;
    int64_t at = 0, until = 0;
    std::list<std::string>::iterator order;
    size_t bytes = 0;
  };
  using Done = std::function<void(const Message*, bool from_cache)>;  // nullptr: no answer
  struct Pending {
    Message q;
    std::string key;
    std::vector<uint32_t> servers;
    size_t tries = 0;
    int64_t deadline = 0;
    uint64_t io = 0;
    bool tcp = false;
    std::string in, out;
    std::vector<Done> waiting;
  };
  struct Notify {
    Name zone;
    uint32_t to = 0;
    uint16_t id = 0;
    int tries = 0;
    int64_t next = 0;
    uint64_t io = 0;
  };
  struct Context {  // one question on its way to an answer
    Message m;      // the answer so far
    uint32_t from = 0, here = 0;
    bool tcp = false, local_only = false;
    size_t limit = 512;
    int hops = 0;
    Name target;
    Reply reply;
    bool logged = true;
  };

  // configuration
  std::string apply(Config c, bool from_person);
  void rebuild();
  bool always(const Interface& i) const;            // chosen for whatever network it is on
  bool agreed(const Interface& i) const;
  std::string clash(const Fixed& f) const;
  void hold_fixed();
  std::string gateway_mac(const Interface& i) const;

  // sockets
  void refresh_networks();
  void open_listener(Listener& l);
  void close_listener(Listener& l);
  void close_all();
  void on_udp(uint32_t address);
  void on_tcp(uint32_t address);
  void on_connection(uint64_t key, uint32_t events);
  void close_connection(uint64_t key);
  void flush(uint64_t key);

  // answering
  void resolve(std::shared_ptr<Context> c);
  void finish(const std::shared_ptr<Context>& c, uint16_t rcode, How how);
  void transfer(const std::shared_ptr<Context>& c, const Table& z);
  void note(uint32_t from, const Name& name, uint16_t type, How how, const std::string& answer);

  // upstream
  std::vector<uint32_t> upstreams() const;
  void forward(const Message& q, Done done);
  void send_pending(const std::shared_ptr<Pending>& p);
  void read_pending(const std::shared_ptr<Pending>& p, uint32_t events);
  void end_pending(const std::shared_ptr<Pending>& p, const Message* answer);
  bool loops_back(const Context& c) const;
  static std::string cache_key(const Message& q);
  void remember(const std::string& key, const Message& m);
  void drop_cached(const std::string& key);

  // machines
  void look_at_neighbours();
  void follow_machines(const std::map<uint32_t, std::string>& arp);
  void poke(uint32_t ip);
  void ask_hint(uint32_t ip);
  std::string who(uint32_t ip) const;

  void queue_notify(const std::vector<std::string>& zones);
  void run_notifies();

  nlohmann::json status();
  nlohmann::json machines();
  nlohmann::json questions(int64_t after) const;

  Loop& loop_;
  Env env_;
  Config config_;
  std::function<bool(const Config&)> save_;
  Tables tables_;
  std::vector<Listener> listeners_;
  std::vector<Interface> interfaces_;
  std::vector<IdlePort> idle_ports_;
  std::set<std::string> held_;                      // ports whose fixed address we asked for
  std::map<std::string, std::string> fixed_error_;  // port -> why its fixed address isn't there
  bool fixed_waiting_ = false;
  std::map<uint32_t, std::string> arp_;
  std::vector<uint32_t> network_servers_;   // the last ones that were not ourselves
  std::map<uint64_t, Connection> connections_;
  uint64_t next_connection_ = 1;
  std::map<std::string, std::shared_ptr<Pending>> pending_;
  std::unordered_map<std::string, Cached> cache_;
  std::list<std::string> cache_order_;
  size_t cache_bytes_ = 0;
  std::deque<Question> questions_;
  int64_t next_question_ = 1;
  std::map<uint32_t, Seen> seen_;
  std::vector<Notify> notifies_;
  std::deque<uint32_t> search_;
  int64_t last_networks_ = -1000000, last_neighbours_ = -1000000, last_arp_ = -1000000, search_end_ = 0;
  int64_t loop_seen_ = 0;
  int upstream_failures_ = 0;
  std::array<uint64_t, 6> totals_{};
  int64_t started_;
};

}  // namespace zonekeeper::dns
