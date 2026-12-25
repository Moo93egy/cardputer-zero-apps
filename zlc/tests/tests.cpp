// Unit tests: files and names, playlists of every kind, drives on the USB port, settings and history, keys, sound
// output. No framework: plain checks.
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>

#include "core/picture.h"
#include "core/worker.h"
#include "media/drives.h"
#include "media/files.h"
#include "media/playlist.h"
#include "platform/keys.h"
#include "video/hls.h"
#include "video/player.h"
#include "video/subtitles.h"
#include "store/config.h"

namespace fs = std::filesystem;
using namespace zlc;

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

std::string temp_dir() {
  char t[] = "/tmp/zlc-test-XXXXXX";
  return mkdtemp(t);
}

void put(const std::string& path, const std::string& text) {
  fs::create_directories(fs::path(path).parent_path());
  std::ofstream(path) << text;
}

void test_names() {
  using namespace media;
  CHECK(kind_of("/a/Film.MKV") == Kind::Video);
  CHECK(kind_of("song.flac") == Kind::Audio);
  CHECK(kind_of("list.m3u8") == Kind::Playlist);
  CHECK(kind_of("film.srt") == Kind::Subtitle);
  CHECK(kind_of("notes.txt") == Kind::Other);
  CHECK(kind_of("noending") == Kind::Other);
  CHECK(stem("/a/b.c/Film.2021.mkv") == "Film.2021");
  CHECK(parent("/a/b") == "/a");
  CHECK(natural_less("Episode 2", "episode 10"));
  CHECK(!natural_less("Episode 10", "Episode 2"));
  CHECK(!natural_less("a", "a"));
  CHECK(is_network("https://x/y"));
  CHECK(is_network("rtsp://x/y"));
  CHECK(!is_network("file:///etc/passwd"));
  CHECK(!is_network("/etc/passwd"));
  CHECK(time_text(3723) == "1:02:03");
  CHECK(time_text(245) == "4:05");
  CHECK(parse_time("1:02:03") == 3723);
  CHECK(parse_time("62:03") == 3723);
  CHECK(parse_time("90") == 5400);
  CHECK(parse_time("1h20m") == 4800);
  CHECK(parse_time("45s") == 45);
  CHECK(parse_time("") < 0);
  CHECK(parse_time("abc") < 0);
  CHECK(parse_time("1:xx") < 0);
  const std::vector<std::string> titles = {fold("NRK1 (720p)"), fold("\xC3\x89toile Caf\xC3\xA9"), fold("\xD8\xA3\xD8\xAE\xD8\xA8\xD8\xA7\xD8\xB1")};
  CHECK(search(titles, "nrk 720").size() == 1);
  CHECK(search(titles, "cafe etoile") == std::vector<int>{1});
  CHECK(search(titles, "\xD8\xA7\xD8\xAE\xD8\xA8\xD8\xA7\xD8\xB1") == std::vector<int>{2});  // alef without hamza
  CHECK(search(titles, "").size() == 3);
}

void test_folders() {
  using namespace media;
  const std::string d = temp_dir();
  put(d + "/Videos/b10.mp4", "x");
  put(d + "/Videos/b2.mp4", "xx");
  put(d + "/Videos/b2.srt", "x");
  put(d + "/Videos/.hidden.mp4", "x");
  put(d + "/Music/A/1.mp3", "x");
  put(d + "/Music/A/2.mp3", "x");
  put(d + "/Lists/tv.m3u", "x");
  fs::create_directory_symlink(d, d + "/Videos/loop");
  std::string error;
  auto v = list_folder(d + "/Videos", error);
  CHECK(error.empty());
  CHECK(v.size() == 3);  // the link to a folder, b2, b10
  sort_items(v, Sort::Name);
  CHECK(v.size() == 3 && v[0].kind == Kind::Folder && v[1].title == "b2");
  sort_items(v, Sort::Biggest);
  CHECK(v[1].title == "b2");
  CHECK(list_folder(d + "/Videos", error, true).size() >= 2);
  CHECK(list_folder(d + "/none", error).empty() && !error.empty());
  std::atomic<bool> stop{false};
  const auto all = scan({d, d}, stop);
  CHECK(all.videos.size() == 2);
  CHECK(all.songs.size() == 2);
  CHECK(all.playlists.size() == 1);
  CHECK(all.albums().size() == 1 && all.albums()[0].size == 2);
  stop = true;
  CHECK(scan({d}, stop).videos.empty());
  fs::remove_all(d);
}

const char kList[] =
    "\xEF\xBB\xBF#EXTM3U x-tvg-url=\"http://e/g.xml\"\r\n"
    "#EXTINF:-1 tvg-id=\"a\" tvg-logo=\"http://l/a.png\" group-title=\"News;World\",First, with a comma\r\n"
    "#EXTVLCOPT:http-user-agent=Mozilla/5.0 (X)\r\n"
    "#EXTVLCOPT:http-referrer=http://ref/\r\n"
    "http://s/1.m3u8\r\n"
    "\r\n"
    "http://s/2.ts\r\n"
    "#EXTINF:12,Relative\r\n"
    "sub/3.mp3";

void test_playlists() {
  using namespace media;
  const auto a = parse_playlist(kList, "http://host/dir/list.m3u");
  CHECK(a.size() == 3);
  if (a.size() == 3) {
    CHECK(a[0].title == "First, with a comma");
    CHECK(a[0].group == "News;World");
    CHECK(a[0].logo == "http://l/a.png");
    CHECK(a[0].user_agent == "Mozilla/5.0 (X)");
    CHECK(a[0].referrer == "http://ref/");
    CHECK(a[1].user_agent.empty() && a[1].group.empty());
    CHECK(a[2].url == "http://host/dir/sub/3.mp3");
    CHECK(a[2].duration_s == 12);
  }
  // In pieces of every size it is the same list.
  for (size_t n = 1; n < 40; ++n) {
    M3uReader r("http://host/dir/list.m3u");
    for (size_t i = 0; i < sizeof(kList) - 1; i += n) CHECK(r.feed(kList + i, std::min(n, sizeof(kList) - 1 - i)));
    CHECK(r.finish().size() == 3);
  }
  bool hls = false;
  parse_playlist("#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-STREAM-INF:BANDWIDTH=1\nlow.m3u8\n", "http://h/x.m3u8", &hls);
  CHECK(hls);
  const auto pls = parse_playlist("[playlist]\nFile1=http://radio/a\nTitle1=Radio A\nFile2=b.mp3\nNumberOfEntries=2\n", "/m");
  CHECK(pls.size() == 2 && pls[0].title == "Radio A" && pls[1].url == "/m/b.mp3");
  const auto xspf = parse_playlist("<?xml version=\"1.0\"?><playlist><trackList><track><location>file:///m/A%20B.mp3</location>"
                                   "<title>A &amp; B</title></track></trackList></playlist>", "/m");
  CHECK(xspf.size() == 1 && xspf[0].url == "/m/A B.mp3" && xspf[0].title == "A & B");
  // A list from the internet must not open files of this device.
  for (const auto& it : parse_playlist("/etc/passwd\nfile:///etc/shadow\nfile://x\nhttp://ok/1.ts\n", "http://evil/x.m3u")) CHECK(!it.local() && is_network(it.url));
  // What is written is read again.
  std::vector<Item> items = a;
  items.push_back(item_of("/music/01 Song.mp3"));
  const auto again = parse_playlist(write_m3u(items), "/m");
  CHECK(again.size() == 4 && again[0].title == a[0].title && again[0].user_agent == a[0].user_agent && again[3].url == "/music/01 Song.mp3");
  M3uReader small("", 10);
  std::string many;
  for (int i = 0; i < 100; ++i) many += "http://s/" + std::to_string(i) + "\n";
  small.feed(many.data(), many.size());
  CHECK(small.finish().size() == 10);
  CHECK(parse_countries("[{\"name\":\"Norway\",\"code\":\"NO\"},{\"x\":1},5]").size() == 1);
  CHECK(parse_countries("404: Not Found").empty());
  // Damaged lists.
  std::mt19937 rng(5);
  for (int i = 0; i < 3000; ++i) {
    std::string s = i % 3 == 0 ? kList : i % 3 == 1 ? "[playlist]\nFile1=a\nTitle1=b\nLength1=5\n" : "<playlist><track><location>a%2</location><title>x&#xZZ;</title></track>";
    for (int k = 0; k < 8; ++k) s[rng() % s.size()] = static_cast<char>(rng());
    if (i % 2) s.resize(rng() % s.size());
    parse_playlist(s, i % 5 ? "http://h/x" : "/a/b");
    parse_countries(s);
  }
  CHECK(true);
}

void test_drives() {
  using namespace media;
  const std::string d = temp_dir();
  const auto part = [&d](const std::string& name, uint64_t mb, bool partition = true) {
    put(d + "/block/" + name + "/size", std::to_string(mb * 2048));
    if (partition) put(d + "/block/" + name + "/partition", "1");
  };
  part("mmcblk0", 60000, false);
  part("mmcblk0p1", 512);
  part("mmcblk0p2", 59000);
  part("sda", 1000000, false);
  part("sda1", 200);  // the EFI partition of an SSD
  part("sda2", 999000);
  part("sdb", 32000, false);  // a stick without partitions
  part("sdc", 0, false);      // an empty card reader
  fs::create_directories(d + "/My Drive");
  put(d + "/mounts", "/dev/mmcblk0p2 / ext4 rw 0 0\n/dev/mmcblk0p1 /boot/firmware vfat rw 0 0\n/dev/sda2 " + d + "/My\\040Drive exfat rw 0 0\n"
                     "/dev/sdz1 /media/old exfat rw 0 0\nproc /proc proc rw 0 0\n");
  auto all = list_drives(d + "/mounts", d + "/block");
  CHECK(all.size() == 2);
  if (all.size() == 2) {
    CHECK(all[0].device == "/dev/sda2" && all[0].mount == d + "/My Drive" && all[0].type == "exfat" && all[0].size > 0);
    CHECK(all[1].device == "/dev/sdb" && all[1].mount.empty());
  }
  // Pulled out while still in the list of mounts.
  put(d + "/My Drive/film.mp4", "x");
  setenv("ZLC_DRIVES", d.c_str(), 1);
  {
    DriveWatch w(false);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (w.generation() == 0 && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(w.drives().size() == 2);
    CHECK(!w.gone(d + "/My Drive/film.mp4"));
    CHECK(!w.gone("http://x/y"));
    CHECK(w.gone(d + "/nothing.mp4"));
    for (const char* n : {"sda1", "sda", "sda2"}) fs::remove_all(d + "/block/" + n);
    CHECK(w.gone(d + "/My Drive/film.mp4"));
    const int before = w.generation();
    while (w.generation() == before && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(w.gone(d + "/My Drive/film.mp4"));  // also once the drive has left the list
    CHECK(w.drives().size() == 1);
  }
  unsetenv("ZLC_DRIVES");
  fs::remove_all(d);
}

void test_store() {
  const std::string d = temp_dir();
  store::Config c;
  c.volume = 130;
  c.output = store::Output::Hdmi;
  c.sub_lang = "ar,ara";
  c.eq[3] = -7;
  c.eq_preset = 1;
  c.repeat = store::Repeat::One;
  media::Item p;
  p.kind = media::Kind::Playlist;
  p.url = "http://h/x.m3u";
  p.title = "TV";
  c.playlists.push_back(p);
  CHECK(store::save(d, c));
  const auto r = store::load(d);
  CHECK(r.volume == 130 && r.output == store::Output::Hdmi && r.sub_lang == "ar,ara" && r.eq[3] == -7 && r.repeat == store::Repeat::One);
  CHECK(r.playlists.size() == 1 && r.playlists[0].title == "TV" && r.playlists[0].kind == media::Kind::Playlist);
  put(d + "/config.json", "{\"volume\":\"loud\",\"eq\":[1,2],\"output\":77,\"playlists\":[3]}");
  CHECK(store::load(d).volume >= 0);
  bool damaged = false;
  put(d + "/config.json", "{broken");
  store::load(d, &damaged);
  CHECK(damaged);
  {
    store::Library l(d);
    for (int i = 0; i < 400; ++i) l.record({media::item_of("/v/" + std::to_string(i) + ".mp4"), 60, 600, 1000 + i, 0, -1});
    l.record({media::item_of("/v/5.mp4"), 120, 600, 5000, 2, 0});
    CHECK(l.history().front().item.url == "/v/5.mp4");
    CHECK(l.toggle_favorite(p));
  }
  store::Library l(d);
  CHECK(!l.history().empty() && l.history().size() <= 400);
  const auto* s = l.find("/v/5.mp4");
  CHECK(s && s->position_s == 120 && s->audio == 2 && s->subtitle == 0 && s->percent() == 20 && !s->finished());
  CHECK(l.is_favorite(p.url) && !l.toggle_favorite(p) && !l.is_favorite(p.url));
  l.forget("/v/5.mp4");
  CHECK(!l.find("/v/5.mp4"));
  put(d + "/library.json", "[1,{}");
  CHECK(store::Library(d).history().empty());
  fs::remove_all(d);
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
  using zlc::ui::Key;
  CHECK(zlc::ui::map_evdev_key(30, false).ch == 'a');
  CHECK(zlc::ui::map_evdev_key(30, true).ch == 'A');
  CHECK(zlc::ui::map_evdev_key(26, false, zlc::ui::KeyLayout::Cp0).ch == '!');
  CHECK(zlc::ui::map_evdev_key(103, false).key == Key::Up);
  CHECK(zlc::ui::map_evdev_key(9999, false).key == Key::None);
  CHECK(zlc::ui::translate_navigation_key({Key::Char, 'f', false}).key == Key::Up);
}

void test_hdmi_detect() {
  char tmpl[] = "/tmp/zlc_drm_XXXXXX";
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
  char t1[] = "/tmp/zlc_run_XXXXXX";
  char t2[] = "/tmp/zlc_x11_XXXXXX";
  const std::string run = mkdtemp(t1), x11 = mkdtemp(t2);
  setenv("ZLC_RUNTIME_DIR", run.c_str(), 1);
  setenv("ZLC_X11_DIR", x11.c_str(), 1);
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
  unsetenv("ZLC_RUNTIME_DIR");
  unsetenv("ZLC_X11_DIR");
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

void test_picture_sizes() {
  CHECK(player::decoder_pictures(720, 576) == 8);
  CHECK(player::decoder_pictures(1280, 720) == 5);
  CHECK(player::decoder_pictures(1920, 1080) == 0);  // does not fit next to the desktop
  CHECK(player::decoder_pictures(0, 0) == 0);
  CHECK(player::crop_size("16/9", 720, 576, 64.0 / 45) == "720x576");
  CHECK(player::crop_size("4/3", 1280, 720, 1) == "960x720");
  CHECK(player::crop_size("2.35", 1280, 720, 1) == "1280x544");
  CHECK(player::crop_size("", 1280, 720, 1).empty());
}

void test_one_variant() {
  const std::string url = "https://a.example/live/tv/master.m3u8?t=1/2";
  CHECK(player::complete_address("x/y.m3u8", url) == "https://a.example/live/tv/x/y.m3u8");
  CHECK(player::complete_address("/y.m3u8?a=b:c", url) == "https://a.example/y.m3u8?a=b:c");
  CHECK(player::complete_address("//b.example/y", url) == "https://b.example/y");
  CHECK(player::complete_address("http://b.example/y", url) == "http://b.example/y");
  const std::string head = "#EXTM3U\r\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"s\",NAME=\"a, b=c\",URI=\"s.m3u8\"\r\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"t\",URI=\"t.m3u8\"\n"
                           "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"u\",URI=\"u.m3u8\"\n";
  const auto variant = [](const char* rate, const char* size, const char* more, const char* name) {
    return std::string("#EXT-X-STREAM-INF:BANDWIDTH=") + rate + ",RESOLUTION=" + size + more + "\n" + name + "\n";
  };
  const std::string text = head + variant("900000", "640x360", ",CODECS=\"avc1.4d,mp4a\",AUDIO=\"s\"", "lo") + variant("2000000", "1280x720", ",CODECS=\"avc1.4d,mp4a\",AUDIO=\"s\"", "mid") +
                           variant("2100000", "1280x720", ",CODECS=\"hvc1.1\"", "hevc") + variant("2200000", "1280x720", ",FRAME-RATE=50.000", "fast") + variant("2300000", "1920x1080", "", "big");
  const std::string one = player::one_variant(text, url, 2500000);
  CHECK(one.find("/tv/mid\n") != std::string::npos && one.find("lo\n") == std::string::npos && one.find("hevc") == std::string::npos);
  CHECK(one.find("NAME=\"a, b=c\",URI=\"https://a.example/live/tv/s.m3u8\"") != std::string::npos);
  CHECK(one.find("t.m3u8") == std::string::npos && one.find("u.m3u8") == std::string::npos);
  CHECK(player::one_variant(text, url, 0).find("/tv/lo\n") != std::string::npos);
  CHECK(player::one_variant("#EXTM3U\n#EXTINF:4,\na.ts\n", url, 0).empty());
}

void test_subtitles() {
  // Clear, half see-through white, solid red; the last pixel of each row is not touched.
  player::Overlay o;
  o.x = 1, o.y = 1, o.w = 3, o.h = 1;
  o.pixels = {0, 0, 0, 0, 128, 128, 128, 128, 0, 0, 255, 255};
  std::vector<uint8_t> picture(5 * 4 * 3, 100);
  player::draw(o, picture.data() + 5 * 4 + 4, 5 * 4);
  const uint8_t* row = picture.data() + 5 * 4;
  CHECK(row[0] == 100 && row[4] == 100);
  CHECK(row[8] == 128 + 100 * 127 / 255 && row[11] == 255);
  CHECK(row[12] == 0 && row[14] == 255);
  CHECK(row[16] == 100 && picture[7] == 100 && picture[5 * 4 * 2 + 9] == 100);
  CHECK(!player::render({}));
}

}  // namespace

int main() {
  test_names();
  test_folders();
  test_playlists();
  test_drives();
  test_store();
  test_pictures();
  test_worker();
  test_keys();
  test_hdmi_detect();
  test_desktop_detect();
  test_audio_choice();
  test_picture_sizes();
  test_one_variant();
  test_subtitles();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
