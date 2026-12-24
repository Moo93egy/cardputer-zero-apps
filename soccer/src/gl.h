// OpenGL ES 2.0 without a window: the libraries are loaded at run time and the context lives on the
// 3D chip's render node. The game draws off-screen and copies the picture to the LCD.
#pragma once

#define EGL_EGL_PROTOTYPES 0
#define GL_GLES_PROTOTYPES 0
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <string>

namespace zk {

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
  X(PFNGLUNIFORM2FPROC, glUniform2f)                                                                    \
  X(PFNGLUNIFORM4FPROC, glUniform4f)                                                                    \
  X(PFNGLUNIFORM3FPROC, glUniform3f)                                                                    \
  X(PFNGLBUFFERSUBDATAPROC, glBufferSubData)                                                            \
  X(PFNGLDEPTHMASKPROC, glDepthMask)                                                                    \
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
  X(PFNGLFRONTFACEPROC, glFrontFace) \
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
  X(PFNGLLINEWIDTHPROC, glLineWidth)                                                                    \
  X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers)                                                  \
  X(PFNGLDELETETEXTURESPROC, glDeleteTextures)                                                          \
  X(PFNGLDELETERENDERBUFFERSPROC, glDeleteRenderbuffers)                                                \
  X(PFNGLFLUSHPROC, glFlush)                                                                            \
  X(PFNGLDEPTHFUNCPROC, glDepthFunc)                                                                    \
  X(PFNGLDRAWARRAYSPROC, glDrawArrays)                                                                  \
  X(PFNGLDRAWELEMENTSPROC, glDrawElements)                                                              \
  X(PFNGLPIXELSTOREIPROC, glPixelStorei)                                                                \
  X(PFNGLREADPIXELSPROC, glReadPixels)                                                                  \
  X(PFNGLGETATTRIBLOCATIONPROC, glGetAttribLocation)

#define X(type, name) extern type name;
EGL_FUNCS(X)
GL_FUNCS(X)
#undef X

// False with a reason if there is no usable OpenGL ES 2.
bool start_gl(std::string& error);
void stop_gl();
bool software_gl();
// The desktop, the monitor and the game share one small pool of graphics memory. Running out of it while drawing ends the
// program, so ask for some more than needed beforehand, and give it back.
bool room_left();  // drawn by the processor, e.g. in the test VM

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

// The depth of the bound picture is not needed any more; saves the chip from writing it to memory.
void forget_depth();

GLuint make_program(const char* vertex, const char* fragment);  // attributes a, b, c at 0, 1, 2

}  // namespace zk
