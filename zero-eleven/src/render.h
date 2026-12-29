// Draws the match in 3D and flat things (text, boxes) over it, and reads the finished 320x170 picture back.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "body.h"
#include "gl.h"
#include "sim.h"
#include "teams.h"
#include "v3.h"

namespace ze {

constexpr int kScreenW = 320, kScreenH = 170;

enum class Weather : uint8_t { Day, Night, Rain, WetNight };
inline bool rains(Weather w) { return w >= Weather::Rain; }
inline bool dark(Weather w) { return w == Weather::Night || w == Weather::WetNight; }

// The grounds differ in the pattern of the grass, the seats and the stands.
constexpr int kStadiums = 5;
const char* stadium_name(int stadium);

struct Look {
  Kit kits[2], keepers[2];
  int team[2] = {0, 0};  // for the players' looks
  uint8_t who[kPlayers] = {};  // their places in the squad
  Weather weather = Weather::Day;
  int stadium = 0;
  float size = 1;        // of the players; the pitch is a little small for them
  int me = 0;            // whose player gets the golden ring
};

struct Camera {
  V3 eye, at;
  float focal = 430;  // pixels
};

struct Color {
  uint8_t r, g, b, a;
};
inline Color rgb(uint32_t c, int a = 255) {
  return {static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c), static_cast<uint8_t>(a)};
}
enum class Align { Left, Center, Right };

class Renderer {
 public:
  bool start(std::string& error);
  // Draw into this framebuffer from now on, upside down as screens want it; 0 is the 320x170 picture of the LCD.
  // The coordinates stay those of the LCD; other shapes show more of the pitch at the edges.
  void output(GLuint fbo, int w, int h);
  // The 3D picture. `cheer` 0..1 moves the crowd; `show` limits the drawn players (one bit each).
  void world(const Match& m, const Look& look, const Camera& camera, float time, float cheer, uint32_t show = (1u << kPlayers) - 1);
  // Flat drawing in screen pixels, 0, 0 at the top left. Everything between world() and finish().
  void rect(float x, float y, float w, float h, Color c);
  void fade(float x, float y, float w, float h, Color left, Color right);
  void triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c);
  void text(int size, float x, float y, const std::string& s, Color c, Align align = Align::Left);  // y = baseline
  void shadow_text(int size, float x, float y, const std::string& s, Color c, Align align = Align::Left);
  static float width(int size, const std::string& s);
  static std::string fit(std::string s, float room);  // in the small letters; what is too long ends with a dot
  // Where a point of the last world() is on the screen; false if it is behind the camera.
  bool project(V3 p, float& x, float& y) const;
  // Finishes the picture in output().
  void compose();
  // The same for the LCD, and reads it: RGB565, bottom row first.
  const std::vector<uint16_t>& finish();
  // The LCD's picture that compose() has drawn. Waits until the graphics chip is done with it.
  const std::vector<uint16_t>& read();

 private:
  struct Target {
    GLuint fbo = 0, texture = 0;
    int w = 0, h = 0;
  };
  struct BodyProgram {
    GLuint id = 0;
    GLint matrix = -1, bones = -1, paint = -1, light = -1, eye = -1, fine = -1;
  };
  struct Part {
    V3 a, b;
    float ra, rb;
    uint32_t colour;
  };
  struct Flat {
    float x, y, u, v;
    Color c;
  };
  struct Solid {
    float x, y, z;
    Color c;
  };
  struct Print {
    float x, y, z, u, v;
    Color c;
  };
  void sharp_textures();
  void digit_texture();
  static Target make_target(int w, int h, bool depth);
  void figure_mesh();
  void world_mesh();
  void draw_figure(const Part* parts, int n, bool shadow);
  void body_mesh();
  void draw_players(const Match& m, const Look& look, V3 light, float time, uint32_t show);
  void shade(V2 at, float size);
  float pixels_per_metre(V2 at) const;
  void shirt_number(const Bones& bones, int number, const Kit& kit, V3 light, bool chest);
  void draw_prints();
  void draw_ball(const Match& m);
  void draw_solids();
  void ribbon(const Match& m);
  void ring(const Player& p, Color c);
  void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c, Color right);

  GLuint figure_ = 0, world_ = 0, flat_ = 0, solid_ = 0, copy_ = 0;
  GLint fm_ = 0, fa_ = 0, fb_ = 0, fc_ = 0, fs_ = 0, fl_ = 0, wm_ = 0, wt_ = 0, wo_ = 0, sm_ = 0;
  BodyProgram body_far_, body_close_;
  GLuint body_vbo_ = 0, body_ibo_ = 0;
  GLint pm_ = 0;
  Range body_figure_[2], body_face_, body_hair_[2][kHairStyles];
  GLuint figure_vbo_ = 0, figure_ibo_ = 0, world_vbo_ = 0, flat_vbo_ = 0, copy_vbo_ = 0;
  GLuint ground_ = 0, crowd_ = 0, boards_ = 0, sharp_boards_ = 0, white_ = 0, atlas_ = 0;
  Target small_, big_, out_;  // out_.fbo is 0 for the LCD
  float wide_view_ = kScreenW, high_view_ = kScreenH;  // what output() shows, in pixels of the LCD
  GLuint sharp_ = 0, letters_ = 0, digits_ = 0, print_ = 0;
  GLint fv_ = 0, lv_ = 0;
  int pattern_ = -1;  // of the grass in ground_
  bool smooth_ = true, direct_ = true, drawn_ = false;
  int per_part_ = 0, net_count_ = 0, seats_ = 0, fixed_ = 0, seat_count_[4] = {}, seat_first_[4] = {};
  float matrix_[16] = {};
  float spin_[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  V3 last_ball_, eye_;  // eye_: the way to the camera
  std::vector<V3> trail_;
  std::vector<Flat> flats_;
  std::vector<Solid> solids_;
  std::vector<Print> prints_;
  std::vector<uint16_t> pixels_;
  std::vector<uint8_t> wide_;
};

}  // namespace ze
