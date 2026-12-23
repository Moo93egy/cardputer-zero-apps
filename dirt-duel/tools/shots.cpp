// Plays by script and writes pictures (PPM) of the screens. Usage: shots <folder>
#include <cstdio>
#include <string>

#include "view.h"

using namespace dirtduel;

struct NoNet : Transport {
  bool open(std::string&) override { return true; }
  void close() override {}
  void send(const Peer&, const void*, size_t) override {}
  void broadcast(const void*, size_t) override {}
  int receive(Peer&, void*, size_t) override { return -1; }
};

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : ".";
  NoNet net;
  Game game(net, argc > 2 ? static_cast<uint32_t>(std::stoul(argv[2])) : 11, {"Osama", true, argc > 3 ? std::stoi(argv[3]) : 2});
  game.set_net_status({true, "Home", "192.168.1.20"});
  View view(3);
  Canvas canvas;
  uint32_t now = 1000;
  int n = 0;
  const auto run = [&](int frames) {
    for (int i = 0; i < frames; ++i) now += 17, game.update(now), view.update(game, 0.017f);
  };
  const auto save = [&](const std::string& name) {
    view.draw(game, canvas);
    char number[16];
    std::snprintf(number, sizeof(number), "%02d", ++n);
    std::FILE* f = std::fopen((dir + "/" + number + "-" + name + ".ppm").c_str(), "wb");
    if (!f) std::exit(1);
    std::fprintf(f, "P6 %d %d 255\n", kScreenW, kScreenH);
    for (int i = 0; i < kScreenW * kScreenH; ++i) {
      const Color c = canvas.data()[i];
      const unsigned char rgb[3] = {static_cast<unsigned char>(c >> 16), static_cast<unsigned char>(c >> 8), static_cast<unsigned char>(c)};
      std::fwrite(rgb, 1, 3, f);
    }
    std::fclose(f);
  };
  const auto press = [&](ui::Key k, char c = 0) { game.key({k, c}); run(2); };
  const auto down = [&](int times) { while (times--) press(ui::Key::Down); };
  run(5), save("menu");
  down(6), press(ui::Key::Enter), save("help"), press(ui::Key::Esc);
  down(2), press(ui::Key::Enter), run(20), save("lobby"), press(ui::Key::Esc);
  press(ui::Key::Enter), save("level"), press(ui::Key::Enter);
  while (game.world().phase() == Phase::Draft) {
    if (!game.mine(game.world().turn())) { run(1); continue; }
    if (game.world().picked() >= 8 && n == 4) save("pick");
    int w = 0;
    for (int i = 0; i < kWeapons; ++i) {
      if (game.world().owner(static_cast<Weapon>(i)) < 0) w = i;
    }
    while (game.cursor() != w) press(game.cursor() / 5 == w / 5 ? ui::Key::Right : ui::Key::Down);
    if (game.world().picked() >= 8 && n == 5) save("pick-mine");
    press(ui::Key::Enter);
  }
  Ai ai(9);
  while (!game.result()) {
    const World& w = game.world();
    if (w.busy() || w.turn() != 0) {
      run(1);
      static int flying = 0;
      flying = w.busy() ? flying + 1 : 0;
      if (w.busy() && (flying == 40 || flying == 95 || flying == 125)) save(std::string(info(game.aim(w.turn()).weapon).name) + std::to_string(flying));
      continue;
    }
    run(30);
    ai.start(w, Level::Hard);
    while (!ai.think(50)) {}
    const Action a = ai.choice();
    while (game.aim(0).weapon != static_cast<Weapon>(a.a)) press(ui::Key::Tab);
    while (game.aim(0).angle != a.b) press(game.aim(0).angle < a.b ? ui::Key::Left : ui::Key::Right);
    while (game.aim(0).power != a.c) press(game.aim(0).power < a.c ? ui::Key::Up : ui::Key::Down);
    run(10);
    if (w.shots(0) % 3 == 0) save("aim");
    press(ui::Key::Enter);
  }
  run(120), save("result");
}
