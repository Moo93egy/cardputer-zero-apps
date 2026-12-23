// Saves survive a round trip, a damaged file falls back to the copy before it, settings are kept.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

#include "core/storage.h"

static int fails;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main() {
  namespace fs = std::filesystem;
  char tmpl[] = "/tmp/beyond-test-XXXXXX";
  const std::string dir = std::string(mkdtemp(tmpl)) + "/data";
  const beyond::Storage store(dir);
  auto a = std::make_unique<be_game_t>(), b = std::make_unique<be_game_t>();
  bool damaged = true;
  CHECK(!store.load(*b, &damaged) && !damaged);

  be_init(a.get(), 42);
  const int first_year = a->year, first_month = a->month;
  CHECK(store.save(*a));
  for (int i = 0; i < 30; i++) be_step(a.get());
  CHECK(store.save(*a));
  CHECK(store.load(*b, &damaged) && !damaged && b->months == a->months && !std::strcmp(b->city[0].name, a->city[0].name));

  { std::fstream f(dir + "/world.sav", std::ios::in | std::ios::out | std::ios::binary); f.seekp(500); f.put('\x7e'); f.put('\x11'); }
  CHECK(store.load(*b, &damaged) && damaged && b->year == first_year && b->month == first_month);
  CHECK(fs::exists(dir + "/world.bad"));

  bev_nav_t n, m;
  bev_init(&n);
  bev_init(&m);
  n.speed = 3; n.volume = 0; n.autosleep = 0; n.bright = 40; n.help_seen = 0xfffffff1u;
  store.save_settings(n);
  store.load_settings(m);
  CHECK(m.speed == 3 && m.volume == 0 && m.autosleep == 0 && m.bright == 40 && m.help_seen == 0xfffffff1u);
  { std::ofstream(dir + "/settings") << "speed 99\nbright -5\nvolume x\n"; }
  bev_init(&m);
  store.load_settings(m);
  CHECK(m.speed == 2 && m.bright == 80 && m.volume == 50);

  fs::remove_all(fs::path(dir).parent_path());
  std::puts(fails ? "FAILED" : "storage tests passed");
  return fails != 0;
}
