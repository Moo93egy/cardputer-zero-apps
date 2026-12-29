// Plays a match with the stand-in for a person and saves pictures of the screens and the match (PPM, 320x170).
// ZEROELEVEN_SIZE=1280x720 saves them as a monitor would show them.
// Usage: zeroeleven_pictures <folder> [weather 0-3] [seed] [first team] [second team] [stadium]
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

#include "bot.h"
#include "device.h"
#include "game.h"
#include "pad.h"
#include "render.h"

using namespace ze;

int main(int argc, char** argv) {
  const auto number = [&](int i, int other) { return argc > i ? std::atoi(argv[i]) : other; };
  if (argc < 2) return 2;
  Renderer renderer;
  std::string error;
  if (!renderer.start(error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  Settings settings;
  settings.daytime = number(2, 0) % 2, settings.rain = number(2, 0) / 2, settings.stadium = number(6, 0), settings.team = number(4, 2), settings.rival = number(5, 13);
  Game game(static_cast<uint32_t>(number(3, 1)), settings);
  Bot bot;
  Input in;
  const Game::Held held = [&in](unsigned code) {
    return (code == key::kC && in.mx > 0) || (code == key::kZ && in.mx < 0) || (code == key::kF && in.my > 0) ||
           (code == key::kX && in.my < 0) || (code == key::kJ && in.pass) || (code == key::kK && in.shoot);
  };
  int count = 0;
  const auto run = [&](int steps) {
    for (int i = 0; i < steps; ++i) {
      in = game.screen() == Screen::Match ? bot.play(game.match(), 0) : Input{};
      game.update(kDt, held);
    }
  };
  int w = 0, h = 0;
  GLuint big = 0;
  if (const char* size = std::getenv("ZEROELEVEN_SIZE"); size && std::sscanf(size, "%dx%d", &w, &h) == 2) {
    GLuint parts[2];
    glGenFramebuffers(1, &big);
    glBindFramebuffer(GL_FRAMEBUFFER, big);
    glGenTextures(1, &parts[0]);
    glBindTexture(GL_TEXTURE_2D, parts[0]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, parts[0], 0);
    glGenRenderbuffers(1, &parts[1]);
    glBindRenderbuffer(GL_RENDERBUFFER, parts[1]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, parts[1]);
    renderer.output(big, w, h);
  }
  const auto save_big = [&](const char* path) {
    renderer.compose();
    std::vector<uint8_t> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    FILE* f = std::fopen(path, "wb");
    if (!f) std::exit(1);
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; i < px.size(); i += 4) std::fwrite(&px[i], 1, 3, f);
    std::fclose(f);
  };
  Game* shown = &game;
  const auto save = [&](const std::string& name) {
    shown->draw(renderer);
    char path[512];
    if (big) {
      std::snprintf(path, sizeof path, "%s/%02d-%s.ppm", argv[1], count++, name.c_str());
      return save_big(path);
    }
    const std::vector<uint16_t>& px = renderer.finish();
    std::snprintf(path, sizeof path, "%s/%02d-%s.ppm", argv[1], count++, name.c_str());
    FILE* f = std::fopen(path, "wb");
    if (!f) std::exit(1);
    std::fprintf(f, "P6\n%d %d\n255\n", kScreenW, kScreenH);
    for (int y = kScreenH - 1; y >= 0; --y)
      for (int x = 0; x < kScreenW; ++x) {
        const unsigned p = px[static_cast<size_t>(y) * kScreenW + static_cast<size_t>(x)];
        const uint8_t c[3] = {static_cast<uint8_t>((p >> 11) * 255 / 31), static_cast<uint8_t>((p >> 5 & 63) * 255 / 63), static_cast<uint8_t>((p & 31) * 255 / 31)};
        std::fwrite(c, 1, 3, f);
      }
    std::fclose(f);
  };

  run(300), save("title");
  const auto keys = [&](int key, int times) {
    while (times-- > 0) game.key(key), run(4);
  };
  game.set_tv("960x540, 55 pictures/s, desktop, copied");
  for (const int style : {-1, 1}) {
    Pad pad;
    const Axis axes[Pad::kAxes]{};
    std::getenv("ZEROELEVEN_RETRO") ? pad.start(0x081f, 0xe401, axes) : pad.start(0x054c, 0x0268, axes);
    game.set_pad(style > 0 ? &pad : nullptr);
    keys(key::kDown, 6), keys(key::kEnter, 1), run(20), save("settings");
    keys(key::kUp, 1), save("settings-end"), keys(key::kEnter, 1), run(4), save("buttons");
    if (style > 0) keys(key::kDown, 1), keys(key::kEnter, 1), save("buttons-ask"), keys(key::kEsc, 1);
    keys(key::kEsc, 1);
    keys(key::kEsc, 1), keys(key::kUp, 1), keys(key::kEnter, 1), run(20), save("help");
    keys(key::kRight, 1), run(10), save("help2");
    keys(key::kEsc, 1), keys(key::kUp, 4);
  }
  // A cup from the first match to its end
  {
    Settings with = settings;
    with.cup.start(settings.team, 1, 7);
    for (const char* name : {"cup-start", "cup-groups", "cup-quarters", "cup-end"}) {
      Game other(1, with);
      shown = &other;
      other.key(key::kDown), other.key(key::kEnter), save(name);
      if (with.cup.round == 2) other.key(key::kC), save("cup-other-group"), other.key(key::kL), save("cup-give-up");
      const int target = with.cup.round == 0 ? 2 : with.cup.round == 2 ? 3 : kCupRounds;
      while (with.cup.round < target) with.cup.round == 4 ? with.cup.finish(1, 1, 5, 4) : with.cup.finish(2, 1, 0, 0);
    }
    // Its start, and the result of the last match
    Game other(1, settings);
    shown = &other;
    for (const unsigned k : {key::kDown, key::kEnter, key::kEnter}) other.key(k);
    save("cup-options");
    with.cup.start(settings.team, 0, 7);
    while (with.cup.round < kCupRounds - 1) with.cup.finish(2, 1, 0, 0);
    Game last(1, with);
    shown = &last;
    last.key(key::kDown), last.key(key::kEnter), last.key(key::kEnter), last.update(kDt, held), save("cup-final");
    last.match().score[0] = 2, last.match().phase = Phase::FullTime, last.match().timer = 3;
    for (int i = 0; i < 90; ++i) last.update(kDt, held);
    save("cup-result");
    shown = &game;
  }
  game.key(key::kEnter), run(20), save("team");
  game.key(key::kEnter), run(20), save("opponent");
  game.key(key::kEnter), run(20), save("options");
  game.key(key::kEnter), run(20), save("ready");
  keys(key::kDown, 1), keys(key::kEnter, 1), save("setup");
  // Every page of the team setup, with its first choice open
  for (const char* page : {"lineup", "places", "habits", "marking", "strategies", "kickers"}) {
    keys(key::kDown, page[0] == 'l' ? 0 : page[0] == 'p' || page[0] == 'k' ? 2 : 1), keys(key::kEnter, 1), keys(key::kDown, 4), save(page);
    if (page[0] == 'l') keys(key::kEnter, 1), keys(key::kDown, 3), save("lineup-change"), keys(key::kEsc, 1);
    if (page[0] == 's' || page[0] == 'k') keys(key::kUp, 3), keys(key::kRight, 1), save(std::string(page) + "-2");
    keys(key::kEsc, 1);
  }
  keys(key::kEsc, 1), keys(key::kUp, 1);
  game.key(key::kEnter), run(50), save("kickoff");
  game.key(key::kEsc), run(4), save("pause");
  for (int i = 0; i < 3 && game.screen() != Screen::Match; ++i) keys(key::kEsc, 1);
  if (std::getenv("ZEROELEVEN_VIEWS")) {  // the same moment through every camera, in every stadium
    run(60 * 14);
    for (int i = 0; i < 6; ++i) {
      Settings with = settings;
      with.camera = i, with.stadium = i % 5, with.daytime = i == 1 || i == 4, with.rain = i == 4, with.players = i == 1 ? 2 : i == 2 ? 1 : 0;
      Game other(1, with);
      shown = &other;
      for (const unsigned k : {key::kEnter, key::kEnter, key::kEnter, key::kUp, key::kEnter, key::kEnter}) other.key(k);
      other.match() = game.match();
      for (int k = 0; k < 50; ++k) other.update(kDt, held);
      save("view" + std::to_string(i));
    }
    return 0;
  }
  // Two people on one device, with a PlayStation 3 controller and a copy of the SNES one
  {
    Game two(3, settings);
    shown = &two;
    Pad pads[2];
    const Axis none[Pad::kAxes]{};
    pads[0].start(0x054c, 0x0268, none), pads[1].start(0x081f, 0xe401, none);
    const auto go = [&](int from, std::initializer_list<unsigned> codes) {
      for (const unsigned k : codes) two.set_pad(&pads[from - 1]), two.key(k, from);
      for (int i = 0; i < 20; ++i) {
        for (int s = 0; s < 2; ++s) two.set_hand(s, true, &pads[s], [s](unsigned c) { return c == (s ? key::kF : key::kK); });
        two.update(kDt, [](unsigned) { return false; });
      }
    };
    go(1, {key::kDown, key::kDown, key::kDown, key::kSouth, key::kSouth}), save("two-join");
    go(2, {key::kEast}), save("two-joined");
    go(1, {key::kSouth}), save("two-team");
    go(1, {key::kSouth}), go(2, {key::kEast}), save("two-options");
    go(1, {key::kSouth}), save("two-ready");
    go(1, {key::kSouth}), save("two-kickoff");
    two.match().phase = Phase::Play;
    two.match().active[1] = 4;
    for (int i = 0; i < 10; ++i) go(1, {});
    save("two-match");
    two.set_hand(1, false, nullptr, {});
    two.update(kDt, [](unsigned) { return false; }), save("two-gone");
    shown = &game;
  }
  std::set<std::string> seen;
  int goals = 0;
  for (int i = 0; i < 60 * 60 * 15 && game.screen() == Screen::Match; ++i) {
    run(1);
    const Match& m = game.match();
    std::string name;
    if (m.phase == Phase::Goal && m.timer < 1.6f) name = "goal" + std::to_string(goals) + (m.timer < .3f ? "a" : m.timer > 1 ? "b" : "");
    else if (m.phase == Phase::Goal) name = "replay" + std::to_string(goals) + "-" + std::to_string(i / 60 % 5);
    else if (m.phase == Phase::HalfTime && m.timer > 1) name = "break" + std::to_string(m.half);
    else if (m.phase == Phase::Shootout && m.timer > .8f) name = "penalties" + std::to_string(m.kicks[0]);
    else if (m.phase == Phase::Restart && m.timer > .7f) name = "restart" + std::to_string(static_cast<int>(m.kind));
    else if (m.charging[0] && m.power[0] > .4f) name = "power" + std::to_string(i / 1800);
    else if (m.phase == Phase::Play && m.ball.shot && m.ball.owner < 0 && m.ball.loose > .15f) name = "shot" + std::to_string(i / 900);
    if (m.phase == Phase::Restart && m.kind == Kind::Kickoff) goals = m.score[0] + m.score[1];
    if (!name.empty() && seen.insert(name).second) save(name);
  }
  run(20), save("result");
  return 0;
}
