#include "sound.h"

#include <pulse/pulseaudio.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <thread>

namespace tv {
namespace {

struct Search {
  std::string name;
  bool done = false;
};

void on_sink(pa_context*, const pa_sink_info* info, int end, void* data) {
  auto& found = *static_cast<Search*>(data);
  if (end || !info) {
    found.done = true;
    return;
  }
  std::string text = std::string(info->name) + " " + (info->description ? info->description : "");
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (found.name.empty() && text.find("hdmi") != std::string::npos) found.name = info->name;
}

// Without a sound server: the name of the HDMI sound card for ALSA, e.g. "vc4hdmi".
std::string card() {
  std::ifstream in("/proc/asound/cards");
  std::string line;
  while (std::getline(in, line)) {
    const size_t from = line.find('['), at = line.find("hdmi", from), end = line.find_first_of(" ]", at);
    if (from != std::string::npos && at != std::string::npos && at < line.find(']')) return line.substr(from + 1, end - from - 1);
  }
  return "";
}

}  // namespace

std::string find_sound() {
  Search search;
  bool server = false;
  pa_mainloop* loop = pa_mainloop_new();
  pa_context* context = pa_context_new(pa_mainloop_get_api(loop), "Retro-Zero TV");
  if (pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) == 0) {
    for (int i = 0; i < 100 && !search.done && PA_CONTEXT_IS_GOOD(pa_context_get_state(context)); ++i) {
      while (pa_mainloop_iterate(loop, 0, nullptr) > 0) {}
      if (!server && pa_context_get_state(context) == PA_CONTEXT_READY) {
        server = true;
        if (pa_operation* op = pa_context_get_sink_info_list(context, on_sink, &search)) pa_operation_unref(op);
      }
      if (!search.done) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    pa_context_disconnect(context);
  }
  pa_context_unref(context);
  pa_mainloop_free(loop);
  if (server) return search.name;
  const std::string name = card();
  return name.empty() ? "" : "alsa:default:CARD=" + name;
}

}  // namespace tv
