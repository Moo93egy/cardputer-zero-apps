#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "font.h"

namespace zk {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kGroundX = 28, kGroundY = 16;  // half of the ground picture
constexpr int kParts = 17;                     // of one figure
constexpr int kGround = 6, kStands = 18, kBoardVerts = 18, kFixed = kGround + kStands + kBoardVerts;

V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 norm(V3 a) { return a * (1 / std::max(1e-5f, std::sqrt(dot(a, a)))); }
V3 mix(V3 a, V3 b, float k) { return a + (b - a) * k; }
float ease(float x) {
  x = std::clamp(x, 0.f, 1.f);
  return x * x * (3 - 2 * x);
}

// Column-major view-projection matrix.
void view(const Camera& c, float w, float h, bool flip, float* m) {
  const V3 f = norm(c.at - c.eye), r = norm(cross(f, {0, 0, 1})), u = cross(r, f);
  const float zn = 4, zf = 90, sx = 2 * c.focal / w, sy = (flip ? -2 : 2) * c.focal / h;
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

// A figure is one draw call: every part is a capsule between two points, placed by the vertex shader.
// `shadow` flattens the same figure onto the grass along the light.
const char* kFigureVs = R"(
attribute vec4 a;   // direction on the unit sphere, end (0 or 1)
attribute float b;  // part
uniform mat4 m;
uniform vec4 pa[17];
uniform vec4 pb[17];
uniform vec4 pc[17];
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
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, im.w, im.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, im.px.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glGenerateMipmap(GL_TEXTURE_2D);
  return t;
}

Image pitch_picture() {
  Image im(1024, 1024);
  constexpr float lw = .08f;
  for (int j = 0; j < im.h; ++j)
    for (int i = 0; i < im.w; ++i) {
      const float x = (static_cast<float>(i) + .5f) / 512 * kGroundX - kGroundX, y = (static_cast<float>(j) + .5f) / 512 * kGroundY - kGroundY;
      const float ax = std::fabs(x), ay = std::fabs(y), centre = std::hypot(x, y);
      const float spot = std::hypot(ax - (kHalfX - kSpot), y), box = kHalfX - kBoxX;
      const int n = (i * 7919 + j * 104729 + (i * j) % 251) % 13 - 6;
      const bool line = (std::fabs(ay - kHalfY) < lw && ax < kHalfX + lw) || (std::fabs(ax - kHalfX) < lw && ay < kHalfY + lw) ||
                        (ax < lw && ay < kHalfY) || std::fabs(centre - 3.6f) < lw || centre < .22f ||
                        (std::fabs(ax - box) < lw && ay < kBoxY) || (std::fabs(ay - kBoxY) < lw && ax > box && ax < kHalfX) ||
                        spot < .2f || (std::fabs(spot - 3.4f) < lw && ax < box) ||
                        (std::fabs(std::hypot(ax - kHalfX, ay - kHalfY) - .8f) < lw && ax < kHalfX && ay < kHalfY);
      if (line) im.set(i, j, 240, 246, 236);
      else if (ay > kHalfY + 1 || ax > kHalfX + 3.2f) im.set(i, j, 176 + n, 92 + n, 66 + n);
      else if (static_cast<int>(std::floor((x + 44) / 3.14f)) % 2) im.set(i, j, 88 + n, 172 + n, 70 + n);
      else im.set(i, j, 76 + n, 156 + n, 62 + n);
    }
  return im;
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
  constexpr Board kBoards[4] = {{0xE83C46, 0xFFFFFF, "ZEROKICK"}, {0x14285C, 0xFFFFFF, "LAB CUP"},
                                {0xFAC428, 0x1A1A24, "FAIR PLAY"}, {0x128C78, 0xFFFFFF, "320 x 170"}};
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
// Skins and hairs of the six players, by the team's group.
const uint8_t kLooks[kGroupCount][12] = {
    {3, 4, 4, 3, 4, 2, 2, 2, 2, 0, 2, 2}, {0, 1, 0, 1, 0, 1, 2, 2, 0, 2, 2, 0}, {0, 0, 4, 1, 0, 2, 1, 3, 2, 0, 4, 2},
    {1, 4, 0, 2, 3, 1, 0, 2, 3, 2, 2, 1}, {1, 2, 0, 3, 1, 4, 0, 2, 1, 2, 0, 2}, {0, 2, 3, 0, 2, 3, 3, 2, 2, 1, 0, 2},
    {0, 3, 1, 4, 0, 2, 4, 2, 0, 2, 3, 1}};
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
  const char* env = std::getenv("ZEROKICK_SMOOTH");  // 0 or 1 decides, for screenshots and slow machines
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
  figure_mesh();
  world_mesh();
  const float tri[] = {-1, -1, 0, 1, 3, -1, 0, 1, -1, 3, 0, 1};
  glGenBuffers(1, &copy_vbo_);
  glBindBuffer(GL_ARRAY_BUFFER, copy_vbo_);
  glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
  glGenBuffers(1, &flat_vbo_);

  const std::vector<uint8_t> letters = unpack(kAtlas, kAtlasBytes, kAtlasW, kAtlasH);
  ground_ = upload(pitch_picture());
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
  quad({-kGroundX, -kGroundY, 0}, {kGroundX, -kGroundY, 0}, {kGroundX, kGroundY, 0}, {-kGroundX, kGroundY, 0}, 1, 1);
  const float x = kHalfX + 6, y = kHalfY + 3, h = 9, back = 8;  // three stands
  quad({-x, y, 0}, {x, y, 0}, {x + back, y + back, h}, {-x - back, y + back, h}, 1.4f, 1);
  quad({x, y, 0}, {x, -y, 0}, {x + back, -y, h}, {x + back, y + back, h}, .8f, 1);
  quad({-x, -y, 0}, {-x, y, 0}, {-x - back, y + back, h}, {-x - back, -y, h}, .8f, 1);
  const float bx = kHalfX + 4.6f, by = kHalfY + 2.6f;  // three rows of boards
  quad({-bx, by, 0}, {bx, by, 0}, {bx, by, 1}, {-bx, by, 1}, 3, 1);
  quad({bx, by, 0}, {bx, -by, 0}, {bx, -by, 1}, {bx, by, 1}, 1.75f, 1);
  quad({-bx, -by, 0}, {-bx, by, 0}, {-bx, by, 1}, {-bx, -by, 1}, 1.75f, 1);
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
  net_count_ = static_cast<int>(v.size()) - kFixed;
  glGenBuffers(1, &world_vbo_);
  glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(Vertex)), v.data(), GL_STATIC_DRAW);
}

// --- Players ---------------------------------------------------------------------

int Renderer::pose(const Player& p, int index, const Look& look, float time, Part* parts) const {
  const int side = side_of(index), number = index % kTeam;
  const Kit& kit = is_keeper(index) ? look.keepers[side] : look.kits[side];
  const int team = look.team[side];
  const uint8_t* looks = team == 0 || team == 2 ? kNorthAfrica : kLooks[kTeams[team].group];
  const uint32_t skin = kSkins[looks[number]], hair = kHairs[looks[6 + number]];
  const uint32_t hands = is_keeper(index) ? 0xF2F2E6 : skin;

  const float speed = len(p.v), go = std::min(1.f, speed / 4.5f), wave = std::sin(p.stride), n = static_cast<float>(index);
  float pitch = .16f * go, roll = 0, lift = .05f * go * std::fabs(std::cos(p.stride)), pivot = .8f;
  // Feet: forward, height. Hands: forward, sideways, height. For the right (-1) and left (+1) side.
  float foot_f[2], foot_z[2], hand_f[2], hand_l[2], hand_z[2];
  for (int i = 0; i < 2; ++i) {
    const float g = (i ? wave : -wave) * go;
    foot_f[i] = (g > 0 ? .72f : .85f) * g + (1 - go) * (i ? .06f : -.06f);
    foot_z[i] = .17f + .3f * std::max(0.f, -g);
    hand_f[i] = .33f - .5f * g;
    hand_l[i] = .5f;
    hand_z[i] = 1.12f + .02f * std::sin(time * 2.4f + n);
  }
  auto arms = [&](float f, float l, float z, float k) {
    for (int i = 0; i < 2; ++i) hand_f[i] += (f - hand_f[i]) * k, hand_l[i] += (l - hand_l[i]) * k, hand_z[i] += (z - hand_z[i]) * k;
  };
  float nod = 0;
  switch (p.act) {
    case Act::Run:
      if (is_keeper(index)) arms(.35f, .72f, 1.2f, 1 - go);
      break;
    case Act::Kick: {
      const float k = std::clamp(p.t / .22f, 0.f, 1.f), swing = -.7f + 1.75f * ease(k * 1.6f);
      foot_f[0] = swing * (k < .8f ? 1.f : 1 - (k - .8f) * 2);
      foot_z[0] = .17f + .35f * std::fabs(swing) * std::fabs(swing);
      foot_f[1] = 0, foot_z[1] = .17f;
      hand_f[1] = .75f, hand_f[0] = -.25f;
      hand_l[0] = hand_l[1] = .7f;
      pitch = -.12f;
      break;
    }
    case Act::Slide: {
      const float down = ease(p.t / .12f) * (1 - ease((p.t - .62f) / .3f));
      pitch = -1.05f * down, lift = -.5f * down, pivot = .8f;
      foot_f[0] = foot_f[0] * (1 - down) + .95f * down, foot_z[0] = foot_z[0] * (1 - down) + .75f * down;
      foot_f[1] = foot_f[1] * (1 - down) + .3f * down, foot_z[1] = foot_z[1] * (1 - down) + .25f * down;
      arms(-.45f, .6f, 1.05f, down);
      break;
    }
    case Act::Fall: {
      const float down = ease(p.t / .25f) * (1 - ease((p.t - .8f) / .3f));
      pitch = 1.45f * down, lift = -.52f * down;
      arms(.45f, .55f, 1.95f, down);
      foot_f[0] = -.1f, foot_f[1] = .25f, foot_z[1] = .17f + .35f * down * std::fabs(std::sin(p.t * 9));
      break;
    }
    case Act::Dive: {
      const float down = ease(p.t / .18f) * (1 - ease((p.t - .95f) / .3f));
      const float towards = p.side * (std::cos(p.face) >= 0 ? 1.f : -1.f);
      roll = 1.38f * towards * down;
      lift = -.45f * down + .75f * std::sin(kPi * std::clamp(p.t / .55f, 0.f, 1.f));
      arms(.2f, .22f, 2.75f, down);
      foot_f[0] = -.15f, foot_f[1] = .2f, foot_z[1] = .17f + .3f * down;
      break;
    }
    case Act::Hold:
      arms(.52f, .24f, 1.2f, 1);
      break;
    case Act::Throw:
      arms(.12f, .2f, 2.62f, 1);
      pitch = -.08f;
      break;
    case Act::Cheer: {
      const float hop = std::fabs(std::sin(time * 5.5f + n * 1.3f));
      lift += .32f * hop * (1 - .6f * go);
      arms(.1f + .15f * std::sin(time * 9 + n), .55f, 2.55f, 1);
      nod = -.05f;
      break;
    }
    case Act::Sad:
      pitch += .22f, nod = .12f;
      arms(.2f, .3f, 1.0f, 1 - go);
      break;
  }

  const float cs = std::cos(p.face), sn = std::sin(p.face);
  const float cp = std::cos(pitch), sp = std::sin(pitch), cr = std::cos(roll), sr = std::sin(roll);
  auto w = [&](float f, float l, float z) {
    z -= pivot;
    const float f2 = f * cp + z * sp, z2 = -f * sp + z * cp;
    const float l2 = l * cr + z2 * sr, z3 = -l * sr + z2 * cr;
    return V3{p.p.x + cs * f2 - sn * l2, p.p.y + sn * f2 + cs * l2, std::max(.1f, z3 + pivot + lift)};
  };
  // Legs stay under the body when it only leans.
  const bool lying = p.act == Act::Slide || p.act == Act::Fall || p.act == Act::Dive;
  auto leg = [&](float f, float l, float z) {
    if (lying) return w(f, l, z);
    return V3{p.p.x + cs * f - sn * l, p.p.y + sn * f + cs * l, z + lift};
  };
  int count = 0;
  auto add = [&](V3 a, V3 b, float ra, float rb, uint32_t c) { parts[count++] = {a, b, ra, rb, c}; };
  add(w(0, 0, 1), w(.1f, 0, 1.42f), .33f, .37f, kit.shirt);
  add(leg(0, -.1f, .86f), leg(0, .1f, .86f), .32f, .32f, kit.shorts);
  for (int i = 0; i < 2; ++i) {
    const float s = i ? 1.f : -1.f;
    const V3 hip = leg(0, .17f * s, .82f), foot = leg(foot_f[i], .19f * s, foot_z[i]);
    const V3 knee = leg(foot_f[i] * .5f + .1f, .18f * s, .5f + .1f * std::fabs(foot_f[i]));
    add(hip, knee, .2f, .165f, kit.shorts);
    add(knee, foot, .15f, .135f, kit.socks);
    add(foot, leg(foot_f[i] + .2f, .19f * s, foot_z[i] - .02f), .155f, .135f, 0x1C1C21);
    const V3 shoulder = w(.1f, .36f * s, 1.55f), hand = w(hand_f[i], hand_l[i] * s, hand_z[i]);
    const V3 elbow = mix(shoulder, hand, .55f) + (w(-.08f, .1f * s, -.12f) - w(0, 0, 0));
    add(shoulder, elbow, .145f, .125f, kit.shirt);
    add(elbow, hand, .11f, .1f, skin);
    add(hand, hand + V3{.01f, 0, 0}, is_keeper(index) ? .155f : .125f, .125f, hands);
  }
  add(w(.16f + nod, 0, 2.05f), w(.19f + nod, 0, 2.05f), .4f, .4f, skin);
  add(w(.06f + nod, 0, 2.17f), w(.04f + nod, 0, 2.19f), .405f, .38f, hair);
  add(w(.04f, 0, 1.5f), w(.12f, 0, 1.7f), .18f, .16f, skin);
  return count;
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
  const V3 at{m.ball.x, m.ball.y, m.ball.z}, moved = at - last_ball_;
  const float way = std::hypot(moved.x, moved.y);
  last_ball_ = at;
  if (way > 1e-4f && way < 3) {  // roll around the axis across the way it moves
    const float angle = way / kBallR * .8f, c = std::cos(angle), s = std::sin(angle), x = -moved.y / way, y = moved.x / way;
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
      const V3 spot = at + o * (kBallR - .075f);
      parts[n++] = {spot, spot, .1f, .1f, 0x202028};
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

void Renderer::world(const Match& m, const Look& look, const Camera& camera, float time, float cheer, uint32_t show) {
  const Target& target = out_.fbo ? out_ : smooth_ ? big_ : small_;
  view(camera, wide_view_, high_view_, out_.fbo != 0, matrix_);
  V3 light{1, 1, 1}, seats{1, 1, 1}, sky{.47f, .7f, .92f};
  if (look.weather == Weather::Night) light = {.82f, .88f, 1.04f}, seats = {.42f, .44f, .62f}, sky = {.03f, .04f, .11f};
  if (look.weather == Weather::Rain) light = {.74f, .8f, .86f}, seats = {.6f, .64f, .72f}, sky = {.4f, .45f, .52f};

  glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
  glViewport(0, 0, target.w, target.h);
  glClearColor(sky.x, sky.y, sky.z, 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  glUseProgram(world_);
  glUniformMatrix4fv(wm_, 1, GL_FALSE, matrix_);
  glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
  glEnableVertexAttribArray(0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(16));
  glUniform2f(wo_, 0, 0);
  glUniform4f(wt_, light.x, light.y, light.z, 1);
  glBindTexture(GL_TEXTURE_2D, ground_);
  glDrawArrays(GL_TRIANGLES, 0, kGround);
  glBindTexture(GL_TEXTURE_2D, out_.fbo ? sharp_boards_ : boards_);
  glDrawArrays(GL_TRIANGLES, kGround + kStands, kBoardVerts);
  glBindTexture(GL_TEXTURE_2D, crowd_);
  glUniform4f(wt_, seats.x, seats.y, seats.z, 1);
  for (int stand = 0; stand < 3; ++stand) {  // the stands jump one after the other
    glUniform2f(wo_, 0, -.016f * cheer * std::fabs(std::sin(time * 8 + static_cast<float>(stand) * 1.1f)));
    glDrawArrays(GL_TRIANGLES, kGround + stand * 6, 6);
  }

  glUseProgram(figure_);
  glUniformMatrix4fv(fm_, 1, GL_FALSE, matrix_);
  glUniform3f(fl_, light.x, light.y, light.z);
  glUniform1f(fs_, 0);
  glBindBuffer(GL_ARRAY_BUFFER, figure_vbo_);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, figure_ibo_);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 20, nullptr);
  glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 20, reinterpret_cast<void*>(16));
  for (int i = 0; i < kPlayers; ++i) {
    if (!(show >> i & 1)) continue;
    Part parts[kParts];
    const int n = pose(m.pl[i], i, look, time, parts);
    draw_figure(parts, n, true);
  }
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
  glDrawArrays(GL_LINES, kFixed, net_count_);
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

}  // namespace zk
