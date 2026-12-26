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
  for (int i = 0; i < BEV_NRUNS; i++) n.runs[i] = {4000000000u - i, static_cast<uint16_t>(65000 + i), static_cast<uint8_t>(i % BE_ERA_COUNT), static_cast<uint8_t>(255 - i * 40)};
  store.save_settings(n);
  store.load_settings(m);
  CHECK(m.speed == 3 && m.volume == 0 && m.autosleep == 0 && m.bright == 40 && m.help_seen == 0xfffffff1u);
  for (int i = 0; i < BEV_NRUNS; i++)
    CHECK(m.runs[i].score == n.runs[i].score && m.runs[i].year == n.runs[i].year && m.runs[i].era == n.runs[i].era && m.runs[i].won == n.runs[i].won);
  { std::ofstream(dir + "/settings") << "speed 99\nbright -5\nvolume x\n"; }
  bev_init(&m);
  store.load_settings(m);
  CHECK(m.speed == 2 && m.bright == 80 && m.volume == 50);

  // a world from the version in the store opens, and the old file is kept beside the new one
  fs::copy_file(TEST_DATA "/world-0.6.0.sav", dir + "/world.sav", fs::copy_options::overwrite_existing);
  CHECK(store.load(*b, &damaged) && !damaged && b->year == 955 && fs::file_size(dir + "/world-old.sav") == 10788);
  CHECK(store.save(*b) && fs::remove(dir + "/world-old.sav"));
  CHECK(store.load(*b, &damaged) && !damaged && !fs::exists(dir + "/world-old.sav"));

  fs::remove_all(fs::path(dir).parent_path());
  std::puts(fails ? "FAILED" : "storage tests passed");
  return fails != 0;
}
