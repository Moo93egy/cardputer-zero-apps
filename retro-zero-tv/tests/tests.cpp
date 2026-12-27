// Where pictures go on the monitor, and how controllers are read. Build and run: tests/run.sh
#include <linux/input-event-codes.h>

#include <cmath>
#include <cstdio>

#include "Input/pad.h"
#include "Tv/place.h"

static int g_failed;
#define CHECK(x)                                          \
  do {                                                    \
    if (!(x)) {                                           \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); \
      ++g_failed;                                         \
    }                                                     \
  } while (0)

using namespace tv;
using pads::Axis;
using pads::Pad;

static bool is(const Place& p, int x, int y, int w, int h) { return p.x == x && p.y == y && p.w == w && p.h == h; }

static void test_place() {
  CHECK(is(place(1280, 720, 4 / 3.f, Mode::Original), 160, 0, 960, 720));
  CHECK(is(place(1280, 720, 4 / 3.f, Mode::Fill), 0, 0, 1280, 720));
  CHECK(is(place(1024, 768, 16 / 9.f, Mode::Original), 0, 96, 1024, 576));
  CHECK(is(place(1280, 720, 3 / 4.f, Mode::Original), 370, 0, 540, 720));
  CHECK(std::fabs(shape(0, 160, 144, 0) - 160 / 144.f) < .001f);          // no answer: square pixels
  CHECK(std::fabs(shape(4 / 3.f, 256, 224, 0) - 4 / 3.f) < .001f);
  CHECK(std::fabs(shape(4 / 3.f, 288, 224, 1) - 3 / 4.f) < .001f);        // the tube before turning it
  CHECK(std::fabs(shape(3 / 4.f, 288, 224, 3) - 3 / 4.f) < .001f);        // the turned picture
  CHECK(std::fabs(shape(4 / 3.f, 320, 240, 2) - 4 / 3.f) < .001f);        // upside down stays wide
  CHECK(std::fabs(shape(NAN, 320, 240, 0) - 4 / 3.f) < .001f);
}

static void test_pads() {
  Pad pad;
  Axis xbox[Pad::kAxes];
  xbox[ABS_X] = xbox[ABS_Y] = xbox[ABS_RX] = xbox[ABS_RY] = {0, -32768, 32767};
  xbox[ABS_Z] = xbox[ABS_RZ] = {0, 0, 1023};
  xbox[ABS_HAT0X] = xbox[ABS_HAT0Y] = {0, -1, 1};
  pad.start(0x045e, 0x028e, xbox);
  CHECK(pad.held(true) == 0 && pad.style() == Pad::Style::Letters);
  pad.event(EV_KEY, BTN_SOUTH, 1), pad.event(EV_ABS, ABS_RZ, 1000);
  CHECK(pad.held(true) == (Pad::South | Pad::R2));
  pad.event(EV_KEY, BTN_SOUTH, 0), pad.event(EV_ABS, ABS_RZ, 0);
  float x = 0, y = 0;
  pad.event(EV_ABS, ABS_X, 2000);  // a worn stick
  pad.stick(x, y);
  CHECK(x == 0 && y == 0 && pad.held(true) == 0);
  pad.event(EV_ABS, ABS_X, 32767);
  pad.stick(x, y);
  CHECK(x > .95f && std::fabs(y) < .001f);
  CHECK(pad.held(true) == Pad::Right && pad.held(false) == 0);  // a game with an analogue stick must not see both
  pad.event(EV_ABS, ABS_X, 0), pad.event(EV_ABS, ABS_HAT0Y, 1);
  CHECK(pad.held(false) == Pad::Down);
  pad.event(EV_ABS, ABS_RY, -32768);
  pad.right_stick(x, y);
  CHECK(std::fabs(x) < .001f && y > .95f);
}

int main() {
  test_place();
  test_pads();
  std::printf(g_failed ? "%d checks failed\n" : "all checks passed\n", g_failed);
  return g_failed != 0;
}
