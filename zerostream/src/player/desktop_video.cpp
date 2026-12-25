#include "player/desktop_video.h"

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>

#include "core/log.h"
#include "tv/window.h"

namespace zerostream::player {

void DesktopVideo::open(const std::vector<std::string>& sockets, bool plain) {
  if (thread_.joinable()) return;
  start_plain_ = plain;
  plain_ = plain;
  state_ = State::Opening;
  error_.clear();
  wanted_ = attached_ = nullptr;
  wake_ = quit_ = taking_ = false;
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
  changed_.wait(lock, [this] { return !attached_ && !taking_; });  // the thread lets go before it ends, too
}

void DesktopVideo::run(std::vector<std::string> sockets) {
  std::string error;
  const char* how = std::getenv("ZEROSTREAM_HDMI_WINDOW");  // "plain": never use the 3D chip
  plain_ = start_plain_ || (how && std::strcmp(how, "plain") == 0);
  picture_track_ = 0;
  try {
    for (;;) {
      const End end = plain_ || tv::start_gl(error) ? draw(sockets, error) : End::NoWindow;
      if (!plain_) tv::stop_gl();
      if (plain_ || end == End::Over) break;
      log::warn("player: the 3D chip cannot draw on the monitor (%s), the processor does it", error.c_str());
      plain_ = true;
    }
  } catch (const std::exception& e) {
    error = e.what();
    if (!plain_) tv::stop_gl();
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (error_.empty()) error_ = error;
  state_ = State::Lost;
  attached_ = nullptr;
  taking_ = false;
  changed_.notify_all();
}

// Lets go of the old player and takes the wanted one.
mpv_render_context* DesktopVideo::follow(mpv_render_context* render) {
  mpv_handle* wanted;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (wanted_ == attached_) return render;
    wanted = wanted_;
    taking_ = wanted != nullptr;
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
    mpv_render_param chip[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
                               {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                               {MPV_RENDER_PARAM_INVALID, nullptr}};
    mpv_render_param processor[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    mpv_render_param* params = plain_ ? processor : chip;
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
    // Taking away the old way to draw switched the picture off.
    if (int64_t track = picture_track_; track > 0) mpv_set_property_async(wanted, 0, "vid", MPV_FORMAT_INT64, &track);
    picture_track_ = 0;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  attached_ = render ? wanted : nullptr;
  taking_ = false;
  if (rc < 0) {
    error_ = std::string("mpv cannot draw: ") + mpv_error_string(rc);
    if (plain_) wanted_ = nullptr;  // else the processor tries next
  }
  changed_.notify_all();
  return render;
}

DesktopVideo::End DesktopVideo::draw(const std::vector<std::string>& sockets, std::string& error) {
  error = "no desktop";
  std::unique_ptr<tv::Output> out;
  for (const std::string& s : sockets) {
    if ((out = tv::open_wayland(s, plain_, error))) break;
  }
  if (!out) return End::NoWindow;
  error.clear();
  log::info("player: HDMI window %dx%d, %s, %.0f Hz", out->width(), out->height(), out->name().c_str(), out->refresh());
  {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = State::Open;
    changed_.notify_all();
  }

  End end = End::Over;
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
    if (!render && !plain_) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (wanted_ && !quit_) {  // mpv cannot use the chip
        error = error_;
        error_.clear();
        end = End::NoMemory;
        break;
      }
    }
    if (render && (mpv_render_context_update(render) & MPV_RENDER_UPDATE_FRAME)) draw = true;
    if (out->idle()) draw = true;
    if (short_of_memory_.exchange(false) && std::chrono::steady_clock::now() - shrunk > std::chrono::seconds(3)) {
      shrunk = std::chrono::steady_clock::now();
      if (out->smaller()) {
        log::warn("player: too much for the Zero, HDMI window now %dx%d, %s", out->width(), out->height(), out->name().c_str());
        draw = true;
      } else if (!plain_ && render) {
        error = "graphics memory is short";
        end = End::NoMemory;
        break;
      }
    }
    if (!out->alive()) {
      log::warn("player: the window on the monitor is gone");
      break;
    }
    if (!draw) continue;
    tv::Frames::Frame* frame = out->next();
    if (!frame) continue;
    if (plain_) {
      const size_t stride = out->stride();
      if (render) {
        int size[] = {out->width(), out->height()};
        size_t step = stride;
        mpv_render_param params[] = {{MPV_RENDER_PARAM_SW_SIZE, size},
                                     {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("bgr0")},
                                     {MPV_RENDER_PARAM_SW_STRIDE, &step},
                                     {MPV_RENDER_PARAM_SW_POINTER, frame->pixels},
                                     {MPV_RENDER_PARAM_INVALID, nullptr}};
        if (mpv_render_context_render(render, params) >= 0) {
          out->show(*frame);
          mpv_render_context_report_swap(render);
          ++pictures_;
        }
      } else {
        std::memset(frame->pixels, 0, stride * static_cast<size_t>(out->height()));
        out->show(*frame);
      }
    } else if (render) {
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
    if (int64_t track = 0; end == End::NoMemory && mpv_get_property(attached_, "vid", MPV_FORMAT_INT64, &track) >= 0) picture_track_ = track;
    mpv_render_context_set_update_callback(render, nullptr, nullptr);
    mpv_render_context_free(render);
  }
  std::lock_guard<std::mutex> lock(mutex_);
  attached_ = nullptr;
  if (end == End::Over) state_ = State::Lost;
  changed_.notify_all();
  return end;
}

}  // namespace zerostream::player
