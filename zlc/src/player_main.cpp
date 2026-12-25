// zlc-player: everything that needs libmpv. ZLC starts it to play, and to read pictures and facts from files.
#include <mpv/client.h>
#include <mpv/render.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "core/log.h"
#include "core/picture.h"
#include "media/files.h"
#include "store/config.h"
#include "video/player.h"

namespace zlc::media {
namespace {

// Writes <base>.json and, with a picture, <base>.jpg.
int probe_main(const std::string& path, const std::string& base) {
  setpriority(PRIO_PROCESS, 0, 10);
  signal(SIGPIPE, SIG_IGN);
  alarm(24);
  mpv_handle* m = mpv_create();
  if (!m) return 1;
  const std::pair<const char*, const char*> options[] = {
      {"config", "no"}, {"terminal", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"idle", "yes"}, {"vo", "libmpv"},
      {"ao", "null"}, {"aid", "no"}, {"sid", "no"}, {"pause", "yes"}, {"hr-seek", "no"}, {"hwdec", "no"},
      {"vd-lavc-threads", "2"}, {"vd-lavc-fast", "yes"}, {"vd-lavc-skiploopfilter", "all"},
      {"demuxer-max-bytes", "8MiB"}, {"demuxer-readahead-secs", "0"}, {"sws-fast", "yes"}, {"osd-level", "0"},
      {"vf", "scale=w=192:h=192:force_original_aspect_ratio=decrease:force_divisible_by=2"}};
  for (const auto& [name, value] : options) mpv_set_option_string(m, name, value);
  // Past the black first seconds. A cover has only the one picture, at 0.
  mpv_set_option_string(m, "start", kind_of(path) == Kind::Audio ? "0" : "12%");
  if (mpv_initialize(m) < 0) return 1;
  mpv_render_param sw[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)}, {MPV_RENDER_PARAM_INVALID, nullptr}};
  mpv_render_context* render = nullptr;
  if (mpv_render_context_create(&render, m, sw) < 0) return 1;
  const char* load[] = {"loadfile", path.c_str(), nullptr};
  mpv_command(m, load);

  const auto text = [m](const char* name) {
    char* v = mpv_get_property_string(m, name);
    std::string s = v ? v : "";
    if (v) mpv_free(v);
    return s;
  };
  nlohmann::json out = nlohmann::json::object();
  bool loaded = false, ended = false, shown = false, has_picture = false, frame = false;
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (!ended && !shown && std::chrono::steady_clock::now() < until) {
    const mpv_event* e = mpv_wait_event(m, 0.02);
    if (e->event_id == MPV_EVENT_END_FILE || e->event_id == MPV_EVENT_SHUTDOWN) ended = true;
    if (e->event_id == MPV_EVENT_FILE_LOADED) {
      loaded = true;
      double d = 0;
      if (mpv_get_property(m, "duration", MPV_FORMAT_DOUBLE, &d) >= 0) out["duration"] = d;
      out["title"] = text("metadata/by-key/title");
      out["artist"] = text("metadata/by-key/artist");
      if (out["artist"] == "") out["artist"] = text("metadata/by-key/album_artist");
      out["album"] = text("metadata/by-key/album");
      int64_t vid = 0;
      has_picture = mpv_get_property(m, "vid", MPV_FORMAT_INT64, &vid) >= 0 && vid > 0;
      if (!has_picture) break;
    }
    // While we ask mpv for a property it may wait for us to draw, give up and count the frame as shown. The flag is
    // then gone, but the picture is still there to draw once playback has "started".
    frame = frame || e->event_id == MPV_EVENT_PLAYBACK_RESTART || (mpv_render_context_update(render) & MPV_RENDER_UPDATE_FRAME);
    if (!frame) continue;
    int64_t dw = 0, dh = 0;
    if (mpv_get_property(m, "dwidth", MPV_FORMAT_INT64, &dw) < 0 || mpv_get_property(m, "dheight", MPV_FORMAT_INT64, &dh) < 0 || dw <= 0 || dh <= 0) continue;
    const double by = std::min(1.0, 192.0 / static_cast<double>(std::max(dw, dh)));
    w = std::max(8, static_cast<int>(static_cast<double>(dw) * by) & ~1);
    h = std::max(8, static_cast<int>(static_cast<double>(dh) * by) & ~1);
    size_t stride = static_cast<size_t>(w) * 4;
    std::vector<uint8_t> px(stride * static_cast<size_t>(h));
    int size[2] = {w, h};
    mpv_render_param p[] = {{MPV_RENDER_PARAM_SW_SIZE, size}, {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("rgb0")},
                            {MPV_RENDER_PARAM_SW_STRIDE, &stride}, {MPV_RENDER_PARAM_SW_POINTER, px.data()}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (mpv_render_context_render(render, p) < 0) continue;
    for (size_t i = 0; i < px.size(); i += 4) rgb.insert(rgb.end(), {px[i], px[i + 1], px[i + 2]});
    shown = true;
  }
  if (loaded) {
    int64_t v = 0;
    if (shown && text("current-tracks/video/albumart") != "yes") {
      if (mpv_get_property(m, "current-tracks/video/demux-w", MPV_FORMAT_INT64, &v) >= 0) out["width"] = v;
      if (mpv_get_property(m, "current-tracks/video/demux-h", MPV_FORMAT_INT64, &v) >= 0) out["height"] = v;
    }
    if (shown) {
      const std::string jpeg = picture::encode_jpeg(rgb, w, h, 82);
      std::ofstream f(base + ".jpg", std::ios::binary);
      f.write(jpeg.data(), static_cast<long>(jpeg.size()));
      f.close();
      out["picture"] = static_cast<bool>(f);
    }
    const std::string tmp = base + ".tmp";
    std::ofstream(tmp) << out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    std::rename(tmp.c_str(), (base + ".json").c_str());
  }
  _exit(loaded ? 0 : 1);  // nothing to tidy up that the system does not do faster
}

}  // namespace
}  // namespace zlc::media

int main(int argc, char** argv) {
  if (argc == 4 && std::strcmp(argv[1], "--probe") == 0) return zlc::media::probe_main(argv[2], argv[3]);
  if (argc == 4 && std::strcmp(argv[1], "--player") == 0) {
    zlc::log::open(zlc::store::config_dir());
    return zlc::player::player_main(std::atoi(argv[2]), std::atoi(argv[3]));
  }
  return std::fputs("part of ZLC, started by it\n", stderr), 2;
}
