#include "player/desktop_video.h"

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>

#include <chrono>
#include <exception>
#include <memory>

#include "core/log.h"
#include "tv/window.h"

namespace smartzeros::player {

bool DesktopVideo::open(mpv_handle* mpv, const std::vector<std::string>& sockets, std::string& error) {
  close();
  start_ = Start::Waiting;
  wake_ = quit_ = false;
  lost_ = false;
  short_of_memory_ = false;
  pictures_ = 0;
  thread_ = std::thread(&DesktopVideo::run, this, mpv, sockets);
  std::unique_lock<std::mutex> lock(mutex_);
  changed_.wait(lock, [this] { return start_ != Start::Waiting; });
  if (start_ == Start::Ready) return true;
  error = error_;
  lock.unlock();
  close();
  return false;
}

void DesktopVideo::close() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    quit_ = true;
  }
  changed_.notify_all();
  thread_.join();
}

void DesktopVideo::answer(Start s, const std::string& error) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (start_ != Start::Waiting) return;
  start_ = s;
  error_ = error;
  changed_.notify_all();
}

void DesktopVideo::run(mpv_handle* mpv, std::vector<std::string> sockets) {
  std::string error;
  try {
    if (tv::start_gl(error)) draw(mpv, sockets);
  } catch (const std::exception& e) {
    error = e.what();
  }
  tv::stop_gl();
  answer(Start::Failed, error);  // does nothing after a good start
}

void DesktopVideo::draw(mpv_handle* mpv, const std::vector<std::string>& sockets) {
  std::string error = "no desktop";
  std::unique_ptr<tv::Output> out;
  for (const std::string& s : sockets) {
    if ((out = tv::open_wayland(s, error))) break;
  }
  if (!out) return answer(Start::Failed, error);

  mpv_opengl_init_params gl{[](void*, const char* name) { return reinterpret_cast<void*>(tv::eglGetProcAddress(name)); }, nullptr};
  mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
                               {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                               {MPV_RENDER_PARAM_INVALID, nullptr}};
  mpv_render_context* render = nullptr;
  if (const int rc = mpv_render_context_create(&render, mpv, params); rc < 0) {
    return answer(Start::Failed, std::string("mpv cannot draw: ") + mpv_error_string(rc));
  }
  mpv_render_context_set_update_callback(
      render,
      [](void* self) {
        auto* v = static_cast<DesktopVideo*>(self);
        std::lock_guard<std::mutex> lock(v->mutex_);
        v->wake_ = true;
        v->changed_.notify_all();
      },
      this);
  log::info("player: HDMI window %dx%d, %s, %.0f Hz", out->width(), out->height(), out->name().c_str(), out->refresh());
  answer(Start::Ready, "");

  auto shrunk = std::chrono::steady_clock::now() - std::chrono::hours(1);
  bool wanted = true;  // the first picture is black and covers the desktop while the stream loads
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      if (!wanted) changed_.wait_for(lock, std::chrono::milliseconds(100), [this] { return wake_ || quit_; });
      if (quit_) break;
      wake_ = false;
    }
    if (mpv_render_context_update(render) & MPV_RENDER_UPDATE_FRAME) wanted = true;
    if (out->idle()) wanted = true;
    if (short_of_memory_.exchange(false) && std::chrono::steady_clock::now() - shrunk > std::chrono::seconds(3)) {
      shrunk = std::chrono::steady_clock::now();
      if (out->smaller()) {
        log::warn("player: graphics memory is short, HDMI window now %dx%d, %s", out->width(), out->height(), out->name().c_str());
        wanted = true;
      }
    }
    if (!out->alive()) {
      log::warn("player: the window on the monitor is gone");
      lost_ = true;
      break;
    }
    if (!wanted) continue;
    tv::Frames::Frame* frame = out->next();
    if (!frame) continue;
    mpv_opengl_fbo fbo{static_cast<int>(frame->fbo), out->width(), out->height(), 0};
    mpv_render_param draw[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (mpv_render_context_render(render, draw) >= 0) {
      out->show(*frame);
      mpv_render_context_report_swap(render);
      ++pictures_;
    }
    wanted = false;
  }
  mpv_render_context_set_update_callback(render, nullptr, nullptr);
  mpv_render_context_free(render);
}

}  // namespace smartzeros::player
