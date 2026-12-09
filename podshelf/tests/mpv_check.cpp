// Manual check of the mpv backend against real mpv (not part of ctest: needs mpv installed).
// Usage: mpv_check <a.wav> <b.wav>   Each file must be 10 s long. Run with PODSHELF_MPV_AO=null.
#include <chrono>
#include <cstdio>
#include <thread>

#include "player/player.h"

using namespace podshelf;

static void run_for(Player& p, int ms) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    p.poll();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

static int failures = 0;
static void expect(bool ok, const char* what, const PlayerStatus& s) {
  std::printf("%s %-40s pos=%.2f dur=%.1f paused=%d ended=%d err=%s\n", ok ? "PASS" : "FAIL", what, s.position,
              s.duration, s.paused, s.ended, s.error.c_str());
  if (!ok) ++failures;
}

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  auto p = make_player(false);
  std::vector<Track> tracks{{argv[1], 0, 10}, {argv[2], 10, 10}};
  p->load(tracks, 13, {});
  run_for(*p, 1500);
  auto s = p->status();
  expect(s.loaded && s.position >= 13 && s.position < 16, "starts in track 2 at 13 s", s);
  expect(s.duration == 20, "total duration 20 s", s);
  p->seek(4);
  run_for(*p, 1200);
  s = p->status();
  expect(s.position >= 4 && s.position < 7, "seek back into track 1", s);
  p->set_paused(true);
  run_for(*p, 600);
  const double held = p->status().position;
  run_for(*p, 800);
  s = p->status();
  expect(s.paused && s.position - held < 0.1, "pause holds position", s);
  p->set_paused(false);
  p->seek(8.5);
  run_for(*p, 2500);
  s = p->status();
  expect(s.position > 10 && s.position < 12.5, "plays across the track boundary", s);
  p->seek(19);
  run_for(*p, 2500);
  s = p->status();
  expect(s.ended, "reaches the end", s);
  std::printf("%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
