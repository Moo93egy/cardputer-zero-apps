#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <GLES2/gl2ext.h>

#include "font.h"

namespace ze {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kGroundX = 50, kGroundY = 34;  // half of the ground picture
constexpr int kParts = 13;                     // of the ball, the most that is drawn at once
constexpr int kGround = 6;
// From how many pixels per metre on a player gets round limbs, a face, and light at every pixel instead of every corner
constexpr float kClose = 34;

// Column-major view-projection matrix.
void view(const Camera& c, float w, float h, bool flip, float* m) {
  const V3 f = norm(c.at - c.eye), r = norm(cross(f, {0, 0, 1})), u = cross(r, f);
  const float zn = 6, zf = 190, sx = 2 * c.focal / w, sy = (flip ? -2 : 2) * c.focal / h;
  const float a = (zf + zn) / (zf - zn), b = -2 * zf * zn / (zf - zn);
  const V3 rows[4] = {r * sx, u * sy, f * a, f};
  const float d[4] = {-dot(r, c.eye) * sx, -dot(u, c.eye) * sy, -dot(f, c.eye) * a + b, -dot(f, c.eye)};
  for (int i = 0; i < 4; ++i) {
    m[i] = rows[i].x;
    m[4 + i] = rows[i].y;
    m[8 + i] = rows[i].z;
    m[12 + i] = d[i];
  }
}

// --- Shaders ---------------------------------------------------------------------

// Ball, posts and flags: every part is a capsule between two points, placed by the vertex shader.
// `shadow` flattens the same figure onto the grass along the light.
const char* kFigureVs = R"(
attribute vec4 a;   // direction on the unit sphere, end (0 or 1)
attribute float b;  // part
uniform mat4 m;
uniform vec4 pa[13];
uniform vec4 pb[13];
uniform vec4 pc[13];
uniform float shadow;
uniform vec3 light;
varying vec4 c;
void main() {
  int i = int(b + 0.5);
  vec4 A = pa[i], B = pb[i];
  vec3 d = B.xyz - A.xyz;
  vec3 w = normalize(d + vec3(0.0, 0.0001, 0.0002));
  vec3 u = normalize(cross(w, abs(w.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
  vec3 n = u * a.x + cross(w, u) * a.y + w * a.z;
  vec3 p = mix(A.xyz, B.xyz, a.w) + n * mix(A.w, B.w, a.w);
  float l = 0.42 + 0.16 * n.z + 0.72 * max(dot(n, vec3(-0.448, -0.366, 0.815)), 0.0);
  c = vec4(pc[i].rgb * l * light, 1.0);
  if (shadow > 0.5) {
    float h = max(p.z, 0.0);
    p = vec3(p.x + h * 0.55, p.y + h * 0.45, 0.02);
    c = vec4(0.0, 0.05, 0.0, 0.45);
  }
  gl_Position = m * vec4(p, 1.0);
})";
// A player: the body follows two bones at each point. Two programs share this start: every value handed on from the
// corners to the pixels costs the graphics chip time, and only somebody seen close up is worth it.
#define ZE_BODY                                                                                                          \
  "attribute vec3 a;"                                                                                                    \
  "attribute vec3 b;" /* two bones, share of the second */                                                               \
  "attribute vec3 c;" /* normal */                                                                                       \
  "attribute vec2 k;" /* material, shade */                                                                              \
  "uniform mat4 m;"                                                                                                      \
  "uniform vec4 bone[39];"                                                                                               \
  "uniform vec4 paint[10];"                                                                                              \
  "uniform vec3 light;"                                                                                                  \
  "vec3 n;"                                                                                                              \
  "void stand() {"                                                                                                       \
  "  int i = int(b.x + 0.5) * 3, j = int(b.y + 0.5) * 3;"                                                                \
  "  vec4 r0 = mix(bone[i], bone[j], b.z), r1 = mix(bone[i + 1], bone[j + 1], b.z), r2 = mix(bone[i + 2], bone[j + 2], b.z);" \
  "  vec4 q = vec4(a, 1.0);"                                                                                             \
  "  gl_Position = m * vec4(dot(r0, q), dot(r1, q), dot(r2, q), 1.0);"                                                   \
  "  n = vec3(dot(r0.xyz, c), dot(r1.xyz, c), dot(r2.xyz, c));"                                                          \
  "}"
// Sun, sky from above, green light back from the grass, and a bright edge against the background.
#define ZE_LIGHT                                                                                                         \
  "uniform vec3 eye;" /* towards the camera */                                                                           \
  "vec3 lit(vec3 w) {"                                                                                                   \
  "  float sun = max(dot(w, vec3(-0.448, -0.366, 0.815)), 0.0), edge = 1.0 - max(dot(w, eye), 0.0), up = 0.5 + 0.5 * w.z;" \
  "  return mix(vec3(0.27, 0.34, 0.22), vec3(0.50, 0.54, 0.62), up) + sun * vec3(0.72, 0.68, 0.60) + 0.35 * edge * edge * edge * up;" \
  "}"
// Far away: light at the corners
const char* kBodyVs = ZE_BODY ZE_LIGHT
    "varying vec3 t;"
    "void main() { stand(); t = paint[int(k.x + 0.5)].rgb * k.y * light * lit(normalize(n)); }";
const char* kBodyFs = "precision mediump float; varying vec3 t; void main() { gl_FragColor = vec4(t, 1.0); }";
// Close up: light at every pixel, and creases in the shirt and the shorts
const char* kCloseVs = ZE_BODY
    "varying vec3 t, w; varying vec4 cloth;"  // cloth: where on the body, and how much it creases
    "void main() {"
    "  stand();"
    "  w = n;"
    "  t = paint[int(k.x + 0.5)].rgb * k.y * light;"
    "  cloth = vec4(a, k.x < 0.5 || (k.x > 1.5 && k.x < 2.5) ? 1.0 : 0.0);"
    "}";
const char* kCloseFs =
    "precision mediump float; varying vec3 t, w; varying vec4 cloth;" ZE_LIGHT
    "uniform float fine;"  // 0..1, creases only where they are bigger than a pixel
    "void main() {"
    "  vec3 v = w;"
    "  v.z += fine * cloth.w * 0.22 * sin(cloth.z * 34.0 + cloth.y * 17.0 + 2.0 * sin(cloth.y * 13.0 + cloth.x * 9.0));"
    "  gl_FragColor = vec4(t * lit(normalize(v)), 1.0);"
    "}";
// The numbers on the shirts
const char* kPrintVs = "attribute vec3 a; attribute vec2 b; attribute vec4 c; uniform mat4 m; varying vec2 t; varying vec4 k;"
                       "void main() { t = b; k = c; gl_Position = m * vec4(a, 1.0); }";
const char* kColourFs = "precision mediump float; varying vec4 c; void main() { gl_FragColor = c; }";

const char* kWorldVs = R"(
attribute vec4 a;
attribute vec2 b;
uniform mat4 m;
uniform vec2 shift;
varying vec2 t;
void main() { t = b + shift; gl_Position = m * vec4(a.xyz, 1.0); })";
const char* kWorldFs =
    "precision mediump float; varying vec2 t; uniform sampler2D s; uniform vec4 light;"
    "void main() { gl_FragColor = vec4(texture2D(s, t).rgb * light.rgb, light.a); }";

const char* kSolidVs = "attribute vec4 a; attribute vec4 c; uniform mat4 m; varying vec4 k;"
                       "void main() { k = c; gl_Position = m * vec4(a.xyz, 1.0); }";
const char* kSolidFs = "precision mediump float; varying vec4 k; void main() { gl_FragColor = k; }";

const char* kFlatVs = R"(
attribute vec2 a;
attribute vec2 b;
attribute vec4 c;
uniform vec4 view;  // from the middle of the LCD picture to the edges of this one
varying vec2 t;
varying vec4 k;
void main() {
  t = b;
  k = c;
  gl_Position = vec4((a - view.xy) * view.zw, 0.0, 1.0);
})";
const char* kFlatFs = "precision mediump float; varying vec2 t; varying vec4 k; uniform sampler2D s;"
                      "void main() { gl_FragColor = vec4(k.rgb, k.a * texture2D(s, t).a); }";

const char* kSharpFs = "precision mediump float; varying vec2 t; varying vec4 k; uniform sampler2D s;"
                       "void main() { gl_FragColor = vec4(k.rgb, k.a * smoothstep(0.44, 0.56, texture2D(s, t).a)); }";

const char* kCopyVs = "attribute vec4 a; varying vec2 t; void main() { t = a.xy * 0.5 + 0.5; gl_Position = vec4(a.xy, 0.0, 1.0); }";
const char* kCopyFs = "precision mediump float; varying vec2 t; uniform sampler2D s; void main() { gl_FragColor = texture2D(s, t); }";

// --- Textures --------------------------------------------------------------------

struct Image {
  int w, h;
  std::vector<uint8_t> px;
  Image(int w_, int h_) : w(w_), h(h_), px(static_cast<size_t>(w_) * h_ * 4, 255) {}
  uint8_t* at(int x, int y) { return &px[(static_cast<size_t>(y) * w + x) * 4]; }
  void set(int x, int y, int r, int g, int b) {
    uint8_t* p = at(x, y);
    p[0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
    p[1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
    p[2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
  }
};

GLuint upload(const Image& im) {
  GLuint t = 0;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  std::vector<uint16_t> px(static_cast<size_t>(im.w) * im.h);  // half the memory of 32 bits
  for (size_t i = 0; i < px.size(); ++i) {
    const uint8_t* p = &im.px[i * 4];
    px[i] = static_cast<uint16_t>((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3);
  }
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, im.w, im.h, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, px.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glGenerateMipmap(GL_TEXTURE_2D);
  return t;
}

// Pattern of the grass, colour of the seats, and which stands there are: far, left, right, near (one bit each)
struct Stadium {
  const char* name;
  int pattern;
  V3 seats;
  int stands;
};
constexpr Stadium kGrounds[kStadiums] = {{"City Arena", 0, {1, 1, 1}, 15}, {"Harbour Park", 1, {.82f, .95f, 1.1f}, 15}, {"Royal Bowl", 2, {1.12f, .92f, .86f}, 15},
                                         {"Old Ground", 3, {.92f, .9f, .8f}, 9}, {"Desert Dome", 4, {1.14f, 1.04f, .8f}, 15}};

// One quarter of the ground, from the middle to a corner; the texture unit mirrors it for the others. The memory of the 3D
// chip is small and a monitor needs most of it. Every line is drawn as a shape and not looked for at each point.
GLuint pitch_texture(int pattern) {
  constexpr int w = 1024, h = 512;
  constexpr float lw = .075f;
  std::vector<uint16_t> px(static_cast<size_t>(w) * h);
  const auto colour = [](int r, int g, int b) { return static_cast<uint16_t>((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); };
  unsigned seed = 99;
  const float sx = w / kGroundX, sy = h / kGroundY;
  for (int j = 0; j < h; ++j) {
    const float y = (static_cast<float>(j) + .5f) / sy;
    for (int i = 0; i < w; ++i) {
      const float x = (static_cast<float>(i) + .5f) / sx;
      seed = seed * 1664525u + 1013904223u;
      const int n = static_cast<int>(seed >> 28) - 8;
      if (y > kHalfY + 2.2f || x > kHalfX + 4.6f) px[static_cast<size_t>(j) * w + i] = colour(44 + n, 66 + n, 84 + n);
      else {
        // Mown in squares, bands, rings or diagonally, and worn where they play most, on the old ground more than elsewhere
        const int column = static_cast<int>(x / 7 + .5f), row = static_cast<int>(y / 9 + .5f);
        const bool light = pattern == 0 ? (column + row) % 2 == 0 : pattern == 2 ? static_cast<int>(std::hypot(x, y) / 5.5f) % 2 :
                           pattern == 4 ? static_cast<int>((x + y) / 7) % 2 : static_cast<int>(x / 5.25f + .5f) % 2;
        const float goal = kHalfX - 3 - x;
        const float mouth = 1 - std::hypot(goal / 5, y / 5.5f), centre = 1 - std::hypot(x / 7, y / 5), spot = 1 - std::hypot((goal - kSpot + 3) / 1.6f, y / 1.6f);
        const float patch = .75f + .25f * std::sin(x * 1.9f + 1.7f * std::sin(y * 1.3f)) * std::sin(y * 2.3f + x * .7f);
        const float worn = std::clamp(std::max({mouth * 1.1f, centre * .5f, spot * .8f}), 0.f, .8f) * patch * (pattern == 3 ? 1.f : .4f);
        const bool old = pattern == 3;
        const int g[3] = {old ? light ? 82 : 68 : light ? 70 : 58, old ? light ? 128 : 110 : light ? 150 : 134, old ? light ? 54 : 46 : light ? 66 : 58}, earth[3] = {124, 112, 66};
        int c[3];
        for (int k = 0; k < 3; ++k) c[k] = g[k] + static_cast<int>(static_cast<float>(earth[k] - g[k]) * worn) + n;
        px[static_cast<size_t>(j) * w + i] = colour(c[0], c[1], c[2]);
      }
    }
  }
  const uint16_t white = colour(238, 246, 238);
  const auto box = [&](float x0, float y0, float x1, float y1) {
    if (x1 < 0 || y1 < 0) return;  // in another quarter
    for (int j = static_cast<int>(std::max(0.f, y0) * sy); j <= static_cast<int>(y1 * sy); ++j)
      for (int i = static_cast<int>(std::max(0.f, x0) * sx); i <= static_cast<int>(x1 * sx); ++i) px[static_cast<size_t>(j) * w + i] = white;
  };
  const auto frame = [&](float x0, float y0, float x1, float y1) {
    box(x0 - lw, y0 - lw, x1 + lw, y0 + lw), box(x0 - lw, y1 - lw, x1 + lw, y1 + lw);
    box(x0 - lw, y0 - lw, x0 + lw, y1 + lw), box(x1 - lw, y0 - lw, x1 + lw, y1 + lw);
  };
  const auto ring = [&](float cx, float cy, float radius, float from, float to) {
    for (float a = from; a < to; a += .02f / radius) {
      const float x = cx + radius * std::cos(a), y = cy + radius * std::sin(a);
      box(x - lw * .7f, y - lw * .7f, x + lw * .7f, y + lw * .7f);
    }
  };
  frame(-kHalfX, -kHalfY, kHalfX, kHalfY);
  box(-lw, -kHalfY, lw, kHalfY);
  ring(0, 0, kWall, 0, 2 * kPi);
  box(-.22f, -.22f, .22f, .22f);
  const float arc = std::acos((kBoxX - kSpot) / kWall);
  const float spot = kHalfX - kSpot;
  frame(kHalfX - kBoxX, -kBoxY, kHalfX, kBoxY);
  frame(kHalfX - 4.6f, -7.6f, kHalfX, 7.6f);
  box(spot - .2f, -.2f, spot + .2f, .2f);
  ring(spot, 0, kWall, kPi - arc, kPi + arc);
  ring(kHalfX, kHalfY, .9f, kPi, 1.5f * kPi);
  GLuint t = 0;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, px.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glGenerateMipmap(GL_TEXTURE_2D);
  return t;
}

Image crowd_picture() {
  const int shirts[6][3] = {{226, 48, 58}, {38, 104, 226}, {245, 245, 245}, {250, 200, 60}, {70, 70, 84}, {236, 130, 50}};
  Image im(512, 128);
  unsigned seed = 7;
  auto next = [&seed] { return (seed = seed * 1103515245u + 12345u) >> 16 & 0x7fff; };
  for (int j = 0; j < im.h; ++j)
    for (int i = 0; i < im.w; ++i) im.set(i, j, 52, 64, 104);
  for (int row = 0; row < 16; ++row)
    for (int seat = 0; seat < 64; ++seat) {
      if (next() % 8 == 0) continue;
      const int* c = shirts[next() % 6];
      const int x = seat * 8 + (row % 2) * 4, y = row * 8, skin = static_cast<int>(next() % 90);
      for (int k = 1; k < 7; ++k) {
        for (int l = 0; l < 4; ++l) im.set((x + k) % im.w, y + l, c[0], c[1], c[2]);
        if (k > 1 && k < 6)
          for (int l = 4; l < 7; ++l) im.set((x + k) % im.w, y + l, 236 - skin, 184 - skin, 148 - skin);
      }
    }
  return im;
}

std::vector<uint8_t> unpack(const uint8_t* data, int bytes, int w, int h) {
  std::vector<uint8_t> out;
  out.reserve(static_cast<size_t>(w) * h);
  for (int i = 0; i < bytes; ++i) {
    if (data[i]) out.push_back(data[i]);
    else out.insert(out.end(), data[++i], 0);
  }
  out.resize(static_cast<size_t>(w) * h);
  for (int y = h - h / 64; y < h; ++y)  // a solid corner for plain shapes
    for (int x = w - 4; x < w; ++x) out[static_cast<size_t>(y) * w + x] = 255;
  return out;
}

const Glyph& glyph(int size, char c) {
  const Glyph* set = size == 0 ? kGlyphs0 : size == 1 ? kGlyphs1 : kGlyphs2;
  return set[c >= 32 && c < 127 ? c - 32 : '?' - 32];
}

const Glyph& sharp(int size, char c) {
  const Glyph* set = size == 0 ? kSharp0 : size == 1 ? kSharp1 : kSharp2;
  return set[c >= 32 && c < 127 ? c - 32 : '?' - 32];
}

// The advertising boards, 512x32 times `k`.
Image board_picture(const std::vector<uint8_t>& atlas, int k) {
  struct Board {
    uint32_t back, front;
    const char* words;
  };
  constexpr Board kBoards[4] = {{0x0C1B22, 0xB8F13C, "ZERO ELEVEN"}, {0x0E7C86, 0xFFFFFF, "KICK OFF"},
                                {0xF2F4EE, 0x14323C, "FAIR PLAY"}, {0x6A3FC8, 0xFFFFFF, "ARM64 ARENA"}};
  Image im(512 * k, 32 * k);
  for (int n = 0; n < 4; ++n) {
    const Board& bd = kBoards[n];
    for (int y = 0; y < im.h; ++y)
      for (int x = 0; x < 128 * k; ++x)
        im.set(n * 128 * k + x, y, static_cast<int>(bd.back >> 16), static_cast<int>(bd.back >> 8 & 255), static_cast<int>(bd.back & 255));
    float pen = static_cast<float>(n * 128 + 64) - Renderer::width(1, bd.words) / 2;
    for (const char* c = bd.words; *c; ++c) {
      const Glyph& g = glyph(1, *c);
      const auto ink = [&](int px, int row, int a) {
        const int py = im.h - 1 - row;  // the picture starts at the bottom
        if (a <= 0 || px < 0 || px >= im.w || py < 0 || py >= im.h) return;
        uint8_t* p = im.at(px, py);
        for (int i = 0; i < 3; ++i) p[i] = static_cast<uint8_t>(p[i] + (static_cast<int>(bd.front >> (16 - 8 * i) & 255) - p[i]) * a / 255);
      };
      if (k == 1) {
        for (int y = 0; y < g.h; ++y)
          for (int x = 0; x < g.w; ++x) ink(static_cast<int>(pen) + g.x + x, 21 + g.y + y, atlas[static_cast<size_t>(g.v + y) * kAtlasW + g.u + x]);
      } else {
        const Glyph& f = sharp(1, *c);
        const float texel = static_cast<float>(f.advance) / 4096 * static_cast<float>(k);  // in pixels of this picture
        const int left = static_cast<int>(pen * static_cast<float>(k) + f.x * texel), top = static_cast<int>(21.f * static_cast<float>(k) + f.y * texel);
        for (int y = 0; y < static_cast<int>(f.h * texel); ++y)
          for (int x = 0; x < static_cast<int>(f.w * texel); ++x) {
            const float u = std::clamp((static_cast<float>(x) + .5f) / texel - .5f, 0.f, f.w - 1.01f), v = std::clamp((static_cast<float>(y) + .5f) / texel - .5f, 0.f, f.h - 1.01f);
            const int iu = static_cast<int>(u), iv = static_cast<int>(v);
            const auto at = [&](int i, int j) { return static_cast<float>(atlas[static_cast<size_t>(f.v + iv + j) * kSharpW + f.u + iu + i]); };
            const float fu = u - static_cast<float>(iu), fv = v - static_cast<float>(iv);
            const float d = (at(0, 0) * (1 - fu) + at(1, 0) * fu) * (1 - fv) + (at(0, 1) * (1 - fu) + at(1, 1) * fu) * fv;
            ink(left + x, top + y, static_cast<int>(std::clamp((d - 112) / 31, 0.f, 1.f) * 255));
          }
      }
      pen += static_cast<float>(g.advance) / 16;
    }
  }
  return im;
}

struct Vertex {
  float p[4], q[2];
};

const uint32_t kSkins[5] = {0xF0BC98, 0xD59C72, 0xB07A50, 0x885638, 0x5E3C2A};
const uint32_t kHairs[5] = {0x2A1D17, 0x764A24, 0x15120F, 0xDDB862, 0xA0522A};
// A mix of skins and hairs for each group of teams, not a likeness of anybody.
const uint8_t kLooks[kGroupCount][12] = {
    {3, 4, 4, 3, 4, 2, 2, 2, 2, 0, 2, 2}, {0, 1, 0, 1, 0, 1, 2, 2, 0, 2, 2, 0}, {0, 3, 1, 4, 0, 2, 1, 2, 2, 2, 4, 0},
    {0, 0, 1, 0, 3, 1, 1, 3, 2, 0, 2, 1}, {1, 4, 0, 2, 3, 1, 0, 2, 3, 2, 2, 1}, {1, 2, 0, 3, 1, 4, 0, 2, 1, 2, 0, 2}};
const uint32_t kBootColours[6] = {0x1C1C21, 0xF4F4F4, 0xF26A1B, 0x1C1C21, 0x2FB7E8, 0xE8E23A};
const uint8_t kNorthAfrica[12] = {1, 2, 1, 2, 3, 1, 2, 0, 2, 2, 0, 2};

}  // namespace

// --- Setting up ------------------------------------------------------------------

Renderer::Target Renderer::make_target(int w, int h, bool depth) {
  Target t;
  t.w = w;
  t.h = h;
  glGenTextures(1, &t.texture);
  glBindTexture(GL_TEXTURE_2D, t.texture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glGenFramebuffers(1, &t.fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.texture, 0);
  if (depth) {
    GLuint rb = 0;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
  }
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) t.fbo = 0;
  return t;
}

bool Renderer::start(std::string& error) {
  if (!start_gl(error)) return false;
  const char* env = std::getenv("ZEROELEVEN_SMOOTH");  // 0 or 1 decides, for screenshots and slow machines
  smooth_ = env && *env ? *env == '1' : !software_gl();
  small_ = make_target(kScreenW, kScreenH, true);
  if (smooth_) big_ = make_target(kScreenW * 2, kScreenH * 2, true);
  if (!small_.fbo || (smooth_ && !big_.fbo)) {
    error = "the 3D chip refused the picture format";
    return false;
  }
  figure_ = make_program(kFigureVs, kColourFs);
  world_ = make_program(kWorldVs, kWorldFs);
  solid_ = make_program(kSolidVs, kSolidFs);
  flat_ = make_program(kFlatVs, kFlatFs);
  copy_ = make_program(kCopyVs, kCopyFs);
  fm_ = glGetUniformLocation(figure_, "m");
  fa_ = glGetUniformLocation(figure_, "pa");
  fb_ = glGetUniformLocation(figure_, "pb");
  fc_ = glGetUniformLocation(figure_, "pc");
  fs_ = glGetUniformLocation(figure_, "shadow");
  fl_ = glGetUniformLocation(figure_, "light");
  wm_ = glGetUniformLocation(world_, "m");
  wt_ = glGetUniformLocation(world_, "light");
  wo_ = glGetUniformLocation(world_, "shift");
  sm_ = glGetUniformLocation(solid_, "m");
  fv_ = glGetUniformLocation(flat_, "view");
  const auto load = [](BodyProgram& p, const char* vertex, const char* fragment) {
    p.id = make_program(vertex, fragment);
    const auto at = [&p](const char* name) { return glGetUniformLocation(p.id, name); };
    p.matrix = at("m"), p.bones = at("bone"), p.paint = at("paint"), p.light = at("light"), p.eye = at("eye"), p.fine = at("fine");
  };
  load(body_far_, kBodyVs, kBodyFs), load(body_close_, kCloseVs, kCloseFs);
  digit_texture();  // now, not in the middle of a match
  figure_mesh();
  body_mesh();
  world_mesh();
  const float tri[] = {-1, -1, 0, 1, 3, -1, 0, 1, -1, 3, 0, 1};
  glGenBuffers(1, &copy_vbo_);
  glBindBuffer(GL_ARRAY_BUFFER, copy_vbo_);
  glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
  glGenBuffers(1, &flat_vbo_);

  const std::vector<uint8_t> letters = unpack(kAtlas, kAtlasBytes, kAtlasW, kAtlasH);
  crowd_ = upload(crowd_picture());
  boards_ = upload(board_picture(letters, 1));
  white_ = upload(Image(1, 1));
  glGenTextures(1, &atlas_);
  glBindTexture(GL_TEXTURE_2D, atlas_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, kAtlasW, kAtlasH, 0, GL_ALPHA, GL_UNSIGNED_BYTE, letters.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

  glBindFramebuffer(GL_FRAMEBUFFER, small_.fbo);
  GLint format = 0, type = 0;
  glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, &format);
  glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_TYPE, &type);
  direct_ = format == GL_RGB && type == GL_UNSIGNED_SHORT_5_6_5;
  glPixelStorei(GL_PACK_ALIGNMENT, 2);
  pixels_.resize(static_cast<size_t>(kScreenW) * kScreenH);
  if (!direct_) wide_.resize(pixels_.size() * 4);
  if (const GLenum e = glGetError()) {
    error = "OpenGL error " + std::to_string(e);
    return false;
  }
  return true;
}

// What only a larger picture needs; made when the first monitor is connected.
void Renderer::sharp_textures() {
  letters_ = make_program(kFlatVs, kSharpFs);
  lv_ = glGetUniformLocation(letters_, "view");
  const std::vector<uint8_t> letters = unpack(kSharp, kSharpBytes, kSharpW, kSharpH);
  sharp_boards_ = upload(board_picture(letters, 4));
  glGenTextures(1, &sharp_);
  glBindTexture(GL_TEXTURE_2D, sharp_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, kSharpW, kSharpH, 0, GL_ALPHA, GL_UNSIGNED_BYTE, letters.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void Renderer::output(GLuint fbo, int w, int h) {
  out_ = {fbo, 0, w, h};
  wide_view_ = kScreenW, high_view_ = kScreenH;
  if (!fbo) return;
  if (!sharp_) sharp_textures();
  const float scale = std::min(static_cast<float>(w) / kScreenW, static_cast<float>(h) / kScreenH);
  wide_view_ = static_cast<float>(w) / scale, high_view_ = static_cast<float>(h) / scale;
}

void Renderer::figure_mesh() {
  constexpr int kSeg = 8, kRings = 6;  // three rings around each end of the capsule
  std::vector<float> v;
  std::vector<uint16_t> idx;
  const float lat[kRings] = {-90, -45, 0, 0, 45, 90};
  for (int part = 0; part < kParts; ++part) {
    const int base = static_cast<int>(v.size() / 5);
    for (int r = 0; r < kRings; ++r)
      for (int s = 0; s < kSeg; ++s) {
        const float la = lat[r] * kPi / 180, lo = 2 * kPi * static_cast<float>(s) / kSeg;
        for (float f : {std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la), r < 3 ? 0.f : 1.f, static_cast<float>(part)})
          v.push_back(f);
      }
    for (int r = 0; r + 1 < kRings; ++r)
      for (int s = 0; s < kSeg; ++s) {
        const int a = base + r * kSeg + s, b = base + r * kSeg + (s + 1) % kSeg;
        for (int k : {a, b, a + kSeg, b, b + kSeg, a + kSeg}) idx.push_back(static_cast<uint16_t>(k));
      }
    per_part_ = kSeg * (kRings - 1) * 6;
  }
  glGenBuffers(1, &figure_vbo_);
  glBindBuffer(GL_ARRAY_BUFFER, figure_vbo_);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * 4), v.data(), GL_STATIC_DRAW);
  glGenBuffers(1, &figure_ibo_);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, figure_ibo_);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
}

void Renderer::world_mesh() {
  std::vector<Vertex> v;
  auto quad = [&v](V3 a, V3 b, V3 c, V3 d, float u, float w) {
    const Vertex q[4] = {{{a.x, a.y, a.z, 1}, {0, 0}}, {{b.x, b.y, b.z, 1}, {u, 0}}, {{c.x, c.y, c.z, 1}, {u, w}}, {{d.x, d.y, d.z, 1}, {0, w}}};
    for (int i : {0, 1, 2, 0, 2, 3}) v.push_back(q[i]);
  };
  quad({-kGroundX, -kGroundY, 0}, {kGroundX, -kGroundY, 0}, {kGroundX, kGroundY, 0}, {-kGroundX, kGroundY, 0}, 2, 2);
  for (Vertex& p : v) p.q[0] -= 1, p.q[1] -= 1;  // from the middle, mirrored on both sides
  // The boards, then the four sides of the bowl, each with two tiers and a wall between them. The side of the camera is
  // the last one and only drawn when the camera is on the pitch.
  const float bx = kHalfX + 5.2f, by = kHalfY + 2.8f;
  quad({-bx, by, 0}, {bx, by, 0}, {bx, by, 1.1f}, {-bx, by, 1.1f}, 5, 1);
  quad({bx, by, 0}, {bx, -by, 0}, {bx, -by, 1.1f}, {bx, by, 1.1f}, 3, 1);
  quad({-bx, -by, 0}, {-bx, by, 0}, {-bx, by, 1.1f}, {-bx, -by, 1.1f}, 3, 1);
  seats_ = static_cast<int>(v.size());
  const float x0 = kHalfX + 7, y0 = kHalfY + 4;
  const V3 corners[4][2] = {{{-1, 1, 0}, {1, 1, 0}}, {{1, 1, 0}, {1, -1, 0}}, {{-1, -1, 0}, {-1, 1, 0}}, {{1, -1, 0}, {-1, -1, 0}}};
  for (int side = 0; side < 4; ++side) {
    seat_first_[side] = static_cast<int>(v.size());
    const auto at = [&](int end, float back, float z) {
      const V3 c = corners[side][end];
      return V3{c.x * (x0 + back), c.y * (y0 + back), z};
    };
    const float u = side == 0 || side == 3 ? 2.6f : 1.7f;
    const auto tier = [&](float back0, float z0, float back1, float z1, float w) { quad(at(0, back0, z0), at(1, back0, z0), at(1, back1, z1), at(0, back1, z1), u, w); };
    tier(0, .6f, 10, 7, .95f);
    tier(9, 10, 20, 20, 1.25f);
    seat_count_[side] = static_cast<int>(v.size()) - seat_first_[side];
  }
  fixed_ = static_cast<int>(v.size());
  auto line = [&v](V3 a, V3 b) {
    v.push_back({{a.x, a.y, a.z, 1}, {0, 0}});
    v.push_back({{b.x, b.y, b.z, 1}, {0, 0}});
  };
  for (float s : {-1.f, 1.f}) {
    const float g = s * kHalfX, d = s * kGoalDeep, top = s * 1.0f;
    for (int i = 0; i <= 12; ++i) {
      const float yy = -kGoalY + kGoalY / 6 * static_cast<float>(i);
      line({g + d, yy, 0}, {g + top, yy, kGoalZ});
      line({g, yy, kGoalZ}, {g + top, yy, kGoalZ});
    }
    for (int i = 0; i <= 7; ++i) {
      const float k = static_cast<float>(i) / 7, z = kGoalZ * k, dx = d + (top - d) * k;
      line({g + dx, -kGoalY, z}, {g + dx, kGoalY, z});
      line({g, -kGoalY, z}, {g + dx, -kGoalY, z});
      line({g, kGoalY, z}, {g + dx, kGoalY, z});
    }
  }
  net_count_ = static_cast<int>(v.size()) - fixed_;
  glGenBuffers(1, &world_vbo_);
  glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(Vertex)), v.data(), GL_STATIC_DRAW);
}

// --- Players ---------------------------------------------------------------------

void Renderer::body_mesh() {
  const Body body = make_body();
  body_face_ = body.face;
  for (int far = 0; far < 2; ++far) body_figure_[far] = body.figure[far], std::copy(body.hair[far], body.hair[far] + kHairStyles, body_hair_[far]);
  glGenBuffers(1, &body_vbo_);
  glBindBuffer(GL_ARRAY_BUFFER, body_vbo_);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(body.vertices.size() * sizeof(BodyVertex)), body.vertices.data(), GL_STATIC_DRAW);
  glGenBuffers(1, &body_ibo_);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, body_ibo_);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(body.indices.size() * 2), body.indices.data(), GL_STATIC_DRAW);
}

void Renderer::draw_players(const Match& m, const Look& look, V3 light, float time, uint32_t show) {
  const BodyProgram* used = nullptr;
  const auto use = [&](const BodyProgram& p) {
    if (used == &p) return;
    used = &p;
    glUseProgram(p.id);
    glUniformMatrix4fv(p.matrix, 1, GL_FALSE, matrix_);
    glUniform3f(p.light, light.x, light.y, light.z);
    glUniform3f(p.eye, eye_.x, eye_.y, eye_.z);
  };
  glBindBuffer(GL_ARRAY_BUFFER, body_vbo_);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, body_ibo_);
  const int sizes[4] = {3, 3, 3, 2}, starts[4] = {0, 24, 12, 36};
  for (GLuint i = 0; i < 4; ++i) {
    glEnableVertexAttribArray(i);
    glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(BodyVertex), reinterpret_cast<void*>(static_cast<intptr_t>(starts[i])));
  }
  glEnable(GL_CULL_FACE);  // the far side of a body is never seen
  glFrontFace(out_.fbo ? GL_CW : GL_CCW);  // the picture for a monitor is drawn upside down
  const auto draw = [](Range r) { glDrawElements(GL_TRIANGLES, r.count, GL_UNSIGNED_SHORT, reinterpret_cast<void*>(static_cast<intptr_t>(r.first * 2))); };
  for (int i = 0; i < kPlayers; ++i) {
    if (!(show >> i & 1)) continue;
    // Half of them are usually outside the picture.
    float px = 0, py = 0;
    const V2 at = m.pl[i].p;
    if (!project({at.x, at.y, 1.2f}, px, py) || std::fabs(px - kScreenW / 2.f) > wide_view_ / 2 + 30 || std::fabs(py - kScreenH / 2.f) > high_view_ / 2 + 40) continue;
    const int side = side_of(i), number = look.who[i], team = look.team[side];
    const bool keeper = is_keeper(i);
    const Kit& kit = keeper ? look.keepers[side] : look.kits[side];
    const uint8_t* looks = team == 0 || team == 2 || team == 3 ? kNorthAfrica : kLooks[kTeams[team].group];
    const uint32_t skin = kSkins[looks[number % 6]], hair = kHairs[looks[6 + (number + number / 6) % 6]];
    const int style = (team * 5 + number * 3 + number / 2) % kHairStyles;
    uint32_t colours[kMaterials];
    colours[kShirt] = kit.shirt, colours[kShorts] = kit.shorts, colours[kSocks] = kit.socks;
    colours[kTrim] = kit.shorts == kit.shirt ? kit.socks : kit.shorts;
    colours[kSkin] = skin, colours[kHair] = hair, colours[kDark] = 0x18120F;
    colours[kForearm] = keeper ? kit.shirt : skin;  // long sleeves and gloves
    colours[kHands] = keeper ? 0xF2F2E6 : skin;
    colours[kBoots] = kBootColours[(team + number * 5) % 6];
    float paint[kMaterials * 4];
    for (int k = 0; k < kMaterials; ++k)
      for (int c = 0; c < 4; ++c) paint[k * 4 + c] = c == 3 ? 1.f : static_cast<float>(colours[k] >> (16 - 8 * c) & 255) / 255;
    Bones bones = pose(m.pl[i], i, time);
    for (int k = 0; k < kBones * 3; ++k) {
      float* row = bones.rows + k * 4;
      for (int c = 0; c < 4; ++c) row[c] *= look.size;
      row[3] += k % 3 == 0 ? at.x * (1 - look.size) : k % 3 == 1 ? at.y * (1 - look.size) : 0;
    }
    const float tall = pixels_per_metre(at);
    if (tall * look.size > 18) shirt_number(bones, kTeams[team].squad[number].number, kit, light, tall * look.size > 60);
    const bool far = tall * look.size < kClose;
    const BodyProgram& p = far ? body_far_ : body_close_;
    use(p);
    if (!far) glUniform1f(p.fine, std::clamp((tall - 40) / 60, 0.f, 1.f));
    glUniform4fv(p.bones, kBones * 3, bones.rows);
    glUniform4fv(p.paint, kMaterials, paint);
    draw(body_figure_[far]);
    draw(body_hair_[far][style]);
    if (!far) draw(body_face_);
    shade(at, look.size);
  }
  glDisable(GL_CULL_FACE);
  glDisableVertexAttribArray(2);
  glDisableVertexAttribArray(3);
  draw_prints();
}

float Renderer::pixels_per_metre(V2 at) const {
  const float* m = matrix_;
  const float depth = m[3] * at.x + m[7] * at.y + m[11] * 1.2f + m[15];
  const float across = std::sqrt(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]);
  return depth < 1 ? 0 : across / depth * static_cast<float>(out_.fbo ? out_.w : smooth_ ? big_.w : small_.w) / 2;
}

// Laid on the shirt a little above the skin: large on the back, small on the chest when it is close enough.
void Renderer::shirt_number(const Bones& bones, int number, const Kit& kit, V3 light, bool chest) {
  const float* rows = bones.rows + kChest * 12;
  const auto place = [rows](V3 p, float w) {
    return V3{rows[0] * p.x + rows[1] * p.y + rows[2] * p.z + rows[3] * w, rows[4] * p.x + rows[5] * p.y + rows[6] * p.z + rows[7] * w,
              rows[8] * p.x + rows[9] * p.y + rows[10] * p.z + rows[11] * w};
  };
  // The colour of the shorts if it stands out, else white or black
  const auto bright = [](uint32_t c) { return static_cast<float>((c >> 16) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 2550; };
  const uint32_t ink = std::fabs(bright(kit.shorts) - bright(kit.shirt)) > .45f ? kit.shorts : bright(kit.shirt) > .55f ? 0x15161C : 0xFFFFFF;
  const int digits[2] = {number / 10, number % 10}, count = number > 9 ? 2 : 1;
  for (int back = 1; back >= (chest ? 0 : 1); --back) {
    const float to = back ? -1.f : 1.f;
    if (const V3 out = place({to, 0, 0}, 0); dot(out, eye_) < .05f) continue;  // turned away
    const float wide = back ? .15f : .062f, high = back ? .29f : .12f, top = back ? 1.755f : 1.68f;
    constexpr int kAcross = 3, kDown = 2;
    const auto corner = [&](int digit, int x, int z) {
      const float u = static_cast<float>(x) / kAcross, v = static_cast<float>(z) / kDown;
      const float y = to * (static_cast<float>(count) * -.5f + static_cast<float>(digit) + u) * wide, up = top - high * v;
      // The shape of the shirt in body.cpp between waist and shoulders
      const float k = std::clamp((up - 1.44f) / .14f, 0.f, 1.f), l = std::clamp((up - 1.7f) / .1f, 0.f, 1.f);
      const float deep = .16f + .018f * k - .03f * l, half = .215f + .035f * k + .02f * l, middle = .01f + .003f * k - .01f * l;
      const float x_at = middle + to * (deep * std::sqrt(std::max(0.f, 1 - y * y / (half * half))) + .004f);
      const V3 p = place({x_at, y, up}, 1), n = norm(place({to * std::sqrt(std::max(0.f, 1 - y * y / (half * half))) , y / half * .7f, 0}, 0));
      const float sun = std::max(dot(n, {-.448f, -.366f, .815f}), 0.f), glow = .42f + .1f * n.z + .67f * sun;
      const auto lit = [&](int shift, float by) { return static_cast<uint8_t>(std::min(255.f, static_cast<float>(ink >> shift & 255) * by * glow)); };
      return Print{p.x, p.y, p.z, (static_cast<float>(digits[digit + 2 - count]) + u) / 10, v, {lit(16, light.x), lit(8, light.y), lit(0, light.z), 255}};
    };
    for (int d = 0; d < count; ++d)
      for (int x = 0; x < kAcross; ++x)
        for (int z = 0; z < kDown; ++z)
          for (const auto& [i, j] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}) prints_.push_back(corner(d, x + i, z + j));
  }
}

void Renderer::draw_prints() {
  if (prints_.empty()) return;
  glUseProgram(print_);
  glUniformMatrix4fv(pm_, 1, GL_FALSE, matrix_);
  glBindTexture(GL_TEXTURE_2D, digits_);
  glBindBuffer(GL_ARRAY_BUFFER, flat_vbo_);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(prints_.size() * sizeof(Print)), prints_.data(), GL_STREAM_DRAW);
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Print), nullptr);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Print), reinterpret_cast<void*>(12));
  glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Print), reinterpret_cast<void*>(20));
  glEnable(GL_BLEND);
  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(-1, -4);
  glDepthMask(GL_FALSE);
  glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(prints_.size()));
  glDepthMask(GL_TRUE);
  glDisable(GL_POLYGON_OFFSET_FILL);
  glDisable(GL_BLEND);
  glDisableVertexAttribArray(2);
  prints_.clear();
}

// The ten digits side by side, small enough to need little memory, with smaller copies for players far away.
void Renderer::digit_texture() {
  constexpr int kW = 512, kH = 64;
  const std::vector<uint8_t> letters = unpack(kSharp, kSharpBytes, kSharpW, kSharpH);
  std::vector<uint8_t> px(kW * kH);
  for (int d = 0; d < 10; ++d) {
    const Glyph& g = sharp(2, static_cast<char>('0' + d));
    const int x0 = kW * d / 10, x1 = kW * (d + 1) / 10;
    for (int y = 0; y < kH; ++y)
      for (int x = x0; x < x1; ++x) {
        // Every digit fills its cell except for a margin, seen through 4 x 4 points for each pixel
        int inside = 0;
        for (int k = 0; k < 16; ++k) {
          const float u = (static_cast<float>(x - x0) + (static_cast<float>(k % 4) + .5f) / 4) / static_cast<float>(x1 - x0) * 1.16f - .08f;
          const float v = (static_cast<float>(y) + (static_cast<float>(k / 4) + .5f) / 4) / kH * 1.08f - .04f;
          if (u < 0 || v < 0 || u >= 1 || v >= 1) continue;
          const int sx = g.u + static_cast<int>(u * static_cast<float>(g.w)), sy = g.v + static_cast<int>(v * static_cast<float>(g.h));
          inside += letters[static_cast<size_t>(sy * kSharpW + sx)] > 112;
        }
        px[static_cast<size_t>(y * kW + x)] = static_cast<uint8_t>(inside * 255 / 16);
      }
  }
  print_ = make_program(kPrintVs, kFlatFs);
  pm_ = glGetUniformLocation(print_, "m");
  glGenTextures(1, &digits_);
  glBindTexture(GL_TEXTURE_2D, digits_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, kW, kH, 0, GL_ALPHA, GL_UNSIGNED_BYTE, px.data());
  glGenerateMipmap(GL_TEXTURE_2D);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

void Renderer::draw_figure(const Part* parts, int n, bool shadow) {
  float a[kParts * 4], b[kParts * 4], c[kParts * 4];
  for (int i = 0; i < n; ++i) {
    const Part& p = parts[i];
    const float pa[4] = {p.a.x, p.a.y, p.a.z, p.ra}, pb[4] = {p.b.x, p.b.y, p.b.z, p.rb};
    const float pc[4] = {static_cast<float>(p.colour >> 16 & 255) / 255, static_cast<float>(p.colour >> 8 & 255) / 255,
                         static_cast<float>(p.colour & 255) / 255, 1};
    std::memcpy(a + i * 4, pa, 16);
    std::memcpy(b + i * 4, pb, 16);
    std::memcpy(c + i * 4, pc, 16);
  }
  glUniform4fv(fa_, n, a);
  glUniform4fv(fb_, n, b);
  glUniform4fv(fc_, n, c);
  if (shadow) {
    // All shadow points share one height, so GL_LESS darkens every pixel only once per figure.
    glEnable(GL_BLEND);
    glUniform1f(fs_, 1);
    glDrawElements(GL_TRIANGLES, n * per_part_, GL_UNSIGNED_SHORT, nullptr);
    glDisable(GL_BLEND);
    glUniform1f(fs_, 0);
  }
  glDrawElements(GL_TRIANGLES, n * per_part_, GL_UNSIGNED_SHORT, nullptr);
}

void Renderer::draw_ball(const Match& m) {
  constexpr float kBallR = ze::kBallR * .72f;  // drawn smaller than it plays
  const V3 at{m.ball.x, m.ball.y, m.ball.z - ze::kBallR + kBallR}, moved = at - last_ball_;
  const float way = std::hypot(moved.x, moved.y);
  last_ball_ = at;
  if (way > 1e-4f && way < 3) {  // roll around the axis across the way it moves
    // Really it turns so fast that the spots would seem to stand still or run backwards from one picture to the next.
    const float real = way / kBallR, angle = real / (1 + real / .4f), c = std::cos(angle), s = std::sin(angle), x = -moved.y / way, y = moved.x / way;
    const float r[9] = {c + x * x * (1 - c), x * y * (1 - c), y * s, x * y * (1 - c), c + y * y * (1 - c), -x * s, -y * s, x * s, c};
    float next[9];
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) next[i * 3 + j] = r[i * 3] * spin_[j] + r[i * 3 + 1] * spin_[3 + j] + r[i * 3 + 2] * spin_[6 + j];
    std::memcpy(spin_, next, sizeof spin_);
  }
  Part parts[13] = {{at, at, kBallR, kBallR, 0xFFFFFF}};
  int n = 1;
  constexpr float p = .5257f, q = .8507f;  // corners of an icosahedron
  for (int axis = 0; axis < 3; ++axis)
    for (int k = 0; k < 4; ++k) {
      float d[3];
      d[axis] = 0, d[(axis + 1) % 3] = k & 1 ? p : -p, d[(axis + 2) % 3] = k & 2 ? q : -q;
      const V3 o{spin_[0] * d[0] + spin_[1] * d[1] + spin_[2] * d[2], spin_[3] * d[0] + spin_[4] * d[1] + spin_[5] * d[2],
                 spin_[6] * d[0] + spin_[7] * d[1] + spin_[8] * d[2]};
      const V3 spot = at + o * (kBallR * .72f);
      parts[n++] = {spot, spot, kBallR * .37f, kBallR * .37f, 0x202028};
    }
  draw_figure(parts, n, true);
}

// A fading ribbon behind a shot.
void Renderer::ribbon(const Match& m) {
  const V3 at{m.ball.x, m.ball.y, m.ball.z};
  const bool fast = m.ball.shot && m.ball.owner < 0 && m.ball.vx * m.ball.vx + m.ball.vy * m.ball.vy > 80;
  if (!trail_.empty() && (trail_.size() > 14 || !fast)) trail_.erase(trail_.begin());
  if (fast) trail_.push_back(at);
  for (size_t i = 0; i + 1 < trail_.size(); ++i) {
    const V3 a = trail_[i], b = trail_[i + 1], along = b - a;
    if (dot(along, along) < 1e-4f || dot(along, along) > 9) continue;
    const V3 across = norm(cross(along, {0, .87f, -.48f}));
    const float ka = static_cast<float>(i) / static_cast<float>(trail_.size()), kb = static_cast<float>(i + 1) / static_cast<float>(trail_.size());
    const V3 p[4] = {a - across * (.24f * ka), a + across * (.24f * ka), b + across * (.24f * kb), b - across * (.24f * kb)};
    const Color ca = rgb(0xFFFFFF, static_cast<int>(120 * ka)), cb = rgb(0xFFFFFF, static_cast<int>(120 * kb));
    for (int k : {0, 1, 2, 0, 2, 3}) solids_.push_back({p[k].x, p[k].y, p[k].z, k < 2 ? ca : cb});
  }
}

void Renderer::ring(const Player& p, Color c) {
  constexpr int kSteps = 20;
  auto at = [&p](int i, float r) {
    const float a = 2 * kPi * static_cast<float>(i) / kSteps;
    return V3{p.p.x + r * std::cos(a), p.p.y + r * std::sin(a), .04f};
  };
  for (int i = 0; i < kSteps; ++i) {
    const V3 q[4] = {at(i, .62f), at(i, .8f), at(i + 1, .8f), at(i + 1, .62f)};
    for (int k : {0, 1, 2, 0, 2, 3}) solids_.push_back({q[k].x, q[k].y, q[k].z, c});
  }
}

// A soft dark spot under a player, so that he stands on the grass. His real shadow would cost as much as another player.
void Renderer::shade(V2 at, float size) {
  constexpr int kSteps = 10;
  const Color dark = rgb(0x000C00, 120), clear = rgb(0x000C00, 0);
  const float x = at.x + .12f * size, y = at.y + .1f * size;  // a little away from the sun
  const auto edge = [&](int i) {
    const float a = 2 * kPi * static_cast<float>(i) / kSteps;
    return Solid{x + .75f * size * std::cos(a), y + .55f * size * std::sin(a), .02f, clear};
  };
  for (int i = 0; i < kSteps; ++i) solids_.push_back({x, y, .02f, dark}), solids_.push_back(edge(i)), solids_.push_back(edge(i + 1));
}

void Renderer::draw_solids() {
  if (solids_.empty()) return;
  glUseProgram(solid_);
  glUniformMatrix4fv(sm_, 1, GL_FALSE, matrix_);
  glBindBuffer(GL_ARRAY_BUFFER, flat_vbo_);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solids_.size() * sizeof(Solid)), solids_.data(), GL_STREAM_DRAW);
  glDisableVertexAttribArray(1);
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Solid), nullptr);
  glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Solid), reinterpret_cast<void*>(12));
  glEnable(GL_BLEND);
  glDepthMask(GL_FALSE);
  glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(solids_.size()));
  glDepthMask(GL_TRUE);
  glDisable(GL_BLEND);
  glDisableVertexAttribArray(2);
  glEnableVertexAttribArray(1);
  solids_.clear();
}

const char* stadium_name(int stadium) { return kGrounds[stadium].name; }

void Renderer::world(const Match& m, const Look& look, const Camera& camera, float time, float cheer, uint32_t show) {
  const Target& target = out_.fbo ? out_ : smooth_ ? big_ : small_;
  view(camera, wide_view_, high_view_, out_.fbo != 0, matrix_);
  eye_ = norm(camera.eye - camera.at);
  V3 light{1, 1, 1}, seats{1, 1, 1}, sky{.47f, .7f, .92f};
  if (dark(look.weather)) light = {.82f, .88f, 1.04f}, seats = {.42f, .44f, .62f}, sky = {.03f, .04f, .11f};
  if (look.weather == Weather::Rain) light = {.74f, .8f, .86f}, seats = {.6f, .64f, .72f}, sky = {.4f, .45f, .52f};
  if (look.weather == Weather::WetNight) light = {.7f, .77f, .94f};
  const Stadium& ground = kGrounds[look.stadium];
  seats = {seats.x * ground.seats.x, seats.y * ground.seats.y, seats.z * ground.seats.z};
  if (pattern_ != ground.pattern) {
    if (ground_) glDeleteTextures(1, &ground_);
    ground_ = pitch_texture(pattern_ = ground.pattern);
  }

  glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
  glViewport(0, 0, target.w, target.h);
  glClearColor(sky.x, sky.y, sky.z, 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  // From the front to the back: what is hidden costs the chip nearly nothing then.
  draw_players(m, look, light, time, show);
  glUseProgram(world_);
  glUniformMatrix4fv(wm_, 1, GL_FALSE, matrix_);
  glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
  glEnableVertexAttribArray(0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(16));
  glUniform2f(wo_, 0, 0);
  glUniform4f(wt_, light.x, light.y, light.z, 1);
  glBindTexture(GL_TEXTURE_2D, out_.fbo ? sharp_boards_ : boards_);
  glDrawArrays(GL_TRIANGLES, kGround, seats_ - kGround);
  glBindTexture(GL_TEXTURE_2D, crowd_);
  glUniform4f(wt_, seats.x, seats.y, seats.z, 1);
  for (int stand = 0; stand < (camera.eye.y > -kHalfY - 2 ? 4 : 3); ++stand) {  // the stands jump one after the other
    if (!(ground.stands >> stand & 1)) continue;
    glUniform2f(wo_, 0, -.016f * cheer * std::fabs(std::sin(time * 8 + static_cast<float>(stand) * 1.1f)));
    glDrawArrays(GL_TRIANGLES, seat_first_[stand], seat_count_[stand]);
  }
  glUniform2f(wo_, 0, 0);
  glUniform4f(wt_, light.x, light.y, light.z, 1);
  glBindTexture(GL_TEXTURE_2D, ground_);
  glDrawArrays(GL_TRIANGLES, 0, kGround);

  glUseProgram(figure_);
  glUniformMatrix4fv(fm_, 1, GL_FALSE, matrix_);
  glUniform3f(fl_, light.x, light.y, light.z);
  glUniform1f(fs_, 0);
  glBindBuffer(GL_ARRAY_BUFFER, figure_vbo_);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, figure_ibo_);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 20, nullptr);
  glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 20, reinterpret_cast<void*>(16));
  draw_ball(m);
  for (float s : {-1.f, 1.f}) {
    const float x = s * kHalfX;
    const Part posts[7] = {{{x, -kGoalY, 0}, {x, -kGoalY, kGoalZ}, .11f, .11f, 0xFAFAFA},
                           {{x, kGoalY, 0}, {x, kGoalY, kGoalZ}, .11f, .11f, 0xFAFAFA},
                           {{x, -kGoalY, kGoalZ}, {x, kGoalY, kGoalZ}, .11f, .11f, 0xFAFAFA},
                           {{x, -kHalfY, 0}, {x, -kHalfY, 1.3f}, .05f, .05f, 0xFAFAFA},
                           {{x, kHalfY, 0}, {x, kHalfY, 1.3f}, .05f, .05f, 0xFAFAFA},
                           {{x + .1f, -kHalfY, 1.25f}, {x + .4f, -kHalfY, 1.2f}, .13f, .06f, 0xE83C46},
                           {{x + .1f, kHalfY, 1.25f}, {x + .4f, kHalfY, 1.2f}, .13f, .06f, 0xE83C46}};
    draw_figure(posts, 7, true);
  }

  // The nets come late so that the ball and the players show through them.
  glUseProgram(world_);
  glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(16));
  glUniform2f(wo_, 0, 0);
  glUniform4f(wt_, light.x, light.y, light.z, .5f);
  glBindTexture(GL_TEXTURE_2D, white_);
  glEnable(GL_BLEND);
  glDepthMask(GL_FALSE);
  glLineWidth(out_.fbo ? static_cast<float>(out_.h) / 340 : 1);
  glDrawArrays(GL_LINES, fixed_, net_count_);
  glDepthMask(GL_TRUE);
  glDisable(GL_BLEND);

  for (int s = 0; s < 2; ++s)
    if (!m.cpu[s] && (show >> m.sel[s] & 1)) ring(m.pl[m.sel[s]], rgb(s == look.me ? 0xFFD84A : 0x7CC8FF, 200));
  ribbon(m);
  draw_solids();
  drawn_ = true;
}

bool Renderer::project(V3 p, float& x, float& y) const {
  const float* m = matrix_;
  const float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
  if (w < 1) return false;
  x = kScreenW / 2.f + (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) / w * wide_view_ / 2;
  y = kScreenH / 2.f + (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) / w * high_view_ / (out_.fbo ? 2 : -2);
  return true;
}

// --- Flat drawing ----------------------------------------------------------------

void Renderer::quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c, Color right) {
  const Flat q[4] = {{x0, y0, u0, v0, c}, {x1, y0, u1, v0, right}, {x1, y1, u1, v1, right}, {x0, y1, u0, v1, c}};
  for (int i : {0, 1, 2, 0, 2, 3}) flats_.push_back(q[i]);
}

constexpr float kSolidU = (kAtlasW - 2.f) / kAtlasW, kSolidV = (kAtlasH - 2.f) / kAtlasH;
static_assert(kSharpW == kAtlasW && (kSharpH - kSharpH / 64 + 1.f) / kSharpH <= kSolidV);  // solid in both textures

void Renderer::rect(float x, float y, float w, float h, Color c) { fade(x, y, w, h, c, c); }

void Renderer::fade(float x, float y, float w, float h, Color left, Color right) {
  // What reaches an edge of the LCD reaches the edge of every picture.
  const float more_x = (wide_view_ - kScreenW) / 2, more_y = (high_view_ - kScreenH) / 2;
  float x1 = x + w, y1 = y + h;
  if (x1 >= kScreenW) x1 += more_x;
  if (y1 >= kScreenH) y1 += more_y;
  if (x <= 0) x -= more_x;
  if (y <= 0) y -= more_y;
  quad(x, y, x1, y1, kSolidU, kSolidV, kSolidU, kSolidV, left, right);
}

void Renderer::triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
  flats_.push_back({x0, y0, kSolidU, kSolidV, c});
  flats_.push_back({x1, y1, kSolidU, kSolidV, c});
  flats_.push_back({x2, y2, kSolidU, kSolidV, c});
}

float Renderer::width(int size, const std::string& s) {
  float w = 0;
  for (char c : s) w += static_cast<float>(glyph(size, c).advance) / 16;
  return w;
}

std::string Renderer::fit(std::string s, float room) {
  if (width(0, s) <= room) return s;
  while (s.size() > 1 && (width(0, s) + width(0, ".") > room || s.back() == ' ' || s.back() == '-')) s.pop_back();
  return s + '.';
}

void Renderer::text(int size, float x, float y, const std::string& s, Color c, Align align) {
  if (align != Align::Left) x -= width(size, s) * (align == Align::Center ? .5f : 1);
  y = std::round(y);
  for (char ch : s) {
    const Glyph& g = glyph(size, ch);
    if (out_.fbo) {
      if (const Glyph& f = sharp(size, ch); f.w) {
        const float texel = static_cast<float>(f.advance) / 4096, px = x + f.x * texel, py = y + f.y * texel;
        quad(px, py, px + f.w * texel, py + f.h * texel, static_cast<float>(f.u) / kSharpW, static_cast<float>(f.v) / kSharpH,
             static_cast<float>(f.u + f.w) / kSharpW, static_cast<float>(f.v + f.h) / kSharpH, c, c);
      }
    } else if (g.w) {
      const float px = std::round(x) + g.x, py = y + g.y;
      quad(px, py, px + g.w, py + g.h, static_cast<float>(g.u) / kAtlasW, static_cast<float>(g.v) / kAtlasH,
           static_cast<float>(g.u + g.w) / kAtlasW, static_cast<float>(g.v + g.h) / kAtlasH, c, c);
    }
    x += static_cast<float>(g.advance) / 16;
  }
}

void Renderer::shadow_text(int size, float x, float y, const std::string& s, Color c, Align align) {
  const Color dark = rgb(0x0A1020, c.a * 3 / 4);
  const float d = size == 2 ? 2 : 1;
  text(size, x + d, y + d, s, dark, align);
  text(size, x, y, s, c, align);
}

void Renderer::compose() {
  // Nobody reads the depth afterwards: without this the chip writes it back to memory for every picture.
  static const auto discard = [] {
    const auto* names = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    const bool there = names && std::strstr(names, "GL_EXT_discard_framebuffer");
    return there ? reinterpret_cast<PFNGLDISCARDFRAMEBUFFEREXTPROC>(eglGetProcAddress("glDiscardFramebufferEXT")) : nullptr;
  }();
  constexpr GLenum kDepth = GL_DEPTH_ATTACHMENT;
  if (drawn_ && discard) discard(GL_FRAMEBUFFER, 1, &kDepth);
  glDisable(GL_DEPTH_TEST);
  const Target& target = out_.fbo ? out_ : small_;
  if (drawn_ && smooth_ && !out_.fbo) {  // twice the size, averaged: four samples for every pixel
    glBindFramebuffer(GL_FRAMEBUFFER, small_.fbo);
    glViewport(0, 0, small_.w, small_.h);
    glUseProgram(copy_);
    glBindTexture(GL_TEXTURE_2D, big_.texture);
    glBindBuffer(GL_ARRAY_BUFFER, copy_vbo_);
    glEnableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  } else if (!drawn_) {
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, target.w, target.h);
    glClearColor(.05f, .08f, .16f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  if (!flats_.empty()) {
    glUseProgram(out_.fbo ? letters_ : flat_);
    glUniform4f(out_.fbo ? lv_ : fv_, kScreenW / 2.f, kScreenH / 2.f, 2 / wide_view_, (out_.fbo ? 2 : -2) / high_view_);
    glBindTexture(GL_TEXTURE_2D, out_.fbo ? sharp_ : atlas_);
    glBindBuffer(GL_ARRAY_BUFFER, flat_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(flats_.size() * sizeof(Flat)), flats_.data(), GL_STREAM_DRAW);
    for (GLuint i = 0; i < 3; ++i) glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Flat), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Flat), reinterpret_cast<void*>(8));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Flat), reinterpret_cast<void*>(16));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(flats_.size()));
    glDisable(GL_BLEND);
    glDisableVertexAttribArray(2);
    flats_.clear();
  }
  drawn_ = false;
}

const std::vector<uint16_t>& Renderer::finish() {
  compose();
  return read();
}

const std::vector<uint16_t>& Renderer::read() {
  glBindFramebuffer(GL_FRAMEBUFFER, small_.fbo);
  if (direct_) {
    glReadPixels(0, 0, kScreenW, kScreenH, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, pixels_.data());
  } else {
    glReadPixels(0, 0, kScreenW, kScreenH, GL_RGBA, GL_UNSIGNED_BYTE, wide_.data());
    for (size_t i = 0; i < pixels_.size(); ++i) {
      const uint8_t* p = &wide_[i * 4];
      pixels_[i] = static_cast<uint16_t>((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3);
    }
  }
  return pixels_;
}

}  // namespace ze
