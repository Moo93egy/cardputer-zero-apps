#include "gl.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace zk {

#define X(type, name) type name = nullptr;
EGL_FUNCS(X)
GL_FUNCS(X)
#undef X

namespace {

EGLDisplay g_display = EGL_NO_DISPLAY;
EGLContext g_context = EGL_NO_CONTEXT;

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
      if (void* device = create(fd)) g_display = try_display(EGL_PLATFORM_GBM_KHR, device);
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

GLuint make_program(const char* vertex, const char* fragment) {
  const GLuint p = glCreateProgram();
  glAttachShader(p, compile(GL_VERTEX_SHADER, vertex));
  glAttachShader(p, compile(GL_FRAGMENT_SHADER, fragment));
  glBindAttribLocation(p, 0, "a");
  glBindAttribLocation(p, 1, "b");
  glBindAttribLocation(p, 2, "c");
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
