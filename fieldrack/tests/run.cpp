// fieldrack_run config.json: runs a configuration and prints what happens once a second.
// Commands on standard input: "set <signal> <value>", "writes on", "writes off", "fault <n>", "events", "ack", "quit".
//   fieldrack_run sample <role 0-11>    prints a sample configuration
//   fieldrack_run gsdml                 prints FieldRack's own GSDML file
//   fieldrack_run import <config> <gsdml> <slot=module>...   puts a device into a controller configuration
//   fieldrack_run browse <config> [node]  lists what an OPC server offers
//   fieldrack_run discover <port>       lists PROFINET stations
//   fieldrack_run name <port> <mac> <new name>
#include <poll.h>
#include <unistd.h>

#include <cstdio>
#include <iostream>
#include <sstream>

#include "core/files.h"
#include "opcda/engines.h"
#include "profinet/engines.h"
#include "profinet/gsdml.h"
#include "profinet/service.h"
#include "sim/browser.h"
#include "sim/engine.h"

using namespace fieldrack;

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  const std::string cmd = argc > 1 ? argv[1] : "";
  std::string text, error;
  if (cmd == "sample") return printf("%s", sim::to_json(sim::sample(static_cast<sim::Role>(atoi(argv[2])))).c_str()), 0;
  if (cmd == "programs") {  // the OPC servers of the computer in a configuration
    sim::Profile p;
    std::vector<opcda::Program> found;
    if (!read_file(argv[2], text) || !sim::from_json(text, p, error)) return 1;
    error = opcda::programs(p, found);
    for (const auto& f : found) printf("%s %s \"%s\"\n", f.clsid.c_str(), f.prog_id.c_str(), f.name.c_str());
    return printf("%s\n", error.c_str()), 0;
  }
  if (cmd == "gsdml") return printf("%s", profinet::own_gsdml().c_str()), 0;
  if (cmd == "discover") {
    std::vector<profinet::Station> found;
    error = profinet::discover(argv[2], found);
    for (const auto& s : found) printf("%s \"%s\" %s %s %04X/%04X\n", net::mac_text(s.mac).c_str(), s.name.c_str(), sim::ip_text(s.ip).c_str(), s.type.c_str(), s.vendor, s.device);
    return printf("%s\n", error.c_str()), !error.empty();
  }
  if (cmd == "name") {
    net::Mac m{};
    sscanf(argv[3], "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
    error = profinet::configure(argv[2], m, profinet::set_name(0, argv[4], true));
    return printf("result: %s\n", error.c_str()), !error.empty();
  }
  if (cmd == "service") {  // <port> <station name> [own address] [description to write]
    std::vector<profinet::Station> found;
    error = profinet::discover(argv[2], found);
    for (const auto& s : found) {
      if (s.name != argv[3]) continue;
      profinet::Visit v(argv[2], s);
      uint32_t own = 0;
      if (!v.reachable()) {
        if (argc > 4) sim::parse_ip(argv[4], own);
        if (!own) own = v.free_address();
        printf("borrows %s: %s\n", sim::ip_text(own).c_str(), v.borrow(own).c_str());
      }
      profinet::Service d;
      error = v.read_all(d, [](const std::string& t) { return printf("... %s\n", t.c_str()), true; });
      printf("%s\n%s\n", profinet::report(s, d).c_str(), error.c_str());
      if (argc > 5) {
        profinet::Identity n = d.id;
        n.description = argv[5], n.tag = "TAG 1";
        printf("write: %s\n", v.write_identity(d.id, n).c_str());
        v.read_all(d, [](const std::string&) { return true; });
        printf("now: %s / %s\n", d.id.tag.c_str(), d.id.description.c_str());
      }
    }
    return 0;
  }
  if (cmd == "reset") {
    std::vector<profinet::Station> found;
    profinet::discover(argv[2], found);
    for (const auto& s : found) if (s.name == argv[3]) printf("reset: %s\n", profinet::factory_reset(argv[2], s.mac).c_str());
    return 0;
  }
  if (cmd == "inputs") {  // <port> <station name> <configuration with its modules>: the values the device has now
    std::vector<profinet::Station> found;
    sim::Profile p;
    if (!read_file(argv[4], text) || !sim::from_json(text, p, error)) return 1;
    profinet::discover(argv[2], found);
    for (const auto& s : found) {
      if (s.name != argv[3]) continue;
      profinet::Visit v(argv[2], s);
      if (!v.reachable()) error = v.borrow(v.free_address());
      printf("told %d %s\n", v.read_inputs(p.expected, p.signals), error.c_str());
      for (const auto& x : p.signals) printf("%s=%g ", x.name.c_str(), x.value);
      printf("\n");
    }
    return 0;
  }
  if (cmd == "web") {
    uint32_t ip = 0;
    sim::parse_ip(argv[3], ip);
    std::string name;
    error = profinet::web_gsdml(argv[2], ip, name, text);
    return printf("%s %zu %s\n", name.c_str(), text.size(), error.c_str()), 0;
  }
  sim::Profile p;
  if (!read_file(cmd == "import" || cmd == "browse" ? argv[2] : cmd, text) || !sim::from_json(text, p, error)) return fprintf(stderr, "%s\n", error.c_str()), 1;
  if (cmd == "browse") {
    std::vector<sim::BrowseItem> found;
    auto b = sim::make_browser(p);
    if (!b) return 1;
    error = b->open(argc > 3 ? argv[3] : "", found);
    for (const auto& i : found) printf("%s \"%s\"%s%s %s = %s\n", i.id.c_str(), i.name.c_str(), i.folder ? " folder" : "", i.writable ? " writable" : "", i.value ? sim::type_name(i.type) : "", i.text.c_str());
    return printf("%s\n", error.c_str()), !error.empty();
  }
  if (cmd == "import") {
    profinet::Gsdml g;
    if (!read_file(argv[3], text) || !profinet::parse_gsdml(text, g, error)) return fprintf(stderr, "%s\n", error.c_str()), 1;
    p.expected = g.heads[0].station;
    for (int i = 4; i < argc; ++i) {
      int slot = 0, module = 0;
      sscanf(argv[i], "%d=%i", &slot, &module);
      for (const auto& m : g.heads[0].modules)
        if (m.module.ident == static_cast<uint32_t>(module)) p.expected.modules.push_back(m.module), p.expected.modules.back().slot = static_cast<uint16_t>(slot);
    }
    return printf("%s", sim::to_json(p).c_str()), 0;
  }
  if (error = sim::check(p); !error.empty()) return fprintf(stderr, "check: %s\n", error.c_str()), 1;
  auto e = sim::make_engine(p);
  if (error = e->start(); !error.empty()) return fprintf(stderr, "start: %s\n", error.c_str()), 1;
  size_t shown = 0;
  for (int64_t next = sim::now_ms();;) {
    pollfd f{0, POLLIN, 0};
    if (poll(&f, 1, 50) > 0) {
      std::string line, word;
      if (!std::getline(std::cin, line)) break;
      std::istringstream in(line);
      in >> word;
      if (word == "quit") break;
      size_t i = 0;
      double v = 0;
      if (word == "set" && in >> i >> v) printf("set: %s\n", e->set_value(i, v).c_str());
      if (word == "list" && in >> word) {  // the signals of another configuration; those with the same name go on
        sim::Profile q;
        std::string t, bad;
        if (!read_file(word, t) || !sim::from_json(t, q, bad)) return fprintf(stderr, "list: %s\n", bad.c_str()), 1;
        std::vector<int> from;
        for (const auto& s : q.signals) {
          from.push_back(-1);
          for (size_t k = 0; k < p.signals.size(); ++k) if (p.signals[k].name == s.name) from.back() = static_cast<int>(k);
        }
        p.signals = q.signals;
        e->set_signals(q.signals, from);
      } else if (word == "writes") in >> word, e->set_writes(word == "on");
      if (word == "ack")
        for (const auto& v : e->events())
          if (v.can_ack) printf("ack %s: %s\n", v.source.c_str(), e->acknowledge(v, "checked").c_str());
      if (word == "events")
        for (const auto& v : e->events()) {
          printf("event %s %d %s \"%s\" %s%s\n", v.time.c_str(), v.severity, v.source.c_str(), v.message.c_str(), v.state.c_str(), v.can_ack ? ", can be acknowledged" : "");
          for (const auto& d : v.details) printf("   %s\n", d.c_str());
        }
      if (word == "fault" && in >> i) e->set_fault(static_cast<int>(i));
    }
    for (const auto n = e->log.count(); shown < n; ++shown) {
      const auto lines = e->log.lines();
      const size_t back = static_cast<size_t>(n) - shown;
      if (back <= lines.size()) printf("log: %s\n", lines[lines.size() - back].c_str());
    }
    if (sim::now_ms() < next) continue;
    next += 1000;
    const auto s = e->status();
    printf("[%d] %s |", static_cast<int>(s.level), s.text.c_str());
    const auto values = e->values();
    for (size_t i = 0; i < values.size(); ++i)
      printf(" %s=%s%s", p.signals[i].name.c_str(), (values[i].text.empty() ? sim::value_text(p.signals[i], values[i].v) : values[i].text).c_str(), values[i].good ? "" : ("(" + values[i].error + ")").c_str());
    printf("\n");
    if (e->take_profile_change(p)) printf("changed: station \"%s\" ip %s, %zu modules\n", p.station.c_str(), p.ip.c_str(), p.plugged.size());
  }
  for (const auto& d : e->status().details) printf("detail: %s\n", d.c_str());
  e->stop();
  return 0;
}
