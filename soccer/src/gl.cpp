#include "gl.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace zk {

#define X(type, name) type name = nullptr;
EGL_FUNCS(X)
GL_FUNCS(X)
#undef X

namespace {

EGLDisplay g_display = EGL_NO_DISPLAY;
EGLContext g_context = EGL_NO_CONTEXT;

struct {
  void* device = nullptr;
  void* (*create)(void*, uint32_t, uint32_t, uint32_t, uint32_t) = nullptr;
  void (*destroy)(void*) = nullptr;
  int (*fd)(void*) = nullptr;
  uint32_t (*stride)(void*) = nullptr;
  uint64_t (*modifier)(void*) = nullptr;
  PFNEGLCREATEIMAGEKHRPROC image = nullptr;
  PFNEGLDESTROYIMAGEKHRPROC drop_image = nullptr;
  void (*to_texture)(GLenum, void*) = nullptr;
} g_share;

void find_sharing(void* gbm, void* device) {
  const auto sym = [gbm](auto& f, const char* name) { return (f = reinterpret_cast<std::decay_t<decltype(f)>>(dlsym(gbm, name))) != nullptr; };
  const auto ext = [](auto& f, const char* name) { return (f = reinterpret_cast<std::decay_t<decltype(f)>>(eglGetProcAddress(name))) != nullptr; };
  if (sym(g_share.create, "gbm_bo_create") && sym(g_share.destroy, "gbm_bo_destroy") && sym(g_share.fd, "gbm_bo_get_fd") &&
      sym(g_share.stride, "gbm_bo_get_stride") && sym(g_share.modifier, "gbm_bo_get_modifier") && ext(g_share.image, "eglCreateImageKHR") &&
      ext(g_share.drop_image, "eglDestroyImageKHR") && ext(g_share.to_texture, "glEGLImageTargetTexture2DOES"))
    g_share.device = device;
}

EGLDisplay try_display(EGLenum platform, void* native) {
  auto get = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  if (!get) return EGL_NO_DISPLAY;
  EGLDisplay d = get(platform, native, nullptr);
  if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return EGL_NO_DISPLAY;
  return d;
}

GLuint compile(GLenum kind, const char* source) {
  const GLuint s = glCreateShader(kind);
  glShaderSource(s, 1, &source, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[1024] = "";
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    std::fprintf(stderr, "zerokick: shader: %s\n", log);
  }
  return s;
}

}  // namespace

bool start_gl(std::string& error) {
  void* egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
  void* gles = egl ? dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_GLOBAL) : nullptr;
  if (!gles) {
    error = dlerror();
    return false;
  }
#define X(type, name)                                                  \
  if (!(name = reinterpret_cast<type>(dlsym(egl, #name)))) {           \
    error = "libEGL has no " #name;                                    \
    return false;                                                      \
  }
  EGL_FUNCS(X)
#undef X
#define X(type, name)                                                  \
  if (!(name = reinterpret_cast<type>(dlsym(gles, #name)))) {          \
    error = "libGLESv2 has no " #name;                                 \
    return false;                                                      \
  }
  GL_FUNCS(X)
#undef X

  if (void* gbm = dlopen("libgbm.so.1", RTLD_NOW | RTLD_GLOBAL)) {
    using Create = void* (*)(int);
    const auto create = reinterpret_cast<Create>(dlsym(gbm, "gbm_create_device"));
    for (int i = 128; create && i < 132 && g_display == EGL_NO_DISPLAY; ++i) {
      const std::string node = "/dev/dri/renderD" + std::to_string(i);
      const int fd = open(node.c_str(), O_RDWR | O_CLOEXEC);
      if (fd < 0) {
        if (errno != ENOENT) std::fprintf(stderr, "zerokick: %s: %s\n", node.c_str(), std::strerror(errno));
        continue;
      }
      void* device = create(fd);
      if (device) g_display = try_display(EGL_PLATFORM_GBM_KHR, device);
      if (g_display != EGL_NO_DISPLAY) find_sharing(gbm, device);
    }
  }
  if (g_display == EGL_NO_DISPLAY) g_display = try_display(EGL_PLATFORM_SURFACELESS_MESA, nullptr);
  if (g_display == EGL_NO_DISPLAY) {
    error = "no 3D device";
    return false;
  }
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_DONT_CARE, EGL_NONE};
  EGLConfig config = nullptr;
  EGLint count = 0;
  const EGLint attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  if (eglChooseConfig(g_display, want, &config, 1, &count) && count > 0)
    g_context = eglCreateContext(g_display, config, EGL_NO_CONTEXT, attribs);
  if (g_context == EGL_NO_CONTEXT || !eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, g_context)) {
    error = "no OpenGL ES 2";
    return false;
  }
  return true;
}

void stop_gl() {
  if (g_display == EGL_NO_DISPLAY) return;
  eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if (g_context != EGL_NO_CONTEXT) eglDestroyContext(g_display, g_context);
  eglTerminate(g_display);
  g_display = EGL_NO_DISPLAY;
}

bool software_gl() {
  const char* name = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  return name && (std::strstr(name, "llvmpipe") || std::strstr(name, "softpipe"));
}

bool room_left() {
  if (software_gl()) return true;
  while (glGetError()) {}
  GLuint t = 0;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1024, 1536, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);  // 6 MB
  const bool ok = glGetError() == GL_NO_ERROR;
  glDeleteTextures(1, &t);
  return ok;
}

bool make_shared(SharedPicture& p, int w, int h, bool plain) {
  p = {};
  if (!g_share.device || software_gl()) return false;
  constexpr uint32_t kXrgb = 0x34325258, kScanout = 1, kRendering = 4, kLinear = 16;
  const auto size_w = static_cast<uint32_t>(w), size_h = static_cast<uint32_t>(h);
  p.w = w, p.h = h;
  p.memory = g_share.create(g_share.device, size_w, size_h, kXrgb, kScanout | kRendering | (plain ? kLinear : 0u));
  if (!p.memory) return false;
  p.fd = g_share.fd(p.memory);
  p.stride = g_share.stride(p.memory);
  p.modifier = g_share.modifier(p.memory);
  const EGLint want[] = {EGL_WIDTH, w, EGL_HEIGHT, h, EGL_LINUX_DRM_FOURCC_EXT, static_cast<EGLint>(kXrgb), EGL_DMA_BUF_PLANE0_FD_EXT, p.fd,
                         EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0, EGL_DMA_BUF_PLANE0_PITCH_EXT, static_cast<EGLint>(p.stride),
                         EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, static_cast<EGLint>(p.modifier & 0xffffffffu),
                         EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, static_cast<EGLint>(p.modifier >> 32), EGL_NONE};
  EGLint attribs[sizeof want / sizeof *want];
  std::memcpy(attribs, want, sizeof want);
  if (p.modifier == 0x00ffffffffffffffull) attribs[12] = EGL_NONE;  // unknown: the driver knows by itself
  if (p.fd >= 0) p.image = g_share.image(g_display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attribs);
  if (!p.image) {
    drop_shared(p);
    return false;
  }
  while (glGetError()) {}
  glGenTextures(1, &p.texture);
  glBindTexture(GL_TEXTURE_2D, p.texture);
  g_share.to_texture(GL_TEXTURE_2D, p.image);
  if (glGetError()) {
    drop_shared(p);
    return false;
  }
  return true;
}

void drop_shared(SharedPicture& p) {
  if (p.texture) glDeleteTextures(1, &p.texture);
  if (p.image) g_share.drop_image(g_display, p.image);
  if (p.fd >= 0) close(p.fd);
  if (p.memory) g_share.destroy(p.memory);
  p = {};
}

void forget_depth() {
  static const auto discard = [] {
    const char* all = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    return all && std::strstr(all, "GL_EXT_discard_framebuffer") ? reinterpret_cast<PFNGLDISCARDFRAMEBUFFEREXTPROC>(eglGetProcAddress("glDiscardFramebufferEXT")) : nullptr;
  }();
  const GLenum depth = GL_DEPTH_ATTACHMENT;
  if (discard) discard(GL_FRAMEBUFFER, 1, &depth);
}

GLuint make_program(const char* vertex, const char* fragment) {
  const GLuint p = glCreateProgram();
  glAttachShader(p, compile(GL_VERTEX_SHADER, vertex));
  glAttachShader(p, compile(GL_FRAGMENT_SHADER, fragment));
  glBindAttribLocation(p, 0, "a");
  glBindAttribLocation(p, 1, "b");
  glBindAttribLocation(p, 2, "c");
  glBindAttribLocation(p, 3, "k");
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[1024] = "";
    glGetProgramInfoLog(p, sizeof log, nullptr, log);
    std::fprintf(stderr, "zerokick: program: %s\n", log);
  }
  return p;
}

}  // namespace zk
