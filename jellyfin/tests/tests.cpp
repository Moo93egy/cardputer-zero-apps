// Unit tests for the parts that crash other clients: JSON from real servers (nulls, wrong types,
// junk), addresses typed by hand, the worker under exceptions. No framework: plain checks.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "core/picture.h"
#include "core/worker.h"
#include "net/jellyfin.h"
#include "net/models.h"
#include "net/url.h"
#include "platform/keys.h"
#include "player/player.h"
#include "store/config.h"

namespace {

int g_failed = 0;
int g_checks = 0;

#define CHECK(cond)                                                       \
  do {                                                                    \
    ++g_checks;                                                           \
    if (!(cond)) {                                                        \
      ++g_failed;                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                     \
  } while (0)

using namespace finch;

void test_items_parsing() {
  // Nulls everywhere, numbers as floats, missing fields, wrong types.
  const std::string body = R"({"Items":[
    {"Id":"1","Name":null,"Type":"Movie","ProductionYear":null,"RunTimeTicks":7.2e10,"UserData":null},
    {"Id":"2","Name":"Ep","Type":"Episode","IndexNumber":"3","ParentIndexNumber":2,"SeriesName":"S",
     "UserData":{"PlaybackPositionTicks":12345,"Played":"yes"}},
    {"Name":"no id, skipped"},
    42, null, "x",
    {"Id":"3","Name":"Big","Type":"Audio","IndexNumber":99999999999999,"Artists":[null,"A",5]}
  ],"TotalRecordCount":null})";
  auto r = jf::parse_items(body);
  CHECK(r.ok());
  CHECK(r.value.items.size() == 3);
  CHECK(r.value.items[0].name.empty());
  CHECK(r.value.items[0].runtime_ticks == 72000000000LL);
  CHECK(r.value.items[1].index_number == -1);  // "3" is a string: ignored
  CHECK(r.value.items[1].parent_index_number == 2);
  CHECK(r.value.items[1].user.position_ticks == 12345);
  CHECK(!r.value.items[1].user.played);
  CHECK(r.value.items[2].index_number == -1);  // out of int range: ignored
  CHECK(r.value.items[2].artists.size() == 1);
  CHECK(r.value.total == 3);

  CHECK(jf::parse_items("[]").ok());
  CHECK(!jf::parse_items("").ok());
  CHECK(!jf::parse_items("<html>502 Bad Gateway</html>").ok());
  CHECK(!jf::parse_items("{\"Items\":{}}").ok());
  CHECK(!jf::parse_items("null").ok());
  CHECK(!jf::parse_auth("{\"AccessToken\":null}").ok());
  CHECK(jf::parse_auth(R"({"AccessToken":"t","User":{"Id":"u","Name":"n"}})").ok());
  CHECK(!jf::parse_public_info("{}").ok());
  CHECK(jf::parse_public_info(R"({"Id":"x","ServerName":"S","Version":"10.10.0"})").ok());
  CHECK(!jf::parse_playback_info(R"({"MediaSources":[]})").ok());
  auto pb = jf::parse_playback_info(
      R"({"PlaySessionId":"p","MediaSources":[{"Id":"m","MediaStreams":[{"Type":"Audio","Index":1},{"Type":"Subtitle","Index":null},{"Type":"Subtitle","Index":3,"Language":"eng"}]}]})");
  CHECK(pb.ok() && pb.value.audio.size() == 1 && pb.value.subtitles.size() == 1);
  CHECK(pb.ok() && pb.value.subtitles[0].label == "eng");
}

void test_fuzz_parsers() {
  // Random bytes and random mutations of a valid body must never throw or crash.
  std::mt19937 rng(7);
  const std::string seed = R"({"Items":[{"Id":"1","Name":"A","Type":"Movie","UserData":{"Played":true}}],"TotalRecordCount":1})";
  for (int i = 0; i < 20000; ++i) {
    std::string s = seed;
    const int edits = 1 + static_cast<int>(rng() % 6);
    for (int e = 0; e < edits; ++e) {
      const size_t at = rng() % s.size();
      switch (rng() % 3) {
        case 0: s[at] = static_cast<char>(rng() % 256); break;
        case 1: s.erase(at, 1 + rng() % 4); break;
        default: s.insert(at, 1, "{}[]\",:0n"[rng() % 9]); break;
      }
      if (s.empty()) s = "{";
    }
    (void)jf::parse_items(s);
    (void)jf::parse_item(s);
    (void)jf::parse_auth(s);
    (void)jf::parse_playback_info(s);
    (void)jf::parse_quick_connect(s);
  }
  CHECK(true);
}

void test_addresses() {
  auto c = net::candidate_addresses("192.168.1.5");
  CHECK(!c.empty() && c[0] == "http://192.168.1.5:8096");
  c = net::candidate_addresses("  jf.example.com/ ");
  CHECK(!c.empty() && c[0] == "https://jf.example.com");
  c = net::candidate_addresses("https://example.com/jellyfin/web/index.html#!/home.html");
  CHECK(!c.empty() && c[0] == "https://example.com/jellyfin");
  c = net::candidate_addresses("nas:8096");
  CHECK(!c.empty() && c[0] == "http://nas:8096");
  CHECK(net::candidate_addresses("host:99999999999999999999").empty());  // stoi would throw here
  CHECK(net::candidate_addresses("host:abc").empty());
  CHECK(net::candidate_addresses("").empty());
  CHECK(net::candidate_addresses("bad host name!").empty());
  CHECK(net::candidate_addresses("%zz%").empty());
  CHECK(!net::parse_port("0"));
  CHECK(net::parse_port("65535") == 65535);
  CHECK(net::url_encode("a b&c") == "a%20b%26c");
}

void test_format() {
  CHECK(jf::format_ticks(0) == "0:00");
  CHECK(jf::format_ticks(65LL * 10000000) == "1:05");
  CHECK(jf::format_ticks(3723LL * 10000000) == "1:02:03");
  CHECK(jf::format_ticks(-5) == "0:00");
  jf::Item ep;
  ep.type = "Episode";
  ep.series_name = "Dark";
  ep.parent_index_number = 1;
  ep.index_number = 2;
  CHECK(jf::subtitle_line(ep).find("S1 E2") != std::string::npos);
}

void test_worker() {
  Worker w("test");
  auto alive = Worker::make_alive();
  int got = 0;
  w.run(alive, [] { return 41; }, [&](int v) { got = v + 1; });
  w.run(alive, []() -> int { throw std::runtime_error("boom"); }, [&](int) { got = -1; });  // must not crash
  w.run(alive, [] { return 1; }, [&](int) { throw std::runtime_error("handler boom"); });
  auto dead = Worker::make_alive();
  w.run(dead, [] { return 5; }, [&](int) { got = -2; });
  *dead = false;
  for (int i = 0; i < 200 && w.busy(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    w.pump();
  }
  CHECK(got == 42);
  CHECK(!w.busy());
}

void test_keys() {
  using finch::ui::Key;
  CHECK(finch::ui::map_evdev_key(30, false).ch == 'a');
  CHECK(finch::ui::map_evdev_key(30, true).ch == 'A');
  CHECK(finch::ui::map_evdev_key(26, false, finch::ui::KeyLayout::Cp0).ch == '!');
  CHECK(finch::ui::map_evdev_key(103, false).key == Key::Up);
  CHECK(finch::ui::map_evdev_key(9999, false).key == Key::None);
  CHECK(finch::ui::translate_navigation_key({Key::Char, 'f', false}).key == Key::Up);
}

void test_config() {
  char tmpl[] = "/tmp/finch_test_XXXXXX";
  const std::string dir = mkdtemp(tmpl);
  bool damaged = true;
  auto c = store::load(dir, &damaged);
  CHECK(!damaged && c.server_url.empty());
  c.server_url = "http://x";
  c.token = "t\"\n\xff";  // odd bytes must not break saving
  c.user_id = "u";
  CHECK(store::save(dir, c));
  auto back = store::load(dir, &damaged);
  CHECK(!damaged && back.server_url == "http://x" && back.signed_in());
  FILE* f = std::fopen((dir + "/config.json").c_str(), "w");
  std::fputs("{\"server_url\": 5, broken", f);
  std::fclose(f);
  back = store::load(dir, &damaged);
  CHECK(damaged && back.server_url.empty());
  // Output settings survive a save; out-of-range values fall back to the defaults.
  store::Config o;
  o.output = store::Output::Hdmi;
  o.hdmi_quality = store::HdmiQuality::P1080;
  o.hdmi_sound_on_monitor = false;
  CHECK(store::save(dir, o));
  back = store::load(dir, &damaged);
  CHECK(back.output == store::Output::Hdmi && back.hdmi_quality == store::HdmiQuality::P1080 && !back.hdmi_sound_on_monitor);
  f = std::fopen((dir + "/config.json").c_str(), "w");
  std::fputs("{\"output\": 9, \"hdmi_quality\": \"x\"}", f);
  std::fclose(f);
  back = store::load(dir, &damaged);
  CHECK(back.output == store::Output::Auto && back.hdmi_quality == store::HdmiQuality::P720 && back.hdmi_sound_on_monitor);
  if (std::system(("rm -rf " + dir).c_str()) != 0) std::fprintf(stderr, "cleanup failed\n");
}

// A transport that answers with garbage: the client must turn it into errors, never crash.
class JunkHttp : public net::Http {
 public:
  net::HttpResponse send(const net::HttpRequest& r) override {
    ++calls;
    if (r.url.find("/System/Info/Public") != std::string::npos) return {200, "{\"Id\":", "", ""};
    if (r.url.find("/UserViews") != std::string::npos) return {404, "", "", ""};
    if (r.url.find("/Views") != std::string::npos) return {200, "[1,2,{\"Id\":\"v\"}]", "", ""};
    if (r.url.find("PlaybackInfo") != std::string::npos) return {500, "oops", "", ""};
    return {0, "", "timeout", ""};
  }
  std::atomic<int> calls{0};
};

void test_client_with_junk() {
  JunkHttp http;
  jf::Client c(http, jf::ClientInfo{}, "http://x/");
  c.set_session({"tok", "uid", "n"});
  CHECK(!c.public_info().ok());
  auto v = c.views();  // modern 404 -> legacy route
  CHECK(v.ok() && v.value.items.size() == 1);
  auto pb = c.playback_info("item");  // falls back to defaults
  CHECK(pb.ok() && pb.value.media_source_id == "item" && !pb.value.play_session_id.empty());
  auto items = c.items(jf::ItemQuery{});
  CHECK(!items.ok() && items.error.kind == jf::ErrorKind::Network);
  CHECK(c.auth_header().find("Token=\"tok\"") != std::string::npos);
  jf::Item it;
  it.id = "a b";
  CHECK(c.audio_url(it, "ps", jf::StreamOptions{}).find("/Audio/a%20b/universal") != std::string::npos);
}

void test_pictures() {
  // A 60x30 JPEG: left half red, right half blue. Fit into 20x20 (centre crop) keeps both halves.
  std::vector<uint8_t> rgb(60 * 30 * 3);
  for (int y = 0; y < 30; ++y) {
    for (int x = 0; x < 60; ++x) {
      uint8_t* p = &rgb[(y * 60 + x) * 3];
      p[0] = x < 30 ? 255 : 0;
      p[2] = x < 30 ? 0 : 255;
    }
  }
  const std::string jpg = picture::encode_jpeg(rgb, 60, 30);
  CHECK(jpg.size() > 100);
  std::vector<uint16_t> out;
  CHECK(picture::decode_fit(jpg, 20, 20, out) && out.size() == 400);
  CHECK((out[10 * 20 + 2] >> 11) > 25);         // left: red
  CHECK((out[10 * 20 + 17] & 0x1F) > 25);       // right: blue
  CHECK(picture::decode_fit(jpg, 200, 100, out) && out.size() == 20000);  // upscale works too
  // Junk, truncated and absurd sizes are refused, never crash.
  CHECK(!picture::decode_fit("", 10, 10, out));
  CHECK(!picture::decode_fit("<html>404</html>", 10, 10, out));
  CHECK(!picture::decode_fit(jpg.substr(0, jpg.size() / 3) + std::string(16, '\0'), 10, 10, out) || out.size() == 100);
  CHECK(!picture::decode_fit(jpg, 0, 10, out));
  std::mt19937 rng(7);
  int survived = 0;
  for (int i = 0; i < 300; ++i) {
    std::string bad = jpg;
    for (int k = 0; k < 6; ++k) bad[rng() % bad.size()] = static_cast<char>(rng());
    picture::decode_fit(bad, 24, 36, out);
    ++survived;
  }
  CHECK(survived == 300);
}

void test_artwork_choice() {
  jf::Item ep;
  ep.id = "e";
  ep.type = "Episode";
  ep.series_id = "s";
  ep.series_primary_tag = "sp";
  ep.parent_backdrop_id = "s";
  ep.parent_backdrop_tag = "sb";
  CHECK(jf::poster_ref(ep).item_id == "s");          // no own poster: the show's
  CHECK(jf::landscape_ref(ep).type == "Backdrop");   // no still: the show's backdrop
  ep.primary_tag = "ep";
  CHECK(jf::landscape_ref(ep).item_id == "e" && jf::landscape_ref(ep).type == "Primary");  // the still
  jf::Item m;
  m.id = "m";
  m.type = "Movie";
  CHECK(!jf::poster_ref(m).valid() && !jf::backdrop_ref(m).valid());
  m.primary_tag = "p";
  m.backdrop_tag = "b";
  m.year = 2019;
  m.runtime_ticks = 112LL * 600000000LL;
  m.community_rating = 7.84;
  m.official_rating = "PG-13";
  CHECK(jf::backdrop_ref(m).type == "Backdrop");
  CHECK(jf::info_line(m) == "2019 \xC2\xB7 PG-13 \xC2\xB7 1h 52m \xC2\xB7 \xE2\x98\x85 7.8");
  auto r = jf::parse_items(R"({"Items":[{"Id":"x","ImageTags":{"Primary":"t1","Thumb":null},"BackdropImageTags":[],
    "ParentBackdropImageTags":["pb"],"ParentBackdropItemId":"px","Genres":["A",5,"B"],"CommunityRating":"9",
    "EndDate":"2022-04-08T00:00:00Z"}]})");
  CHECK(r.ok() && r.value.items.size() == 1);
  const jf::Item& x = r.value.items[0];
  CHECK(x.primary_tag == "t1" && x.thumb_tag.empty() && x.backdrop_tag.empty() && x.parent_backdrop_tag == "pb");
  CHECK(x.genres.size() == 2 && x.community_rating == 0 && x.end_year == 2022);
}

void test_hdmi_detect() {
  char tmpl[] = "/tmp/finch_drm_XXXXXX";
  const std::string dir = mkdtemp(tmpl);
  player::HdmiConnector c;
  CHECK(!player::find_connected_hdmi(c, dir));
  auto make = [&dir](const std::string& name, const char* status, const char* modes) {
    if (std::system(("mkdir -p " + dir + "/" + name).c_str()) != 0) return;
    FILE* f = std::fopen((dir + "/" + name + "/status").c_str(), "w");
    std::fputs(status, f);
    std::fclose(f);
    f = std::fopen((dir + "/" + name + "/modes").c_str(), "w");
    std::fputs(modes, f);
    std::fclose(f);
  };
  make("card0-Composite-1", "connected\n", "720x480\n");
  make("card0-HDMI-A-1", "disconnected\n", "");
  CHECK(!player::find_connected_hdmi(c, dir));
  make("card1-HDMI-A-2", "connected\n", "1920x1080\n1280x720\n");
  CHECK(player::find_connected_hdmi(c, dir) && c.device == "/dev/dri/card1" && c.connector == "HDMI-A-2" &&
        c.best_mode == "1920x1080");
  if (std::system(("rm -rf " + dir).c_str()) != 0) std::fprintf(stderr, "cleanup failed\n");
}

void test_desktop_detect() {
  char t1[] = "/tmp/finch_run_XXXXXX";
  char t2[] = "/tmp/finch_x11_XXXXXX";
  const std::string run = mkdtemp(t1), x11 = mkdtemp(t2);
  setenv("FINCH_RUNTIME_DIR", run.c_str(), 1);
  setenv("FINCH_X11_DIR", x11.c_str(), 1);
  player::DesktopSession d;
  CHECK(!player::find_desktop_session(d));
  // A plain file named like a socket, and a lock file, are not a desktop.
  FILE* f = std::fopen((run + "/wayland-0.lock").c_str(), "w");
  std::fclose(f);
  f = std::fopen((run + "/wayland-1").c_str(), "w");
  std::fclose(f);
  CHECK(!player::find_desktop_session(d));
  f = std::fopen((x11 + "/X0").c_str(), "w");
  std::fclose(f);
  CHECK(player::find_desktop_session(d) && d.wayland_display.empty() && d.x11_display == ":0");
  // A real Wayland socket wins.
  const std::string sock = run + "/wayland-0";
  const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock.c_str());
  CHECK(fd >= 0 && bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
  CHECK(player::find_desktop_session(d) && d.wayland_display == "wayland-0" && d.x11_display == ":0" && d.runtime_dir == run);
  // Two sockets (the device had wayland-0 and wayland-1): both are kept, lowest first.
  std::remove((run + "/wayland-1").c_str());
  const int fd2 = socket(AF_UNIX, SOCK_STREAM, 0);
  sockaddr_un addr2{};
  addr2.sun_family = AF_UNIX;
  std::snprintf(addr2.sun_path, sizeof(addr2.sun_path), "%s", (run + "/wayland-1").c_str());
  CHECK(fd2 >= 0 && bind(fd2, reinterpret_cast<sockaddr*>(&addr2), sizeof(addr2)) == 0);
  CHECK(player::find_desktop_session(d) && d.wayland_displays.size() == 2 && d.wayland_displays[0] == "wayland-0" &&
        d.wayland_displays[1] == "wayland-1" && d.x11_displays.size() == 1);
  close(fd2);
  close(fd);
  unsetenv("FINCH_RUNTIME_DIR");
  unsetenv("FINCH_X11_DIR");
  if (std::system(("rm -rf " + run + " " + x11).c_str()) != 0) std::fprintf(stderr, "cleanup failed\n");
}

void test_hdmi_stream_url() {
  JunkHttp http;
  jf::Client c(http, jf::ClientInfo{}, "http://x");
  c.set_session({"tok", "uid", "n"});
  jf::Item it;
  it.id = "v";
  jf::PlaybackInfo pb;
  pb.media_source_id = "v";
  pb.play_session_id = "ps";
  jf::StreamOptions o;
  o.max_width = 1920;
  o.max_height = 1080;
  o.max_framerate = 30;
  o.h264_level = 41;
  o.video_bitrate = 8000000;
  const std::string u = c.video_url(it, pb, o);
  CHECK(u.find("MaxWidth=1920") != std::string::npos && u.find("MaxHeight=1080") != std::string::npos);
  CHECK(u.find("MaxFramerate=30") != std::string::npos && u.find("h264-level=41") != std::string::npos);
  CHECK(u.find("VideoBitrate=8000000") != std::string::npos);
  CHECK(c.video_url(it, pb, jf::StreamOptions{}).find("MaxHeight") == std::string::npos);  // LCD: unchanged
}

}  // namespace

int main() {
  test_pictures();
  test_artwork_choice();
  test_hdmi_detect();
  test_hdmi_stream_url();
  test_desktop_detect();
  test_items_parsing();
  test_fuzz_parsers();
  test_addresses();
  test_format();
  test_worker();
  test_keys();
  test_config();
  test_client_with_junk();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
