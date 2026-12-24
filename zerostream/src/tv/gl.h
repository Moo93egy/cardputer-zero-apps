// OpenGL ES 2.0 without a window: the libraries are loaded at run time and the context lives on the
// 3D chip's render node. Copied from ZeroKick (soccer/src/gl.*), without the parts only a game needs.
#pragma once

#define EGL_EGL_PROTOTYPES 0
#define GL_GLES_PROTOTYPES 0
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <string>

namespace zerostream::tv {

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

#define GL_FUNCS(X) \
  X(PFNGLGETSTRINGPROC, glGetString) \
  X(PFNGLGETERRORPROC, glGetError) \
  X(PFNGLGENTEXTURESPROC, glGenTextures) \
  X(PFNGLBINDTEXTUREPROC, glBindTexture) \
  X(PFNGLTEXIMAGE2DPROC, glTexImage2D) \
  X(PFNGLTEXPARAMETERIPROC, glTexParameteri) \
  X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) \
  X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
  X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
  X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
  X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) \
  X(PFNGLDELETETEXTURESPROC, glDeleteTextures) \
  X(PFNGLCLEARCOLORPROC, glClearColor) \
  X(PFNGLCLEARPROC, glClear) \
  X(PFNGLFLUSHPROC, glFlush) \
  X(PFNGLREADPIXELSPROC, glReadPixels)

#define X(type, name) extern type name;
EGL_FUNCS(X)
GL_FUNCS(X)
#undef X

// False with a reason if there is no usable OpenGL ES 2.
bool start_gl(std::string& error);
void stop_gl();
bool software_gl();  // drawn by the processor, e.g. in the test VM
// The desktop, the monitor and the video share one small pool of graphics memory. Running out of it while drawing ends the
// program, so ask for some more than needed beforehand, and give it back.
bool room_left(int pieces);  // of 6 MB each

// A picture in memory that the 3D chip draws into and that the desktop or the HDMI output can show without copying it.
struct SharedPicture {
  int w = 0, h = 0;
  int fd = -1;  // dma-buf, 32 bits per pixel, XRGB8888
  uint32_t stride = 0;
  uint64_t modifier = 0;  // how the pixels are arranged, see drm_fourcc.h
  GLuint texture = 0;
  void* image = nullptr;
  void* memory = nullptr;
};
// `plain`: rows of pixels one after the other; otherwise as the chip likes it best. False if it cannot be done.
bool make_shared(SharedPicture& p, int w, int h, bool plain);
void drop_shared(SharedPicture& p);

}  // namespace zerostream::tv
