// Plays many matches computer against computer and prints averages, to balance the levels.
#include <cstdio>
#include <cstdlib>

#include "bot.h"
#include "sim.h"
#include "teams.h"
using namespace ze;
int main(int argc, char** argv) {
  const int games = argc > 1 ? std::atoi(argv[1]) : 100;
  // a = 3: the bot that plays like a person
  const int only = argc > 2 ? std::atoi(argv[2]) : 0;
  for (int a = only; a < 4; ++a)
    for (int b = 0; b <= std::min(a, 2); ++b) {
      double g[2] = {}, sh[2] = {}, sv[2] = {}, st[2] = {}, fo[2] = {}, pa[2] = {}, re[2] = {}, bt[2] = {}, time = 0;
      int wins[2] = {}, stuck = 0, shoot = 0, golden = 0;
      for (int k = 0; k < games; ++k) {
        Match m;
        m.cpu[0] = m.cpu[1] = true;
        m.cpu[0] = a < 3;
        m.level[0] = static_cast<Level>(std::min(a, 2));
        m.level[1] = static_cast<Level>(b);
        const Team& team = kTeams[k * 7 % kTeamCount];
        for (int s = 0; s < 2; ++s) put_on(m, s, team, best_sheet(team));
        start_match(m, 1000u * static_cast<unsigned>(k) + 17);
        Input in[2];
        Bot bot;
        int n = 0;
        while (m.phase != Phase::FullTime && n < 60 * 60 * 15) {
          if (a == 3) in[0] = bot.play(m, 0);
          step(m, in);
          ++n;
        }
        if (m.phase != Phase::FullTime) ++stuck;
        time += n / 60.;
        shoot += m.kicks[0] > 0;
        golden += m.half == 2;
        if (const int w = winner(m); w >= 0) ++wins[w];
        for (int s = 0; s < 2; ++s)
          g[s] += m.score[s], sh[s] += m.shots[s], sv[s] += m.saves[s], st[s] += m.steals[s], fo[s] += m.fouls[s], pa[s] += m.passes[s], re[s] += m.received[s], bt[s] += m.ball_time[s] / 60.;
      }
      const double n = games;
      std::printf("level %d-%d  wins %d-%d  golden %d shootouts %d  %.0f s  stuck %d\n", a, b, wins[0], wins[1], golden, shoot, time / n, stuck);
      std::printf("   goals %.2f-%.2f shots %.1f-%.1f saves %.1f-%.1f steals %.0f-%.0f fouls %.1f-%.1f passes %.0f-%.0f received %.0f-%.0f ball %.0f-%.0f s\n",
                  g[0] / n, g[1] / n, sh[0] / n, sh[1] / n, sv[0] / n, sv[1] / n, st[0] / n, st[1] / n, fo[0] / n, fo[1] / n, pa[0] / n, pa[1] / n, re[0] / n, re[1] / n, bt[0] / n, bt[1] / n);
    }
}
