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

#include "core/worker.h"
#include "net/jellyfin.h"
#include "net/models.h"
#include "net/url.h"
#include "platform/keys.h"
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

}  // namespace

int main() {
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
