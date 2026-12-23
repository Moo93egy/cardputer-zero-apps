// Graphics test for the soccer game: can the Cardputer Zero draw the match in 3D at 30 frames per second?
//
// Draws a scrolling pitch, a stadium, 12 running players with shadows and a ball on the 3D chip
// (OpenGL ES 2.0, off-screen through the render node), copies every picture to the built-in screen
// and prints how long each step takes. EGL, GLES and GBM are loaded at run time, so the binary
// starts even where they are missing and can say so.
#define EGL_EGL_PROTOTYPES 0
#define GL_GLES_PROTOTYPES 0
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kW = 320, kH = 170;
constexpr float kPi = 3.14159265f;
volatile std::sig_atomic_t g_stop = 0;

double now_ms() {
  using namespace std::chrono;
  return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

double cpu_ms() {
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
  return (u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1e3 + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e3;
}

// --- Entry points --------------------------------------------------------------

#define EGL_FUNCS(X)                                                                                    \
  X(PFNEGLGETPROCADDRESSPROC, eglGetProcAddress)                                                        \
  X(PFNEGLINITIALIZEPROC, eglInitialize)                                                                \
  X(PFNEGLBINDAPIPROC, eglBindAPI)                                                                      \
  X(PFNEGLCHOOSECONFIGPROC, eglChooseConfig)                                                            \
  X(PFNEGLCREATECONTEXTPROC, eglCreateContext)                                                          \
  X(PFNEGLMAKECURRENTPROC, eglMakeCurrent)                                                              \
  X(PFNEGLDESTROYCONTEXTPROC, eglDestroyContext)                                                        \
  X(PFNEGLTERMINATEPROC, eglTerminate)                                                                  \
  X(PFNEGLGETERRORPROC, eglGetError)

#define GL_FUNCS(X)                                                                                     \
  X(PFNGLGETSTRINGPROC, glGetString)                                                                    \
  X(PFNGLGETINTEGERVPROC, glGetIntegerv)                                                                \
  X(PFNGLGETERRORPROC, glGetError)                                                                      \
  X(PFNGLCREATESHADERPROC, glCreateShader)                                                              \
  X(PFNGLSHADERSOURCEPROC, glShaderSource)                                                              \
  X(PFNGLCOMPILESHADERPROC, glCompileShader)                                                            \
  X(PFNGLGETSHADERIVPROC, glGetShaderiv)                                                                \
  X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog)                                                      \
  X(PFNGLCREATEPROGRAMPROC, glCreateProgram)                                                            \
  X(PFNGLATTACHSHADERPROC, glAttachShader)                                                              \
  X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation)                                                  \
  X(PFNGLLINKPROGRAMPROC, glLinkProgram)                                                                \
  X(PFNGLGETPROGRAMIVPROC, glGetProgramiv)                                                              \
  X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog)                                                    \
  X(PFNGLUSEPROGRAMPROC, glUseProgram)                                                                  \
  X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation)                                                  \
  X(PFNGLUNIFORM1IPROC, glUniform1i)                                                                    \
  X(PFNGLUNIFORM1FPROC, glUniform1f)                                                                    \
  X(PFNGLUNIFORM4FVPROC, glUniform4fv)                                                                  \
  X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv)                                                      \
  X(PFNGLGENBUFFERSPROC, glGenBuffers)                                                                  \
  X(PFNGLBINDBUFFERPROC, glBindBuffer)                                                                  \
  X(PFNGLBUFFERDATAPROC, glBufferData)                                                                  \
  X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray)                                        \
  X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray)                                      \
  X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer)                                                \
  X(PFNGLGENTEXTURESPROC, glGenTextures)                                                                \
  X(PFNGLBINDTEXTUREPROC, glBindTexture)                                                                \
  X(PFNGLTEXIMAGE2DPROC, glTexImage2D)                                                                  \
  X(PFNGLTEXPARAMETERIPROC, glTexParameteri)                                                            \
  X(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap)                                                          \
  X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers)                                                        \
  X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer)                                                        \
  X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D)                                              \
  X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers)                                                      \
  X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer)                                                      \
  X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage)                                                \
  X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer)                                        \
  X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus)                                          \
  X(PFNGLVIEWPORTPROC, glViewport)                                                                      \
  X(PFNGLCLEARCOLORPROC, glClearColor)                                                                  \
  X(PFNGLCLEARPROC, glClear)                                                                            \
  X(PFNGLENABLEPROC, glEnable)                                                                          \
  X(PFNGLDISABLEPROC, glDisable)                                                                        \
  X(PFNGLBLENDFUNCPROC, glBlendFunc)                                                                    \
  X(PFNGLDEPTHFUNCPROC, glDepthFunc)                                                                    \
  X(PFNGLDRAWARRAYSPROC, glDrawArrays)                                                                  \
  X(PFNGLDRAWELEMENTSPROC, glDrawElements)                                                              \
  X(PFNGLPIXELSTOREIPROC, glPixelStorei)                                                                \
  X(PFNGLREADPIXELSPROC, glReadPixels)                                                                  \
  X(PFNGLFINISHPROC, glFinish)

#define X(type, name) type name;
EGL_FUNCS(X)
GL_FUNCS(X)
#undef X

[[noreturn]] void die(const std::string& why) {
  std::printf("\nRESULT: could not run. %s\n", why.c_str());
  std::exit(1);
}

void* open_library(const char* name) {
  void* lib = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
  if (!lib) die(std::string(dlerror()) + "\nTry: sudo apt install libegl1 libgles2 libgbm1 libgl1-mesa-dri");
  return lib;
}

EGLDisplay g_display = EGL_NO_DISPLAY;
EGLContext g_context = EGL_NO_CONTEXT;

EGLDisplay try_display(EGLenum platform, void* native) {
  auto get = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  if (!get) return EGL_NO_DISPLAY;
  EGLDisplay d = get(platform, native, nullptr);
  if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return EGL_NO_DISPLAY;
  return d;
}

void start_gl() {
  void* egl = open_library("libEGL.so.1");
  void* gles = open_library("libGLESv2.so.2");
#define X(type, name) \
  if (!(name = reinterpret_cast<type>(dlsym(egl, #name)))) die("libEGL has no " #name);
  EGL_FUNCS(X)
#undef X
#define X(type, name) \
  if (!(name = reinterpret_cast<type>(dlsym(gles, #name)))) die("libGLESv2 has no " #name);
  GL_FUNCS(X)
#undef X

  std::string tried;
  if (void* gbm = dlopen("libgbm.so.1", RTLD_NOW | RTLD_GLOBAL)) {
    using Create = void* (*)(int);
    auto create = reinterpret_cast<Create>(dlsym(gbm, "gbm_create_device"));
    for (int i = 128; create && i < 132 && g_display == EGL_NO_DISPLAY; ++i) {
      const std::string node = "/dev/dri/renderD" + std::to_string(i);
      const int fd = open(node.c_str(), O_RDWR | O_CLOEXEC);
      if (fd < 0) {
        if (errno != ENOENT) tried += node + ": " + std::strerror(errno) + ". ";
        continue;
      }
      if (void* dev = create(fd)) g_display = try_display(EGL_PLATFORM_GBM_KHR, dev);
      if (g_display != EGL_NO_DISPLAY) std::printf("3D device      %s\n", node.c_str());
    }
  }
  if (g_display == EGL_NO_DISPLAY) {
    if (!tried.empty()) std::printf("note           %s\n", tried.c_str());
    g_display = try_display(EGL_PLATFORM_SURFACELESS_MESA, nullptr);
    std::printf("3D device      none (surfaceless)\n");
  }
  if (g_display == EGL_NO_DISPLAY) die("No EGL display.");
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_DONT_CARE, EGL_NONE};
  EGLConfig config = nullptr;
  EGLint count = 0;
  if (!eglChooseConfig(g_display, want, &config, 1, &count) || count == 0) die("No OpenGL ES 2 configuration.");
  const EGLint attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  g_context = eglCreateContext(g_display, config, EGL_NO_CONTEXT, attribs);
  if (g_context == EGL_NO_CONTEXT || !eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, g_context))
    die("No OpenGL ES 2 context.");
}

// --- Small maths ---------------------------------------------------------------

struct V3 {
  float x = 0, y = 0, z = 0;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 norm(V3 a) {
  const float l = std::sqrt(dot(a, a));
  return {a.x / l, a.y / l, a.z / l};
}

// Column-major view-projection matrix. x runs along the pitch, y away from the camera, z up.
void look(V3 eye, V3 at, float focal, float* m) {
  const V3 f = norm(at - eye), r = norm(cross(f, {0, 0, 1})), u = cross(r, f);
  const float zn = 4, zf = 90, sx = 2 * focal / kW, sy = 2 * focal / kH;
  const float a = (zf + zn) / (zf - zn), b = -2 * zf * zn / (zf - zn);
  const V3 rows[4] = {{r.x * sx, r.y * sx, r.z * sx}, {u.x * sy, u.y * sy, u.z * sy}, {f.x * a, f.y * a, f.z * a}, f};
  const float d[4] = {-dot(r, eye) * sx, -dot(u, eye) * sy, -dot(f, eye) * a + b, -dot(f, eye)};
  for (int i = 0; i < 4; ++i) {
    m[i] = rows[i].x;
    m[4 + i] = rows[i].y;
    m[8 + i] = rows[i].z;
    m[12 + i] = d[i];
  }
}

// --- Shaders -------------------------------------------------------------------

GLuint shader(GLenum kind, const char* source) {
  const GLuint s = glCreateShader(kind);
  glShaderSource(s, 1, &source, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[1024] = "";
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    die(std::string("Shader: ") + log);
  }
  return s;
}

GLuint program(const char* vertex, const char* fragment) {
  const GLuint p = glCreateProgram();
  glAttachShader(p, shader(GL_VERTEX_SHADER, vertex));
  glAttachShader(p, shader(GL_FRAGMENT_SHADER, fragment));
  glBindAttribLocation(p, 0, "a");
  glBindAttribLocation(p, 1, "b");
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[1024] = "";
    glGetProgramInfoLog(p, sizeof log, nullptr, log);
    die(std::string("Program: ") + log);
  }
  return p;
}

constexpr int kParts = 17;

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
  c = vec4(pc[i].rgb * l, 1.0);
  if (shadow > 0.5) {
    float h = max(p.z, 0.0);
    p = vec3(p.x + h * 0.55, p.y + h * 0.45, 0.02);
    c = vec4(0.0, 0.05, 0.0, 0.45);
  }
  gl_Position = m * vec4(p, 1.0);
})";
const char* kFigureFs = "precision mediump float; varying vec4 c; void main() { gl_FragColor = c; }";

const char* kWorldVs = R"(
attribute vec4 a;
attribute vec2 b;
uniform mat4 m;
varying vec2 t;
void main() { t = b; gl_Position = m * vec4(a.xyz, 1.0); })";
const char* kWorldFs =
    "precision mediump float; varying vec2 t; uniform sampler2D s; void main() { gl_FragColor = texture2D(s, t); }";

const char* kCopyVs = "attribute vec4 a; varying vec2 t; void main() { t = a.xy * 0.5 + 0.5; gl_Position = vec4(a.xy, 0.0, 1.0); }";

// --- Textures ------------------------------------------------------------------

struct Image {
  int w, h;
  std::vector<uint8_t> px;
  Image(int w_, int h_) : w(w_), h(h_), px(static_cast<size_t>(w_) * h_ * 4, 255) {}
  void set(int x, int y, int r, int g, int b, int alpha = 255) {
    uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
    p[0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
    p[1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
    p[2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
    p[3] = static_cast<uint8_t>(alpha);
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

constexpr float kPX = 22, kPY = 13;       // half pitch, metres
constexpr float kGX = 28, kGY = 16;       // half of the ground picture

Image pitch_picture() {
  Image im(1024, 1024);
  for (int j = 0; j < im.h; ++j)
    for (int i = 0; i < im.w; ++i) {
      const float x = (i + .5f) / im.w * 2 * kGX - kGX, y = (j + .5f) / im.h * 2 * kGY - kGY;
      const float ax = std::fabs(x), ay = std::fabs(y), lw = .08f;
      const int n = (i * 7919 + j * 104729 + (i * j) % 251) % 13 - 6;
      bool line = (std::fabs(ay - kPY) < lw && ax < kPX + lw) || (std::fabs(ax - kPX) < lw && ay < kPY + lw);
      line = line || (ax < lw && ay < kPY) || std::fabs(std::hypot(x, y) - 3.6f) < lw || std::hypot(x, y) < .22f;
      line = line || (std::fabs(ax - (kPX - 6.5f)) < lw && ay < 6.6f) || (std::fabs(ay - 6.6f) < lw && ax > kPX - 6.5f && ax < kPX);
      line = line || std::hypot(ax - (kPX - 4.6f), y) < .2f;
      if (line) im.set(i, j, 240, 246, 236);
      else if (ay > kPY + 1 || ax > kPX + 3.2f) im.set(i, j, 176 + n, 92 + n, 66 + n);
      else if (static_cast<int>(std::floor((x + 44) / 3.14f)) % 2) im.set(i, j, 88 + n, 172 + n, 70 + n);
      else im.set(i, j, 76 + n, 156 + n, 62 + n);
    }
  return im;
}

Image crowd_picture() {
  const int shirts[6][3] = {{226, 48, 58}, {38, 104, 226}, {245, 245, 245}, {250, 200, 60}, {70, 70, 84}, {236, 130, 50}};
  Image im(512, 128);
  unsigned seed = 7;
  auto rnd = [&seed] { return (seed = seed * 1103515245u + 12345u) >> 16 & 0x7fff; };
  for (int j = 0; j < im.h; ++j)
    for (int i = 0; i < im.w; ++i) im.set(i, j, 52, 64, 104);
  for (int row = 0; row < 16; ++row)
    for (int seat = 0; seat < 64; ++seat) {
      if (rnd() % 8 == 0) continue;
      const int* c = shirts[rnd() % 6];
      const int x = seat * 8 + (row % 2) * 4, y = row * 8, skin = static_cast<int>(rnd() % 90);
      for (int k = 1; k < 7; ++k) {
        for (int l = 0; l < 4; ++l) im.set((x + k) % im.w, y + l, c[0], c[1], c[2]);
        if (k > 1 && k < 6)
          for (int l = 4; l < 7; ++l) im.set((x + k) % im.w, y + l, 236 - skin, 184 - skin, 148 - skin);
      }
    }
  return im;
}

Image board_picture() {
  const int cols[4][3] = {{232, 60, 70}, {20, 40, 92}, {250, 196, 40}, {18, 140, 120}};
  Image im(256, 16);
  for (int j = 0; j < im.h; ++j)
    for (int i = 0; i < im.w; ++i) {
      const int* c = cols[i / 64];
      const bool mark = j > 4 && j < 11 && i % 64 > 8 && i % 64 < 56 && i % 8 < 5;
      im.set(i, j, mark ? 255 : c[0], mark ? 255 : c[1], mark ? 255 : c[2]);
    }
  return im;
}

// --- Scene ---------------------------------------------------------------------

struct Part {
  V3 a, b;
  float ra, rb;
  const float* colour;
};
struct Kit {
  float shirt[3], shorts[3], sock[3];
};
const Kit kKits[4] = {{{.89f, .19f, .23f}, {.98f, .98f, .98f}, {.89f, .19f, .23f}},
                      {{.15f, .41f, .89f}, {.09f, .16f, .41f}, {.94f, .94f, .96f}},
                      {{.98f, .78f, .16f}, {.16f, .16f, .19f}, {.98f, .78f, .16f}},
                      {{.24f, .78f, .43f}, {.12f, .24f, .2f}, {.24f, .78f, .43f}}};
const float kSkins[4][3] = {{.93f, .72f, .58f}, {.59f, .38f, .26f}, {.81f, .57f, .41f}, {.38f, .24f, .17f}};
const float kHairs[4][3] = {{.16f, .11f, .09f}, {.47f, .29f, .14f}, {.08f, .07f, .08f}, {.87f, .72f, .38f}};
const float kBoot[3] = {.11f, .11f, .13f};
const float kWhite[3] = {.98f, .98f, .98f};

struct Vertex {
  float p[4], q[2];
};

class Scene {
 public:
  void build() {
    figure_ = program(kFigureVs, kFigureFs);
    world_ = program(kWorldVs, kWorldFs);
    um_ = glGetUniformLocation(figure_, "m");
    ua_ = glGetUniformLocation(figure_, "pa");
    ub_ = glGetUniformLocation(figure_, "pb");
    uc_ = glGetUniformLocation(figure_, "pc");
    us_ = glGetUniformLocation(figure_, "shadow");
    wm_ = glGetUniformLocation(world_, "m");
    figure_mesh();
    world_mesh();
    ground_ = upload(pitch_picture());
    crowd_ = upload(crowd_picture());
    boards_ = upload(board_picture());
    const Image net(1, 1);
    white_ = upload(net);
  }

  void draw(float t) {
    const V3 ball = ball_at(t);
    cam_ += (std::clamp(ball.x, -13.f, 13.f) - cam_) * .06f;
    float m[16];
    look({cam_, -32, 17.5f}, {cam_, -.6f, .4f}, 430, m);

    glClearColor(.47f, .7f, .92f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    glUseProgram(world_);
    glUniformMatrix4fv(wm_, 1, GL_FALSE, m);
    glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(16));
    glBindTexture(GL_TEXTURE_2D, ground_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindTexture(GL_TEXTURE_2D, crowd_);
    glDrawArrays(GL_TRIANGLES, 6, 18);
    glBindTexture(GL_TEXTURE_2D, boards_);
    glDrawArrays(GL_TRIANGLES, 24, 18);
    glBindTexture(GL_TEXTURE_2D, white_);
    glDrawArrays(GL_LINES, 42, net_count_);

    glUseProgram(figure_);
    glUniformMatrix4fv(um_, 1, GL_FALSE, m);
    glBindBuffer(GL_ARRAY_BUFFER, figure_vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, figure_ibo_);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 20, nullptr);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 20, reinterpret_cast<void*>(16));
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < 12; ++i) player(i, t, ball);
    const Part b[1] = {{ball, ball, .27f, .27f, kWhite}};
    figure(b, 1);
    // The goal frames
    for (int side = -1; side <= 1; side += 2) {
      const float x = side * kPX;
      const Part posts[3] = {{{x, -3, 0}, {x, -3, 2.9f}, .11f, .11f, kWhite},
                             {{x, 3, 0}, {x, 3, 2.9f}, .11f, .11f, kWhite},
                             {{x, -3, 2.9f}, {x, 3, 2.9f}, .11f, .11f, kWhite}};
      figure(posts, 3);
    }
  }

  int triangles() const { return (12 * kParts + 7) * 2 * per_part_ / 3; }

 private:
  static V3 ball_at(float t) {
    return {17 * std::sin(t * .55f), 8 * std::sin(t * .83f), .27f + 1.8f * std::fabs(std::sin(t * 2.1f))};
  }

  void figure(const Part* parts, int n) {
    float a[kParts * 4], b[kParts * 4], c[kParts * 4];
    for (int i = 0; i < n; ++i) {
      const Part& p = parts[i];
      const float pa[4] = {p.a.x, p.a.y, p.a.z, p.ra}, pb[4] = {p.b.x, p.b.y, p.b.z, p.rb};
      const float pc[4] = {p.colour[0], p.colour[1], p.colour[2], 1};
      std::memcpy(a + i * 4, pa, 16);
      std::memcpy(b + i * 4, pb, 16);
      std::memcpy(c + i * 4, pc, 16);
    }
    glUniform4fv(ua_, n, a);
    glUniform4fv(ub_, n, b);
    glUniform4fv(uc_, n, c);
    // All shadow points share one height, so GL_LESS darkens every pixel only once per figure.
    glEnable(GL_BLEND);
    glUniform1f(us_, 1);
    glDrawElements(GL_TRIANGLES, n * per_part_, GL_UNSIGNED_SHORT, nullptr);
    glDisable(GL_BLEND);
    glUniform1f(us_, 0);
    glDrawElements(GL_TRIANGLES, n * per_part_, GL_UNSIGNED_SHORT, nullptr);
  }

  void player(int i, float t, V3 ball) {
    const bool keeper = i >= 10;
    const float hx = keeper ? (i == 10 ? -20.5f : 20.5f) : -14 + 3.1f * i, hy = keeper ? 0 : 9 * std::sin(i * 2.4f);
    auto at = [&](float s) {
      const float pull = keeper ? 0 : .35f;
      const V3 b = ball_at(s);
      return V3{hx + pull * (b.x - hx) + 2 * std::sin(s * .9f + i), hy + (keeper ? .25f : pull) * (b.y - hy) + 2 * std::cos(s * .7f + i * 1.7f), 0};
    };
    const V3 p = at(t), q = at(t + .05f);
    const float face = std::atan2(q.y - p.y, q.x - p.x), cs = std::cos(face), sn = std::sin(face);
    const float sw = std::sin(t * 11 + i);
    auto w = [&](float f, float l, float z) { return V3{p.x + cs * f - sn * l, p.y + sn * f + cs * l, z}; };
    const Kit& k = kKits[keeper ? i - 8 : i % 2];
    const float *skin = kSkins[i % 4], *hair = kHairs[(i * 3 + 1) % 4];
    Part parts[kParts];
    int n = 0;
    auto add = [&](V3 a, V3 b, float ra, float rb, const float* c) { parts[n++] = {a, b, ra, rb, c}; };
    add(w(0, 0, 1), w(.18f, 0, 1.42f), .33f, .37f, k.shirt);
    add(w(0, -.1f, .86f), w(0, .1f, .86f), .32f, .32f, k.shorts);
    for (int side = -1; side <= 1; side += 2) {
      const float s = static_cast<float>(side), g = sw * s;
      const float fx = g > 0 ? .72f * g : .85f * g, fz = .17f + .3f * std::max(0.f, -g);
      const V3 hip = w(0, .17f * s, .82f), knee = w(.38f * g, .18f * s, .5f + .1f * std::fabs(g)), foot = w(fx, .19f * s, fz);
      add(hip, knee, .2f, .165f, k.shorts);
      add(knee, foot, .15f, .135f, k.sock);
      add(foot, w(fx + .2f, .19f * s, fz - .02f), .155f, .135f, kBoot);
      const float r = -g * .8f;
      add(w(.18f, .36f * s, 1.55f), w(.18f + .32f * r, .5f * s, 1.22f), .145f, .125f, k.shirt);
      add(w(.18f + .32f * r, .5f * s, 1.22f), w(.33f + .55f * r, .48f * s, 1.12f), .11f, .1f, skin);
      add(w(.33f + .55f * r, .48f * s, 1.12f), w(.35f + .55f * r, .48f * s, 1.12f), .125f, .125f, skin);
    }
    add(w(.26f, 0, 2.05f), w(.29f, 0, 2.05f), .4f, .4f, skin);
    add(w(.16f, 0, 2.17f), w(.14f, 0, 2.19f), .405f, .38f, hair);
    add(w(.1f, 0, 1.5f), w(.2f, 0, 1.7f), .18f, .16f, skin);
    (void)ball;
    figure(parts, n);
  }

  void figure_mesh() {
    constexpr int kSeg = 8, kRings = 6;  // three rings around each end of the capsule
    std::vector<float> v;
    std::vector<uint16_t> idx;
    const float lat[kRings] = {-90, -45, 0, 0, 45, 90};
    for (int part = 0; part < kParts; ++part) {
      const int base = static_cast<int>(v.size() / 5);
      for (int r = 0; r < kRings; ++r)
        for (int s = 0; s < kSeg; ++s) {
          const float la = lat[r] * kPi / 180, lo = 2 * kPi * s / kSeg;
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

  void world_mesh() {
    std::vector<Vertex> v;
    auto quad = [&v](V3 a, V3 b, V3 c, V3 d, float u, float w) {
      const Vertex q[4] = {{{a.x, a.y, a.z, 1}, {0, 0}}, {{b.x, b.y, b.z, 1}, {u, 0}}, {{c.x, c.y, c.z, 1}, {u, w}}, {{d.x, d.y, d.z, 1}, {0, w}}};
      for (int i : {0, 1, 2, 0, 2, 3}) v.push_back(q[i]);
    };
    quad({-kGX, -kGY, 0}, {kGX, -kGY, 0}, {kGX, kGY, 0}, {-kGX, kGY, 0}, 1, 1);
    const float x = kPX + 6, y = kPY + 3, h = 9, back = 8;  // three stands
    quad({-x, y, 0}, {x, y, 0}, {x + back, y + back, h}, {-x - back, y + back, h}, 1.4f, 1);
    quad({x, y, 0}, {x, -y, 0}, {x + back, -y, h}, {x + back, y + back, h}, .8f, 1);
    quad({-x, -y, 0}, {-x, y, 0}, {-x - back, y + back, h}, {-x - back, -y, h}, .8f, 1);
    const float bx = kPX + 4.6f, by = kPY + 2.6f;  // three rows of boards
    quad({-bx, by, 0}, {bx, by, 0}, {bx, by, 1}, {-bx, by, 1}, 3, 1);
    quad({bx, by, 0}, {bx, -by, 0}, {bx, -by, 1}, {bx, by, 1}, 1.5f, 1);
    quad({-bx, -by, 0}, {-bx, by, 0}, {-bx, by, 1}, {-bx, -by, 1}, 1.5f, 1);
    auto line = [&v](V3 a, V3 b) {
      v.push_back({{a.x, a.y, a.z, 1}, {0, 0}});
      v.push_back({{b.x, b.y, b.z, 1}, {0, 0}});
    };
    for (int s = -1; s <= 1; s += 2) {
      const float g = s * kPX, d = s * 1.9f, top = s * 1.0f;
      for (int i = 0; i <= 12; ++i) {
        const float yy = -3 + .5f * i;
        line({g + d, yy, 0}, {g + top, yy, 2.9f});
        line({g, yy, 2.9f}, {g + top, yy, 2.9f});
      }
      for (int i = 0; i <= 7; ++i) {
        const float z = 2.9f * i / 7, dx = d + (top - d) * i / 7;
        line({g + dx, -3, z}, {g + dx, 3, z});
        line({g, -3, z}, {g + dx, -3, z});
        line({g, 3, z}, {g + dx, 3, z});
      }
    }
    net_count_ = static_cast<int>(v.size()) - 42;
    glGenBuffers(1, &world_vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, world_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(Vertex)), v.data(), GL_STATIC_DRAW);
  }

  GLuint figure_ = 0, world_ = 0, figure_vbo_ = 0, figure_ibo_ = 0, world_vbo_ = 0;
  GLuint ground_ = 0, crowd_ = 0, boards_ = 0, white_ = 0;
  GLint um_ = 0, ua_ = 0, ub_ = 0, uc_ = 0, us_ = 0, wm_ = 0;
  int per_part_ = 0, net_count_ = 0;
  float cam_ = 0;
};

// --- Off-screen target -----------------------------------------------------------

struct Target {
  GLuint fbo = 0, texture = 0;
  int w = 0, h = 0;
};

Target make_target(int w, int h, bool depth) {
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
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) die("The 3D chip refused the picture format.");
  return t;
}

// --- Built-in screen ---------------------------------------------------------------

class Screen {
 public:
  bool open_it() {
    const char* path = access("/dev/fb_lcd", F_OK) == 0 ? "/dev/fb_lcd" : "/dev/fb0";
    const int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
      std::printf("screen         %s: %s\n", path, std::strerror(errno));
      return false;
    }
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) || ioctl(fd, FBIOGET_FSCREENINFO, &fix)) return false;
    if (var.bits_per_pixel != 16 && var.bits_per_pixel != 32) return false;
    if (var.xres < static_cast<unsigned>(kW) || var.yres < static_cast<unsigned>(kH)) return false;
    bytes_ = static_cast<int>(var.bits_per_pixel / 8);
    stride_ = fix.line_length;
    size_ = stride_ * var.yres;
    void* p = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) return false;
    map_ = static_cast<uint8_t*>(p);
    before_.assign(map_, map_ + size_);
    std::printf("screen         %s, %ux%u, %u bit\n", path, var.xres, var.yres, var.bits_per_pixel);
    return true;
  }
  // OpenGL pictures start at the bottom row.
  void show(const std::vector<uint16_t>& px) {
    if (!map_) return;
    for (int y = 0; y < kH; ++y) {
      const uint16_t* from = &px[static_cast<size_t>(kH - 1 - y) * kW];
      uint8_t* to = map_ + static_cast<size_t>(y) * stride_;
      if (bytes_ == 2) {
        std::memcpy(to, from, kW * 2);
      } else {
        auto* wide = reinterpret_cast<uint32_t*>(to);
        for (int x = 0; x < kW; ++x)
          wide[x] = 0xff000000u | (from[x] >> 11) << 19 | (from[x] >> 5 & 63u) << 10 | (from[x] & 31u) << 3;
      }
    }
  }
  void restore() {
    if (map_) std::memcpy(map_, before_.data(), size_);
  }

 private:
  uint8_t* map_ = nullptr;
  size_t stride_ = 0, size_ = 0;
  int bytes_ = 2;
  std::vector<uint8_t> before_;
};

// --- Measuring -------------------------------------------------------------------

double average(const std::vector<double>& v) {
  double s = 0;
  for (double x : v) s += x;
  return v.empty() ? 0 : s / static_cast<double>(v.size());
}
double p95(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, v.size() * 95 / 100)];
}

class Test {
 public:
  void start() {
    scene_.build();
    small_ = make_target(kW, kH, true);
    big_ = make_target(kW * 2, kH * 2, true);
    tv_ = make_target(1280, 720, true);
    copy_ = program(kCopyVs, kWorldFs);
    const float tri[] = {-1, -1, 0, 1, 3, -1, 0, 1, -1, 3, 0, 1};
    glGenBuffers(1, &tri_);
    glBindBuffer(GL_ARRAY_BUFFER, tri_);
    glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
    glBindFramebuffer(GL_FRAMEBUFFER, small_.fbo);
    GLint format = 0, type = 0;
    glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, &format);
    glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_TYPE, &type);
    direct_ = format == GL_RGB && type == GL_UNSIGNED_SHORT_5_6_5;
    std::printf("read back      %s\n", direct_ ? "16 bit, direct" : "32 bit, converted");
    std::printf("scene          %d triangles\n\n", scene_.triangles());
    glPixelStorei(GL_PACK_ALIGNMENT, 2);
    px_.resize(static_cast<size_t>(kW) * kH);
    wide_.resize(px_.size() * 4);
  }

  // Returns the average time of one frame in ms. fps_cap 0 = as fast as possible.
  double run(const char* name, Screen& screen, bool smooth, double seconds, int fps_cap) {
    std::vector<double> draw, read, show, total;
    warm_up(smooth ? big_ : small_, smooth);
    const double begin = now_ms(), cpu = cpu_ms();
    double next = begin;
    int late = 0;
    while (!g_stop && now_ms() - begin < seconds * 1e3) {
      const double t0 = now_ms();
      render(smooth ? big_ : small_, t0);
      if (smooth) shrink();
      glFinish();
      const double t1 = now_ms();
      fetch();
      const double t2 = now_ms();
      screen.show(px_);
      const double t3 = now_ms();
      draw.push_back(t1 - t0);
      read.push_back(t2 - t1);
      show.push_back(t3 - t2);
      total.push_back(t3 - t0);
      if (fps_cap) {
        next += 1000. / fps_cap;
        const double wait = next - now_ms();
        if (wait > 0) {
          std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(wait));
        } else {
          ++late;
          next = now_ms();
        }
      }
    }
    const double wall = now_ms() - begin;
    std::printf("%-18s %5.1f fps | draw %5.1f  read %4.1f  copy %4.1f | frame %5.1f ms, slowest 5%% over %5.1f | CPU %3.0f%%",
                name, 1e3 * static_cast<double>(total.size()) / wall, average(draw), average(read), average(show),
                average(total), p95(total), 100 * (cpu_ms() - cpu) / wall);
    if (fps_cap) std::printf(" | %d of %zu late", late, total.size());
    std::printf("\n");
    std::fflush(stdout);
    return average(total);
  }

  void run_tv(double seconds) {
    std::vector<double> draw;
    warm_up(tv_, false);
    const double begin = now_ms();
    while (!g_stop && now_ms() - begin < seconds * 1e3) {
      const double t0 = now_ms();
      render(tv_, t0);
      glFinish();
      draw.push_back(now_ms() - t0);
    }
    std::printf("%-18s %5.1f fps | draw %5.1f (off-screen, nothing shown)\n", "TV size 1280x720", 1e3 / average(draw), average(draw));
  }

  void check_errors() const {
    if (const GLenum e = glGetError()) std::printf("note           OpenGL error 0x%x\n", e);
  }

  bool save(const char* path) const {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", kW, kH);
    for (int y = kH - 1; y >= 0; --y)
      for (int x = 0; x < kW; ++x) {
        const unsigned p = px_[static_cast<size_t>(y) * kW + x];
        const uint8_t c[3] = {static_cast<uint8_t>((p >> 11) * 255 / 31), static_cast<uint8_t>((p >> 5 & 63) * 255 / 63), static_cast<uint8_t>((p & 31) * 255 / 31)};
        std::fwrite(c, 1, 3, f);
      }
    return std::fclose(f) == 0;
  }

 private:
  // The first picture compiles shaders and uploads textures, which a match does only once.
  void warm_up(const Target& t, bool smooth) {
    render(t, now_ms());
    if (smooth) shrink();
    glFinish();
  }
  void render(const Target& t, double ms) {
    if (start_ == 0) start_ = ms;
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, t.w, t.h);
    scene_.draw(static_cast<float>((ms - start_) / 1e3));
  }
  void shrink() {
    glBindFramebuffer(GL_FRAMEBUFFER, small_.fbo);
    glViewport(0, 0, kW, kH);
    glDisable(GL_DEPTH_TEST);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glUseProgram(copy_);
    glBindTexture(GL_TEXTURE_2D, big_.texture);
    glBindBuffer(GL_ARRAY_BUFFER, tri_);
    glDisableVertexAttribArray(1);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, nullptr);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }
  void fetch() {
    glBindFramebuffer(GL_FRAMEBUFFER, small_.fbo);
    if (direct_) {
      glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, px_.data());
      return;
    }
    glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, wide_.data());
    for (size_t i = 0; i < px_.size(); ++i)
      px_[i] = static_cast<uint16_t>((wide_[i * 4] >> 3) << 11 | (wide_[i * 4 + 1] >> 2) << 5 | wide_[i * 4 + 2] >> 3);
  }

  Scene scene_;
  Target small_, big_, tv_;
  GLuint copy_ = 0, tri_ = 0;
  bool direct_ = false;
  double start_ = 0;
  std::vector<uint16_t> px_;
  std::vector<uint8_t> wide_;
};

std::string first_line(const char* path) {
  std::string s;
  if (FILE* f = std::fopen(path, "r")) {
    char line[256];
    if (std::fgets(line, sizeof line, f)) s = line;
    std::fclose(f);
  }
  while (!s.empty() && (s.back() == '\n' || s.back() == '\0')) s.pop_back();
  return s;
}

double temperature() { return std::atof(first_line("/sys/class/thermal/thermal_zone0/temp").c_str()) / 1000; }

// The screen's SPI clock in Hz from the device tree, 0 if unknown.
double screen_clock() {
  FILE* f = std::fopen("/sys/bus/spi/devices/spi0.0/of_node/spi-max-frequency", "rb");
  if (!f) return 0;
  uint8_t b[4] = {};
  const size_t n = std::fread(b, 1, 4, f);
  std::fclose(f);
  return n == 4 ? static_cast<double>(static_cast<uint32_t>(b[0]) << 24 | b[1] << 16 | b[2] << 8 | b[3]) : 0;
}

}  // namespace

int main(int argc, char** argv) {
  double seconds = 8;
  const char* shot = nullptr;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = std::atof(argv[++i]);
    else if (!std::strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    else {
      std::printf("usage: %s [--seconds N] [--shot picture.ppm]\n", argv[0]);
      return 2;
    }
  }
  std::signal(SIGINT, [](int) { g_stop = 1; });
  std::signal(SIGTERM, [](int) { g_stop = 1; });

  std::printf("Soccer graphics test for the Cardputer Zero\n\n");
  std::printf("device         %s\n", first_line("/proc/device-tree/model").c_str());
  start_gl();
  const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  std::printf("3D chip        %s\n", renderer);
  std::printf("driver         %s\n", reinterpret_cast<const char*>(glGetString(GL_VERSION)));
  Screen screen;
  screen.open_it();
  const double clock = screen_clock(), panel = clock / (kW * kH * 16.);
  if (clock > 0) std::printf("screen link    SPI %.1f MHz, at most %.0f full pictures per second\n", clock / 1e6, panel);
  else std::printf("screen link    SPI speed unknown\n");
  std::printf("temperature    %.0f C\n", temperature());

  Test test;
  test.start();
  const double plain = test.run("plain", screen, false, seconds, 0);
  const double smooth = test.run("smooth edges", screen, true, seconds, 0);
  test.run_tv(seconds / 2);
  test.run("smooth, 30 fps", screen, true, seconds, 30);
  test.check_errors();
  if (shot) std::printf("picture        %s %s\n", shot, test.save(shot) ? "saved" : "NOT saved");
  screen.restore();

  std::printf("\ntemperature    %.0f C\n", temperature());
  const std::string name = renderer ? renderer : "";
  const bool software = name.find("llvmpipe") != std::string::npos || name.find("softpipe") != std::string::npos;
  // The game itself (rules, computer players, network, sound) needs part of the 33 ms of a frame.
  constexpr double kBudget = 22;
  if (g_stop) std::printf("RESULT: stopped early.\n");
  else if (software) std::printf("RESULT: the 3D chip was NOT used (software drawing).\n");
  else if (clock > 0 && panel < 30) std::printf("RESULT: the screen link is too slow for 30 full pictures per second.\n");
  else if (smooth <= kBudget) std::printf("RESULT: good. Full graphics with smooth edges fit into 30 fps.\n");
  else if (plain <= kBudget) std::printf("RESULT: OK. 30 fps works without smooth edges.\n");
  else std::printf("RESULT: too slow as it is. The scene needs simpler graphics.\n");
  eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  eglDestroyContext(g_display, g_context);
  eglTerminate(g_display);
  return 0;
}
