#include "player/alsa_monitor.h"

#include <dlfcn.h>

#include <fstream>

#include "core/log.h"

namespace smartzeros::player {

std::string find_alsa_monitor(const std::string& cards_file) {
  std::string card, line;
  std::ifstream in(cards_file);
  while (card.empty() && std::getline(in, line)) {  // " 0 [vc4hdmi        ]: vc4-hdmi - vc4-hdmi"
    const size_t from = line.find('['), end = line.find_first_of(" ]", from);
    if (from == std::string::npos || end == std::string::npos) continue;
    const std::string id = line.substr(from + 1, end - from - 1);
    if (id.find("hdmi") != std::string::npos) card = id;
  }
  if (card.empty()) return "";

  // mpv brings libasound along; loading it here needs no build dependency.
  void* lib = dlopen("libasound.so.2", RTLD_NOW);
  if (!lib) return "";
  using Open = int (*)(void**, const char*, int, int);
  using SetParams = int (*)(void*, int, int, unsigned, unsigned, int, unsigned);
  using Close = int (*)(void*);
  using Error = const char* (*)(int);
  const auto open = reinterpret_cast<Open>(dlsym(lib, "snd_pcm_open"));
  const auto set_params = reinterpret_cast<SetParams>(dlsym(lib, "snd_pcm_set_params"));
  const auto close = reinterpret_cast<Close>(dlsym(lib, "snd_pcm_close"));
  const auto text = reinterpret_cast<Error>(dlsym(lib, "snd_strerror"));
  if (!open || !set_params || !close || !text) return "";
  constexpr int kPlayback = 0, kNonBlock = 1, kS16LE = 2, kInterleaved = 3;
  for (const std::string& name : {"default:CARD=" + card, "sysdefault:CARD=" + card, "plug:SLAVE='hdmi:CARD=" + card + ",DEV=0'",
                                  "plughw:CARD=" + card + ",DEV=0"}) {
    void* pcm = nullptr;
    int rc = open(&pcm, name.c_str(), kPlayback, kNonBlock);
    if (rc >= 0) {
      rc = set_params(pcm, kS16LE, kInterleaved, 2, 48000, 1, 200000);
      close(pcm);
    }
    if (rc >= 0) return name;
    log::info("player: ALSA %s does not open: %s", name.c_str(), text(rc));
  }
  return "";
}

}  // namespace smartzeros::player
