// Unit tests for what other people write: repositories, lists of extensions, the answers of the
// extension host and of the Internet Archive. No framework: plain checks.
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>

#include "core/picture.h"
#include "core/worker.h"
#include "ext/repository.h"
#include "ext/sha256.h"
#include "media/models.h"
#include "net/phone_page.h"
#include "net/url.h"
#include "platform/keys.h"
#include "video/player.h"
#include "source/archive.h"
#include "source/catalog.h"
#include "source/extension.h"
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

using namespace cszr;
using media::Kind;
namespace fs = std::filesystem;


std::string temp_dir(const char* name) {
  const std::string d = (fs::temp_directory_path() / (std::string("cloudstream-zr-test-") + name + std::to_string(getpid()))).string();
  fs::remove_all(d);
  fs::create_directories(d);
  return d;
}

// Answers from a table.
class MapHttp : public net::Http {
 public:
  std::map<std::string, std::string> pages;
  std::map<std::string, std::string> redirects;
  net::HttpResponse send(const net::HttpRequest& r) override {
    net::HttpResponse a;
    std::string url = r.url;
    if (auto to = redirects.find(url); to != redirects.end()) url = to->second;
    a.effective_url = url;
    auto it = pages.find(url);
    a.status = it == pages.end() ? 404 : 200;
    if (it != pages.end()) a.body = it->second;
    return a;
  }
};

class TestHost : public ext::Host {
 public:
  TestHost() : Host("/nonexistent") {}
  json answer;
  void set_jars(std::vector<std::string>) override {}
  media::Result<json> loaded() override { return media::Result<json>::of(answer); }
  media::Result<json> request(json, int) override { return media::Result<json>::of(answer); }
};

void test_sha256() {
  CHECK(ext::sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(ext::sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(ext::sha256_hex(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

void test_repository_address() {
  CHECK(ext::repository_address("https://example.com/repo.json") == "https://example.com/repo.json");
  CHECK(ext::repository_address("  cloudstreamrepo://example.com/repo.json ") == "https://example.com/repo.json");
  CHECK(ext::repository_address("cloudstreamrepo://https://example.com/repo.json") == "https://example.com/repo.json");
  CHECK(ext::repository_address("https://cs.repo/?example.com/repo.json") == "https://example.com/repo.json");
  CHECK(ext::repository_address("example.com/repo.json") == "https://example.com/repo.json");
  CHECK(ext::repository_address("file:///etc/passwd").empty());
  CHECK(ext::repository_address("").empty());
  CHECK(ext::is_short_code("megarepo") && !ext::is_short_code("example.com/repo.json") && !ext::is_short_code("https://a.b/c"));
}

const char* const kPlugins = R"J([
  {"internalName":"AndroidOnly","name":"Android","version":4,"status":1,"url":"https://x.test/a.cs3","jarUrl":null,"tvTypes":["Movie"]},
  {"internalName":"Works","name":"Works","version":"7","status":1,"url":"https://x.test/w.cs3","jarUrl":"https://x.test/w.jar","jarHash":"sha256-HASH","jarFileSize":9,"tvTypes":null,"authors":["Ann"]},
  {"name":17}, "text", null
])J";

void test_repository() {
  MapHttp http;
  const std::string jar = "PK\x03\x04 jar";
  std::string plugins = kPlugins;
  plugins.replace(plugins.find("HASH"), 4, ext::sha256_hex(jar));
  http.pages["https://x.test/repo.json"] = R"J({"name":"Repo","manifestVersion":1,"pluginLists":["https://x.test/plugins.json","https://x.test/gone.json"]})J";
  http.pages["https://x.test/plugins.json"] = plugins;
  http.pages["https://x.test/w.jar"] = jar;
  http.redirects["https://cutt.ly/mycode"] = "https://x.test/repo.json";
  auto r = ext::fetch_repository(http, "https://x.test/repo.json");
  CHECK(r.ok() && r.value.repository.name == "Repo" && r.value.plugins.size() == 2);
  if (r.value.plugins.size() != 2) return;
  const ext::Plugin works = r.value.plugins[0], android = r.value.plugins[1];
  CHECK(works.runs_here() && works.internal_name == "Works" && !android.runs_here());
  auto code = ext::fetch_repository(http, "mycode");
  CHECK(code.ok() && code.value.repository.url == "https://x.test/repo.json");
  CHECK(!ext::fetch_repository(http, "nocode").ok());
  http.pages["https://x.test/html"] = "<html>";
  CHECK(!ext::fetch_repository(http, "https://x.test/html").ok());

  const std::string dir = temp_dir("ext");
  auto host = std::make_shared<TestHost>();
  source::Catalog catalog(http, dir, host);
  CHECK(!catalog.installed().download(http, android).ok());
  auto got = catalog.installed().download(http, works);
  CHECK(got.ok() && fs::exists(dir + "/extensions/" + got.value.file));
  catalog.installed().add(got.value);
  const std::string stem = got.value.file.substr(0, got.value.file.size() - 4);
  host->answer = {{"providers", {{{"key", stem + "/One"}, {"name", "One"}, {"lang", "en"}, {"sections", {"New", ""}}}, {{"key", "other/Two"}, {"name", "Two"}}}},
                  {"failed", {{{"jar", "/a/b.jar"}, {"error", "no"}}}}};
  CHECK(catalog.apply(host->answer) == "b: no");
  CHECK(catalog.sources().size() == 2 && catalog.has("ext:" + stem + "/One") && !catalog.has("ext:other/Two"));
  {
    // The next start knows the sources without asking.
    source::Catalog again(http, dir, host);
    CHECK(again.sources().size() == 2 && again.find("ext:" + stem + "/One")->sections().size() == 2);
    CHECK(again.find("ext:gone/x")->id() == "archive");
    again.installed().remove_repository("https://x.test/repo.json");
    again.refresh();
    CHECK(again.sources().size() == 1 && !fs::exists(dir + "/extensions/" + got.value.file));
  }
  // A changed file is refused.
  http.pages["https://x.test/w.jar"] = "PK something else";
  CHECK(!catalog.installed().download(http, works).ok());
  // A name that would leave the folder.
  ext::Plugin evil = works;
  evil.internal_name = "../../evil";
  evil.jar_hash.clear();
  auto e = catalog.installed().download(http, evil);
  CHECK(e.ok() && e.value.file.find('/') == std::string::npos && e.value.file.find("..") == std::string::npos);
  fs::remove_all(dir);
}

void test_extension() {
  auto host = std::make_shared<TestHost>();
  source::Extension s(host, {{"key", "a/B"}, {"name", "B"}, {"sections", {"New"}}});
  host->answer = json::parse(R"J({"rows":[{"name":"","items":[{"name":"Film","url":"https://s.test/1","type":"Movie","poster":"https://s.test/1.jpg","posterHeaders":{"Referer":"https://s.test\r\nX: y"}},
    {"name":"Show","url":"https://s.test/2","type":"Anime"},{"name":"no address"}]},{"name":"Empty","items":[]}]})J");
  auto home = s.home(0);
  CHECK(home.ok() && home.value.size() == 1 && home.value[0].name == "New" && home.value[0].items.size() == 2);
  if (!home.ok() || home.value.empty()) return;
  const media::Entry film = home.value[0].items[0], show = home.value[0].items[1];
  CHECK(film.kind == Kind::Movie && show.kind == Kind::Series && film.source == "ext:a/B");
  CHECK(film.image_headers.size() == 1 && film.image_headers[0].find('\n') == std::string::npos);

  host->answer = json::parse(R"J({"name":"Show","year":2020,"score":"8.1","tags":["Drama"],"seasons":[{"season":2,"name":"The return"}],"episodes":[
    {"data":"e1","name":"One","season":1,"episode":1},{"data":"e2","season":1,"episode":2,"minutes":30},{"data":"e3","season":2,"episode":1},
    {"data":"d1","season":1,"episode":1,"version":"Dubbed"},{"name":"no data"}]})J");
  auto d = s.open(show);
  CHECK(d.ok() && d.value.entry.kind == Kind::Series && d.value.seasons.size() == 3 && d.value.entry.id == show.id);
  if (d.value.seasons.size() == 3) {
    CHECK(d.value.seasons[0].episodes.size() == 2 && d.value.seasons[1].name == "The return" && d.value.seasons[2].name == "Season 1 (dubbed)");
    CHECK(d.value.seasons[0].episodes[1].duration_s == 1800 && d.value.seasons[0].episodes[0].series_id == show.id);
  }
  CHECK(d.value.entry.rating > 8.0 && d.value.entry.year == 2020);
  host->answer = json::parse(R"J({"name":"Film","data":"x","minutes":90})J");
  d = s.open(film);
  CHECK(d.value.entry.kind == Kind::Movie && d.value.entry.data == "x" && d.value.entry.duration_s == 5400);

  host->answer = json::parse(R"J({"links":[{"name":"big","url":"https://s.test/1080.m3u8","quality":1080,"headers":{"Referer":"https://s.test/"}},
    {"name":"unknown","url":"https://s.test/x.mp4","quality":400},{"name":"small","url":"https://s.test/360.mp4","quality":360},
    {"name":"fits","url":"https://s.test/480.mp4","quality":480,"audio":[{"url":"https://s.test/a.m4a"},{"url":"/etc/passwd"}]},
    {"name":"local","url":"file:///etc/passwd","quality":480},{"name":"torrent","url":"magnet:?xt=1","quality":720}],
    "subtitles":[{"lang":"English","url":"https://s.test/en.vtt"},{"lang":"x","url":"/etc/shadow"}]})J");
  auto l = s.links(film);
  CHECK(l.ok() && l.value.links.size() == 4 && l.value.subtitles.size() == 1);
  media::sort_links(l.value.links, 480);
  std::string order;
  for (const auto& x : l.value.links) order += x.name + " ";
  CHECK(order == "fits small unknown big ");
  CHECK(l.value.links[0].audio.size() == 1 && l.value.links[3].headers == media::Headers{"Referer: https://s.test/"});
}

void test_archive() {
  auto r = source::Archive::parse_search(R"J({"response":{"numFound":3,"docs":[{"identifier":"a_film","title":"A Film","year":1940,"avg_rating":4.5,"runtime":"1:31:44"},
    {"identifier":"list","title":["Two","Names"],"runtime":"92 min"},{"title":"no id"}]}})J");
  CHECK(r.ok() && r.value.size() == 2 && r.value[0].duration_s == 5504 && r.value[0].rating > 8.9 && r.value[0].year == 1940);
  CHECK(!source::Archive::parse_search("<html>").ok());
  const std::string item = R"J({"metadata":{"identifier":"a_film","title":"A Film","description":"<b>Bold</b> words","year":"1940"},"files":[
    {"name":"a film.mp4","format":"h.264","height":"480","length":"5504.57"},{"name":"a film.ogv","format":"Ogg"},{"name":"a film.ia.mp4","height":"360"},
    {"name":"a film.asr.srt"},{"name":"a film.en.srt"}]})J";
  auto d = source::Archive::parse_item(item, r.value[0]);
  CHECK(d.ok() && d.value.entry.kind == Kind::Movie && d.value.entry.data == "a_film/a film" && d.value.entry.plot == "Bold words");
  auto l = source::Archive::parse_links(item, d.value.entry.data);
  CHECK(l.ok() && l.value.links.size() == 2 && l.value.links[0].url == "https://archive.org/download/a_film/a%20film.mp4" && l.value.links[0].height == 480);
  CHECK(l.value.subtitles.size() == 2 && l.value.subtitles[0].lang == "English (automatic)" && l.value.subtitles[1].lang == "en");
  auto parts = source::Archive::parse_item(R"J({"metadata":{"title":"Serial"},"files":[{"name":"2.mp4","title":"Second"},{"name":"1.mp4","length":"600"},{"name":"1_512kb.mp4"}]})J", r.value[0]);
  CHECK(parts.ok() && parts.value.entry.kind == Kind::Series && parts.value.seasons[0].episodes.size() == 2 && parts.value.seasons[0].episodes[1].name == "Second");
  CHECK(!source::Archive::parse_item("{}", r.value[0]).ok());
  CHECK(!source::Archive::parse_item(R"J({"metadata":{},"files":[{"name":"sound.mp3"}]})J", r.value[0]).ok());
}

// Broken answers must never crash.
void test_fuzz() {
  std::mt19937 rng(7);
  const std::string seeds[] = {kPlugins, R"J({"response":{"docs":[{"identifier":"a","title":["x"],"year":"1940"}]}})J",
                               R"J({"metadata":{"title":"x"},"files":[{"name":"a.mp4","length":"1:2","height":"3"},{"name":"a.srt"}]})J",
                               R"J({"name":"x","episodes":[{"data":"1","season":1}],"seasons":[{"season":1}],"links":[{"url":"http://a","headers":{"a":"b"}}],"similar":[{"url":"u"}]})J"};
  media::Entry e;
  e.source = "archive";
  e.id = "a";
  for (int i = 0; i < 4000; ++i) {
    std::string t = seeds[rng() % 4];
    for (int n = static_cast<int>(rng() % 6); n >= 0; --n) {
      const size_t at = rng() % t.size();
      if (rng() % 3 == 0) t.erase(at, rng() % 5);
      else t[at] = "{}[]\",:0x\xC3"[rng() % 11];
      if (t.empty()) t = "x";
    }
    std::vector<std::string> lists;
    ext::parse_repository(t, lists);
    ext::parse_plugins(t, "r");
    source::Archive::parse_search(t);
    source::Archive::parse_item(t, e);
    source::Archive::parse_links(t, "a/a");
    const json j = json::parse(t, nullptr, false);
    source::Extension::parse_details(j, e);
    source::Extension::parse_links(j);
  }
  CHECK(true);
}

void test_store() {
  const std::string dir = temp_dir("store");
  store::Config c;
  c.repositories.push_back({"https://x.test/repo.json", "Repo"});
  c.source = "ext:a/B";
  c.quality = 720;
  c.subtitles = "ar";
  CHECK(store::save(dir, c));
  bool damaged = true;
  const store::Config b = store::load(dir, &damaged);
  CHECK(!damaged && b.repositories.size() == 1 && b.repositories[0].name == "Repo" && b.source == "ext:a/B" && b.quality == 720 && b.subtitles == "ar");
  // ZeroStream, the name until 0.3.1: its folder moves over once and never replaces a newer one.
  {
    const std::string home = temp_dir("home");
    const char* had = std::getenv("HOME");
    const std::string before = had ? had : "";
    fs::create_directories(home + "/.config/zerostream/extensions");
    CHECK(store::save(home + "/.config/zerostream", c));
    setenv("HOME", home.c_str(), 1);
    const std::string now = store::config_dir();
    CHECK(now == home + "/.config/cloudstream-zr" && store::load(now, nullptr).source == "ext:a/B" && fs::is_directory(now + "/extensions"));
    CHECK(!fs::exists(home + "/.config/zerostream"));
    fs::create_directories(home + "/.config/zerostream");
    CHECK(store::config_dir() == now && store::load(now, nullptr).source == "ext:a/B");
    setenv("HOME", before.c_str(), 1);
  }
  std::ofstream(dir + "/config.json") << "{broken";
  CHECK(store::load(dir, &damaged).source == "archive" && damaged);

  media::Entry e;
  e.source = "archive";
  e.id = "a";
  e.name = "A";
  e.image_headers = {"Referer: x"};
  media::Entry ep = e;
  ep.kind = Kind::Episode;
  ep.id = "a/1";
  ep.series_id = "a";
  ep.season = 1;
  ep.episode = 3;
  {
    store::Library l(dir);
    CHECK(l.toggle_favorite(e));
    l.record(e, 100, 1000);
    l.record(ep, 990, 1000);
  }
  store::Library l(dir);
  // The page may have found out that it is a show: still the same title.
  e.kind = Kind::Series;
  CHECK(l.is_favorite(e) && l.favorites()[0].image_headers.size() == 1 && l.history().size() == 2);
  CHECK(l.find(e.key())->percent() == 10 && l.last_episode("archive", "a")->finished() && !l.last_episode("ext:x", "a"));
  CHECK(!l.toggle_favorite(e) && l.favorites().empty());
  fs::remove_all(dir);
}

void test_texts() {
  CHECK(media::format_time(3723) == "1:02:03" && media::format_time(245) == "4:05" && media::duration_text(6720) == "1h 52m");
  CHECK(media::html_strip("a<br>b &amp; c").find("&amp;") == std::string::npos);
  CHECK(media::same_language("English", "en") && media::same_language("en-US", "en") && media::same_language("English (automatic)", "en"));
  CHECK(!media::same_language("enormous", "en") && !media::same_language("Arabic", "en") && media::language_name("ar") == "Arabic");
  CHECK(media::fold("\xC3\x89toile") == "etoile");
}

void test_pictures() {
  // A logo with transparency is letterboxed on the background colour.
  std::vector<uint8_t> rgb(40 * 10 * 3, 255);
  const std::string jpg = picture::encode_jpeg(rgb, 40, 10);
  std::vector<uint16_t> out;
  CHECK(picture::decode(jpg, 30, 18, true, 0x000000, out) && out.size() == 30 * 18);
  CHECK(out[0] == 0 && out[15 * 30 / 2] != 0);  // top-left is background, middle is picture
  CHECK(picture::decode_fit(jpg, 30, 18, out));
  CHECK(!picture::decode("not a picture at all", 30, 18, true, 0, out));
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
  using cszr::ui::Key;
  CHECK(cszr::ui::map_evdev_key(30, false).ch == 'a');
  CHECK(cszr::ui::map_evdev_key(30, true).ch == 'A');
  CHECK(cszr::ui::map_evdev_key(26, false, cszr::ui::KeyLayout::Cp0).ch == '!');
  CHECK(cszr::ui::map_evdev_key(103, false).key == Key::Up);
  CHECK(cszr::ui::map_evdev_key(9999, false).key == Key::None);
  CHECK(cszr::ui::translate_navigation_key({Key::Char, 'f', false}).key == Key::Up);
}

void test_hdmi_detect() {
  char tmpl[] = "/tmp/cloudstream-zr_drm_XXXXXX";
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
  char t1[] = "/tmp/cloudstream-zr_run_XXXXXX";
  char t2[] = "/tmp/cloudstream-zr_x11_XXXXXX";
  const std::string run = mkdtemp(t1), x11 = mkdtemp(t2);
  setenv("CSZR_RUNTIME_DIR", run.c_str(), 1);
  setenv("CSZR_X11_DIR", x11.c_str(), 1);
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
  unsetenv("CSZR_RUNTIME_DIR");
  unsetenv("CSZR_X11_DIR");
  if (std::system(("rm -rf " + run + " " + x11).c_str()) != 0) std::fprintf(stderr, "cleanup failed\n");
}

void test_audio_choice() {
  const std::vector<player::AudioDevice> both = {{"auto", "Autoselect device"},
                                                 {"pipewire", "Default (pipewire)"},
                                                 {"pipewire/alsa_output.platform-soc_sound.stereo-fallback", "Built-in Audio Stereo"},
                                                 {"pipewire/alsa_output.platform-3f902000.hdmi.hdmi-stereo", "Built-in Audio Digital Stereo (HDMI)"},
                                                 {"alsa/hdmi:CARD=vc4hdmi,DEV=0", "vc4-hdmi, HDMI Audio Output"}};
  CHECK(player::choose_audio_device(both, true) == "pipewire/alsa_output.platform-3f902000.hdmi.hdmi-stereo");
  CHECK(player::choose_audio_device(both, false) == "pipewire/alsa_output.platform-soc_sound.stereo-fallback");
  // The sound server knows only the speaker: the monitor's ALSA card, the name that converts formats first.
  const std::vector<player::AudioDevice> alsa = {{"pulse/speaker", "Speaker"},
                                                 {"alsa/hdmi:CARD=vc4hdmi,DEV=0", "HDMI Audio Output"},
                                                 {"alsa/default:CARD=vc4hdmi", "Default Audio Device"}};
  CHECK(player::choose_audio_device(alsa, true) == "alsa/default:CARD=vc4hdmi");
  CHECK(player::choose_audio_device({{"auto", ""}, {"alsa/default:CARD=es8389", ""}}, true).empty());
  // The device's own output must come first, or mpv plays on another output's default device.
  CHECK(player::audio_outputs_for("alsa/default:CARD=vc4hdmi") == "alsa,pipewire,pulse,");
  CHECK(player::audio_outputs_for("pulse/x") == "pulse,pipewire,alsa,");
}

void test_link_order() {
  std::vector<media::Link> l = {{"a", "https://s.test/film.AVI?x=1.mp4", 720, {}, {}}, {"b", "https://s.test/film.mp4", 720, {}, {}}, {"c", "https://s.test/small.mp4", 480, {}, {}}};
  media::sort_links(l, 720);
  CHECK(l[0].name == "b" && l[1].name == "a" && l[2].name == "c");
}

void test_picture_sizes() {
  CHECK(player::decoder_pictures(1280, 720) == 4);
  CHECK(player::decoder_pictures(1920, 1080) == 0);  // does not fit next to the desktop
}

void test_phone_page() {
  net::PhonePage page;
  std::string error, text;
  CHECK(page.start(error));
  const std::string base = "http://127.0.0.1:" + std::to_string(page.port());
  net::CurlHttp http;
  auto send = [&](const std::string& path, const std::string& method = "GET", const std::string& body = "") {
    net::HttpRequest r;
    r.method = method;
    r.url = base + path;
    r.body = body;
    r.timeout_ms = 3000;
    return http.send(r);
  };
  CHECK(send(page.path()).body.find("Add a repository") != std::string::npos);
  CHECK(send("/").status == 404);  // only with the code
  CHECK(send("/wrong1/add", "POST", "x").status == 404);
  page.set_state({false, false, "", {"Caf\xC3\xA9 \"<b>\"", "bad \xFF"}});
  CHECK(nlohmann::json::parse(send(page.path() + "/state").body)["added"].size() == 2);
  CHECK(!page.take(text));
  CHECK(send(page.path() + "/add", "POST", "  ").status == 400);
  CHECK(send(page.path() + "/add", "POST", "a\nb").status == 400);
  CHECK(send(page.path() + "/add", "POST", std::string(5000, 'a')).status == 400);
  CHECK(send(page.path() + "/add", "POST", " https://a.test/repo.json\n").status == 200);
  CHECK(send(page.path() + "/add", "POST", "https://b.test").status == 409);  // one at a time
  CHECK(page.take(text) && text == "https://a.test/repo.json");
  CHECK(nlohmann::json::parse(send(page.path() + "/state").body)["busy"] == true);
  page.set_state({false, true, "no", {}});
  CHECK(send(page.path() + "/add", "POST", "https://b.test").status == 200);
  const std::string old = page.path();
  page.stop();
  CHECK(send(old).status == 0);
  CHECK(page.start(error) && page.path() != old);
}

}  // namespace

int main() {
  test_sha256();
  test_repository_address();
  test_repository();
  test_extension();
  test_archive();
  test_fuzz();
  test_store();
  test_texts();
  test_pictures();
  test_worker();
  test_keys();
  test_hdmi_detect();
  test_desktop_detect();
  test_audio_choice();
  test_link_order();
  test_picture_sizes();
  test_phone_page();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
