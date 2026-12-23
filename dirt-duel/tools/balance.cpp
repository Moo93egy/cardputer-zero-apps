// Lets the computer play many matches against itself and prints what every weapon is worth.
// Usage: balance [matches] [0 easy, 1 normal, 2 hard] [level of the second player]
#include <cstdio>
#include <cstdlib>

#include "ai.h"

using namespace dirtduel;

int main(int argc, char** argv) {
  const int matches = argc > 1 ? std::atoi(argv[1]) : 100;
  const Level levels[2] = {static_cast<Level>(argc > 2 ? std::atoi(argv[2]) : 1),
                           static_cast<Level>(argc > 3 ? std::atoi(argv[3]) : argc > 2 ? std::atoi(argv[2]) : 1)};
  int fired[kWeapons] = {}, wins[2] = {}, longest = 0;
  long points[kWeapons] = {}, zero[kWeapons] = {}, self[kWeapons] = {}, total = 0, ticks = 0;
  for (int m = 0; m < matches; ++m) {
    World w(static_cast<uint32_t>(m) + 1, m & 1);
    w.quiet = true;
    Ai ai(static_cast<uint32_t>(m) * 7 + 3);
    while (w.phase() == Phase::Draft) w.apply(ai.pick(w, levels[w.turn()]));
    while (w.phase() != Phase::Over) {
      const int p = w.turn();
      ai.start(w, levels[p]);
      while (!ai.think(100)) {}
      if (!w.apply(ai.choice())) std::abort();
      int n = 0;
      while (w.busy()) w.tick(), ++n;
      longest = n > longest ? n : longest;
      ticks += n;
      const int got = w.shot_points(p, w.shots(p) - 1);
      ++fired[ai.choice().a];
      points[ai.choice().a] += got;
      zero[ai.choice().a] += got == 0;
      self[ai.choice().a] += got < 0;
      total += got;
    }
    if (w.score(0) != w.score(1)) ++wins[w.score(1) > w.score(0)];
  }
  for (int i = 0; i < kWeapons; ++i) {
    std::printf("%-8s fired %5d  points %5.1f  miss %3ld%%  hurt itself %2ld%%\n", info(static_cast<Weapon>(i)).name,
                fired[i], fired[i] ? double(points[i]) / fired[i] : 0, fired[i] ? 100 * zero[i] / fired[i] : 0,
                fired[i] ? 100 * self[i] / fired[i] : 0);
  }
  std::printf("wins %d : %d, %.1f points per shot, %.1f s per shot, longest %.1f s\n", wins[0], wins[1],
              double(total) / (matches * 20), double(ticks) / (matches * 20) / 60, longest / 60.0);
}
