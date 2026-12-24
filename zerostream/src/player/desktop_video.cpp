#include "player/desktop_video.h"

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>

#include <chrono>
#include <exception>
#include <memory>

#include "core/log.h"
#include "tv/window.h"

namespace zerostream::player {

void DesktopVideo::open(const std::vector<std::string>& sockets) {
  if (thread_.joinable()) return;
  state_ = State::Opening;
  error_.clear();
  wanted_ = attached_ = nullptr;
  wake_ = quit_ = false;
  short_of_memory_ = false;
  thread_ = std::thread(&DesktopVideo::run, this, sockets);
}

bool DesktopVideo::wait(std::string& error) {
  std::unique_lock<std::mutex> lock(mutex_);
  changed_.wait(lock, [this] { return state_ != State::Opening; });
  if (state_ != State::Open) error = error_;
  return state_ == State::Open;
}

bool DesktopVideo::is_open() {
  std::lock_guard<std::mutex> lock(mutex_);
  return state_ == State::Open;
}

bool DesktopVideo::lost() {
  std::lock_guard<std::mutex> lock(mutex_);
  return state_ == State::Lost;
}

void DesktopVideo::close() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    quit_ = true;
  }
  changed_.notify_all();
  thread_.join();
  state_ = State::Closed;
}

bool DesktopVideo::attach(mpv_handle* mpv, std::string& error) {
  std::unique_lock<std::mutex> lock(mutex_);
  pictures_ = 0;
  error_.clear();
  wanted_ = mpv;
  changed_.notify_all();
  changed_.wait(lock, [&] { return attached_ == mpv || wanted_ != mpv || state_ != State::Open; });
  if (attached_ == mpv) return true;
  error = error_.empty() ? "the window on the monitor is gone" : error_;
  return false;
}

void DesktopVideo::detach() {
  std::unique_lock<std::mutex> lock(mutex_);
  wanted_ = nullptr;
  changed_.notify_all();
  changed_.wait(lock, [this] { return !attached_; });  // the thread lets go before it ends, too
}

void DesktopVideo::run(std::vector<std::string> sockets) {
  std::string error;
  try {
    if (tv::start_gl(error)) draw(sockets, error);
  } catch (const std::exception& e) {
    error = e.what();
  }
  tv::stop_gl();
  std::lock_guard<std::mutex> lock(mutex_);
  if (error_.empty()) error_ = error;
  state_ = State::Lost;
  changed_.notify_all();
}

// Lets go of the old player and takes the wanted one.
mpv_render_context* DesktopVideo::follow(mpv_render_context* render) {
  mpv_handle* wanted;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (wanted_ == attached_) return render;
    wanted = wanted_;
  }
  // Without the lock: mpv calls back into us while it frees and creates.
  if (render) {
    mpv_render_context_set_update_callback(render, nullptr, nullptr);
    mpv_render_context_free(render);
    render = nullptr;
  }
  int rc = 0;
  if (wanted) {
    mpv_opengl_init_params gl{[](void*, const char* name) { return reinterpret_cast<void*>(tv::eglGetProcAddress(name)); }, nullptr};
    mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
                                 {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                                 {MPV_RENDER_PARAM_INVALID, nullptr}};
    rc = mpv_render_context_create(&render, wanted, params);
    if (rc < 0) render = nullptr;
  }
  if (render) {
    mpv_render_context_set_update_callback(
        render,
        [](void* self) {
          auto* v = static_cast<DesktopVideo*>(self);
          std::lock_guard<std::mutex> lock(v->mutex_);
          v->wake_ = true;
          v->changed_.notify_all();
        },
        this);
  }
  std::lock_guard<std::mutex> lock(mutex_);
  attached_ = render ? wanted : nullptr;
  if (rc < 0) {
    error_ = std::string("mpv cannot draw: ") + mpv_error_string(rc);
    wanted_ = nullptr;
  }
  changed_.notify_all();
  return render;
}

void DesktopVideo::draw(const std::vector<std::string>& sockets, std::string& error) {
  error = "no desktop";
  std::unique_ptr<tv::Output> out;
  for (const std::string& s : sockets) {
    if ((out = tv::open_wayland(s, error))) break;
  }
  if (!out) return;
  error.clear();
  log::info("player: HDMI window %dx%d, %s, %.0f Hz", out->width(), out->height(), out->name().c_str(), out->refresh());
  {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = State::Open;
    changed_.notify_all();
  }

  mpv_render_context* render = nullptr;
  auto shrunk = std::chrono::steady_clock::now() - std::chrono::hours(1);
  bool draw = true;  // a black picture first
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      if (!draw) changed_.wait_for(lock, std::chrono::milliseconds(100), [this] { return wake_ || quit_ || wanted_ != attached_; });
      if (quit_) break;
      wake_ = false;
    }
    mpv_render_context* before = render;
    render = follow(render);
    if (render != before) draw = true;
    if (render && (mpv_render_context_update(render) & MPV_RENDER_UPDATE_FRAME)) draw = true;
    if (out->idle()) draw = true;
    if (short_of_memory_.exchange(false) && std::chrono::steady_clock::now() - shrunk > std::chrono::seconds(3)) {
      shrunk = std::chrono::steady_clock::now();
      if (out->smaller()) {
        log::warn("player: graphics memory is short, HDMI window now %dx%d, %s", out->width(), out->height(), out->name().c_str());
        draw = true;
      }
    }
    if (!out->alive()) {
      log::warn("player: the window on the monitor is gone");
      break;
    }
    if (!draw) continue;
    tv::Frames::Frame* frame = out->next();
    if (!frame) continue;
    if (render) {
      mpv_opengl_fbo fbo{static_cast<int>(frame->fbo), out->width(), out->height(), 0};
      mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo}, {MPV_RENDER_PARAM_INVALID, nullptr}};
      if (mpv_render_context_render(render, params) >= 0) {
        out->show(*frame);
        mpv_render_context_report_swap(render);
        ++pictures_;
      }
    } else {
      tv::glBindFramebuffer(GL_FRAMEBUFFER, frame->fbo);
      tv::glClearColor(0, 0, 0, 1);
      tv::glClear(GL_COLOR_BUFFER_BIT);
      out->show(*frame);
    }
    draw = false;
  }
  if (render) {
    mpv_render_context_set_update_callback(render, nullptr, nullptr);
    mpv_render_context_free(render);
  }
  std::lock_guard<std::mutex> lock(mutex_);
  state_ = State::Lost;
  attached_ = nullptr;
  changed_.notify_all();
}

}  // namespace zerostream::player
