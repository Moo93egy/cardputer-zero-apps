// Unit tests for the parts of PodShelf that do not need a screen: text helpers, the RSS parser,
// podcast search, the Audiobookshelf parsers, saved state and the track maths of the player.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <string>
#include <thread>
#include <chrono>

#include "core/abs.h"
#include "core/arabic_keys.h"
#include "core/demo.h"
#include "core/downloads.h"
#include "core/rss.h"
#include "core/search.h"
#include "core/state.h"
#include "core/text.h"
#include "player/player.h"

using namespace podshelf;

static int g_failed = 0;
static int g_checks = 0;

#define CHECK(cond)                                                     \
  do {                                                                  \
    ++g_checks;                                                         \
    if (!(cond)) {                                                      \
      ++g_failed;                                                       \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                   \
  } while (0)

#define CHECK_EQ(a, b)                                                                     \
  do {                                                                                     \
    ++g_checks;                                                                            \
    if (!((a) == (b))) {                                                                   \
      ++g_failed;                                                                          \
      std::ostringstream os;                                                               \
      os << (a) << " != " << (b);                                                          \
      std::fprintf(stderr, "%s:%d: %s == %s: %s\n", __FILE__, __LINE__, #a, #b, os.str().c_str()); \
    }                                                                                      \
  } while (0)

static std::string read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

static void test_text() {
  CHECK_EQ(format_clock(0), "0:00");
  CHECK_EQ(format_clock(65), "1:05");
  CHECK_EQ(format_clock(3723), "1:02:03");
  CHECK_EQ(format_clock(-1), "--:--");
  CHECK_EQ(format_length(3725), "1h 2m");
  CHECK_EQ(format_length(600), "10m");
  CHECK_EQ(format_length(0), "");
  CHECK_EQ(parse_duration("3600"), 3600.0);
  CHECK_EQ(parse_duration("1:00:00"), 3600.0);
  CHECK_EQ(parse_duration("59:30"), 3570.0);
  CHECK_EQ(parse_duration("abc"), 0.0);
  CHECK_EQ(parse_rfc822("Wed, 03 Dec 2025 10:00:00 GMT"), static_cast<std::time_t>(1764756000));
  CHECK_EQ(parse_rfc822("Mon, 01 Dec 2025 10:00:00 +0100"), static_cast<std::time_t>(1764579600));
  CHECK_EQ(parse_rfc822("garbage"), static_cast<std::time_t>(0));
  CHECK_EQ(parse_iso8601("2025-12-03T10:00:00Z"), static_cast<std::time_t>(1764756000));
  CHECK_EQ(format_date(1764756000), "3 Dec 2025");
  CHECK_EQ(strip_html("<p>Hello&nbsp;<b>world</b> &amp; caf&#233;</p>"), "Hello world & caf\xC3\xA9");
  CHECK_EQ(url_encode("a b&c"), "a%20b%26c");
  CHECK_EQ(join_url("http://h:1/", "/api/x"), "http://h:1/api/x");
  CHECK_EQ(join_url("http://h:1", "api/x"), "http://h:1/api/x");
  CHECK_EQ(normalize_server(" 192.168.1.5:13378/ "), "http://192.168.1.5:13378");
  CHECK_EQ(normalize_server("https://abs.example.com"), "https://abs.example.com");
}

static void test_rss() {
  Feed feed;
  std::string err;
  CHECK(parse_feed(read_file(PODSHELF_TEST_DATA "/feed.xml"), "https://example.com/feed", feed, err));
  CHECK_EQ(feed.podcast.title, "Test & Show");
  CHECK_EQ(feed.podcast.author, "Jo Example");
  CHECK_EQ(feed.podcast.artwork_url, "https://example.com/art.jpg");
  CHECK_EQ(feed.description, "About the show.");
  CHECK_EQ(feed.episodes.size(), 2u);
  if (feed.episodes.size() == 2) {
    CHECK_EQ(feed.episodes[0].title, "Newest episode");
    CHECK_EQ(feed.episodes[0].guid, "https://example.com/2.m4a?x=1");
    CHECK_EQ(feed.episodes[0].duration, 3725.0);
    CHECK_EQ(feed.episodes[0].description, "Caf\xC3\xA9 notes");
    CHECK_EQ(feed.episodes[1].guid, "ep-1");
    CHECK_EQ(feed.episodes[1].duration, 3570.0);
  }
  CHECK(!parse_feed("<html><body>nope</body></html>", "x", feed, err));
  CHECK(!parse_feed("not xml at all <", "x", feed, err));
}

static void test_search() {
  const std::string json =
      R"({"resultCount":2,"results":[{"collectionName":"A","artistName":"B","feedUrl":"https://f/1","trackCount":7},)"
      R"({"collectionName":"No feed"}]})";
  const auto r = parse_itunes_results(json);
  CHECK_EQ(r.size(), 1u);
  if (!r.empty()) {
    CHECK_EQ(r[0].title, "A");
    CHECK_EQ(r[0].episode_count, 7);
  }
  CHECK(parse_itunes_results("{oops").empty());
  CHECK(itunes_search_url("hi there").find("term=hi%20there") != std::string::npos);

  std::vector<Podcast> found;
  std::string err;
  CHECK(search_podcasts(demo_http(), "any", found, err));
  CHECK_EQ(found.size(), 4u);
  // Arabic searches also ask the Arabic storefronts; the same shows are not listed twice.
  CHECK(has_arabic_letters("\xD9\x81\xD9\x86\xD8\xAC\xD8\xA7\xD9\x86"));
  CHECK(!has_arabic_letters("Caf\xC3\xA9"));
  CHECK(itunes_search_url("x", "sa").find("&country=sa") != std::string::npos);
  CHECK(search_podcasts(demo_http(), "\xD9\x81\xD9\x86\xD8\xAC\xD8\xA7\xD9\x86", found, err));
  CHECK_EQ(found.size(), 4u);
}

static void test_arabic_keys() {
  using namespace cz::arabic;
  set_active(false);
  CHECK_EQ(typed('g'), "g");
  set_active(true);
  CHECK_EQ(typed('g'), "\xD9\x84");          // l -> lam
  CHECK_EQ(typed('b'), "\xD9\x84\xD8\xA7");  // lam-alef
  CHECK_EQ(typed('M'), "\xD9\x88");          // shift+M -> waw
  CHECK_EQ(typed('5'), "5");
  set_active(false);
  std::string s = "ab\xD9\x84";
  pop_back_char(s);
  CHECK_EQ(s, "ab");
  CHECK_EQ(char_count("\xD9\x84\xD8\xA7x"), 3u);
  CHECK_EQ(tail_chars("\xD9\x84\xD8\xA7x", 2), "\xD8\xA7x");
  CHECK_EQ(head_bytes("\xD9\x84\xD8\xA7", 3), "\xD9\x84");
  CHECK_EQ(first_char("\xD9\x84\xD8\xA7"), "\xD9\x84");
}

static void test_abs_parsers() {
  const auto libs = abs_parse_libraries(R"({"libraries":[{"id":"l1","name":"Books","mediaType":"book"},{"id":"l2","name":"Pods","mediaType":"podcast"}]})");
  CHECK_EQ(libs.size(), 2u);
  if (libs.size() == 2) CHECK_EQ(libs[1].media_type, "podcast");

  int total = 0;
  const auto items = abs_parse_items(
      R"({"results":[{"id":"i1","libraryId":"l1","mediaType":"book","media":{"metadata":{"title":"T","authorName":"A","narratorName":"N"},"duration":100.5}}],"total":42})",
      &total);
  CHECK_EQ(total, 42);
  CHECK_EQ(items.size(), 1u);
  if (!items.empty()) {
    CHECK_EQ(items[0].title, "T");
    CHECK_EQ(items[0].author, "A");
    CHECK_EQ(items[0].duration, 100.5);
  }

  const auto prog = abs_parse_me_progress(
      R"({"mediaProgress":[{"libraryItemId":"i1","currentTime":50,"duration":100,"progress":0.5},{"libraryItemId":"p1","episodeId":"e1","isFinished":true}]})");
  CHECK_EQ(prog.size(), 2u);
  CHECK_EQ(prog.at("i1").current_time, 50.0);
  CHECK(prog.at("p1/e1").finished);

  AbsItem item;
  std::vector<AbsEpisode> eps;
  std::vector<Chapter> chapters;
  CHECK(abs_parse_item_detail(
      R"({"id":"p1","mediaType":"podcast","media":{"metadata":{"title":"Pod","author":"Host"},"episodes":[)"
      R"({"id":"e1","title":"Old","publishedAt":1000000,"audioFile":{"duration":60}},{"id":"e2","title":"New","publishedAt":2000000,"duration":90}]}})",
      item, eps, chapters));
  CHECK_EQ(item.author, "Host");
  CHECK_EQ(eps.size(), 2u);
  if (eps.size() == 2) {
    CHECK_EQ(eps[0].title, "New");
    CHECK_EQ(eps[1].duration, 60.0);
  }

  AbsItem book;
  CHECK(abs_parse_item_detail(
      R"({"id":"b1","mediaType":"book","media":{"metadata":{"title":"Book","authors":[{"name":"X"},{"name":"Y"}]},"chapters":[{"title":"One","start":0,"end":10}]}})",
      book, eps, chapters));
  CHECK_EQ(book.author, "X, Y");
  CHECK_EQ(chapters.size(), 1u);

  AbsSession s;
  CHECK(abs_parse_session(
      R"({"id":"s1","currentTime":12,"duration":200,"audioTracks":[{"startOffset":0,"duration":100,"contentUrl":"/api/items/b1/file/1"},{"startOffset":100,"duration":100,"contentUrl":"/api/items/b1/file/2"}]})",
      "http://abs:13378", s));
  CHECK_EQ(s.tracks.size(), 2u);
  if (s.tracks.size() == 2) CHECK_EQ(s.tracks[1].url, "http://abs:13378/api/items/b1/file/2");
  CHECK(!abs_parse_session(R"({"id":"s1","audioTracks":[]})", "http://abs", s));
}

static void test_abs_client_demo() {
  AbsClient c(demo_http(), AbsAccount{});
  CHECK(c.login("demo.invalid", "demo", "pw"));
  CHECK(c.account().signed_in());
  CHECK_EQ(c.account().server, "http://demo.invalid");
  std::vector<AbsLibrary> libs;
  CHECK(c.libraries(libs));
  CHECK_EQ(libs.size(), 2u);
  std::vector<AbsItem> items;
  int total = 0;
  CHECK(c.library_items("lib-books", 0, 50, items, total));
  CHECK_EQ(items.size(), 6u);
  if (!items.empty()) CHECK_EQ(items[0].progress.current_time, 15120.0);
  AbsSession s;
  CHECK(c.start_session("b1", "", s));
  CHECK_EQ(s.tracks.size(), 2u);
}

static void test_state() {
  const std::string dir = std::filesystem::temp_directory_path().string() + "/podshelf-test-" + std::to_string(::getpid());
  std::filesystem::remove_all(dir);
  {
    State st(dir);
    CHECK(!st.load());
    Podcast p;
    p.feed_url = "https://f/1";
    p.title = "One";
    st.subscribe(p);
    st.subscribe(p);
    CHECK_EQ(st.subscriptions().size(), 1u);
    st.set_auto_download("https://f/1", true, 1234);
    st.settings().auto_keep = 5;
    st.settings().delete_finished = true;
    st.set_progress("g1", 100, 1000);
    st.set_progress("g2", 990, 1000);
    st.settings().speed = 1.5;
    st.abs().server = "http://abs";
    st.abs().access_token = "tok";
    PlayItem item;
    item.id = "g1";
    item.title = "Ep";
    st.set_last_played(item);
    st.write_feed_cache("https://f/1", "<rss/>");
    CHECK(st.save());
  }
  {
    State st(dir);
    CHECK(st.load());
    CHECK(st.is_subscribed("https://f/1"));
    CHECK(st.subscription("https://f/1") && st.subscription("https://f/1")->auto_download);
    CHECK(st.subscription("https://f/1") && st.subscription("https://f/1")->auto_seen == 1234);
    CHECK_EQ(st.settings().auto_keep, 5);
    CHECK(st.settings().delete_finished);
    CHECK_EQ(st.progress("g1").position, 100.0);
    CHECK(!st.progress("g1").played);
    CHECK(st.progress("g2").played);
    CHECK_EQ(st.settings().speed, 1.5);
    CHECK(st.abs().signed_in());
    CHECK(st.last_played().has_value());
    std::string xml;
    CHECK(st.read_feed_cache("https://f/1", xml));
    CHECK_EQ(xml, "<rss/>");
    st.unsubscribe("https://f/1");
    CHECK(st.subscriptions().empty());
    std::filesystem::file_status fs = std::filesystem::status(dir + "/state.json");
    CHECK((fs.permissions() & std::filesystem::perms::others_read) == std::filesystem::perms::none);
  }
  std::filesystem::remove_all(dir);
  CHECK(is_finished(950, 1000));
  CHECK(!is_finished(100, 1000));
  CHECK(!is_finished(10, 0));
}

static void test_tracks() {
  std::vector<Track> t{{"a", 0, 100}, {"b", 100, 50}, {"c", 150, 25}};
  CHECK_EQ(track_index_at(t, 0), 0u);
  CHECK_EQ(track_index_at(t, 99.9), 0u);
  CHECK_EQ(track_index_at(t, 100), 1u);
  CHECK_EQ(track_index_at(t, 170), 2u);
  CHECK_EQ(total_duration(t), 175.0);
  t[1].duration = 0;
  CHECK_EQ(total_duration(t), 0.0);

  auto p = make_player(true);
  p->load({{"x", 0, 300}}, 10, {});
  CHECK(p->status().loaded);
  CHECK_EQ(p->status().position, 10.0);
  p->seek(200);
  CHECK_EQ(p->status().position, 200.0);
  p->toggle_pause();
  CHECK(p->status().paused);
}

// A network that serves "audio" for https://a/<n>.mp3 and 404 for anything else.
class FakeAudioHttp : public Http {
 public:
  HttpResponse get(const std::string& url, const Headers&) override {
    HttpResponse r;
    if (url.rfind("https://a/", 0) == 0) {
      r.status = 200;
      r.body = std::string(5000, 'x');
    } else {
      r.status = 404;
    }
    return r;
  }
  HttpResponse post_json(const std::string&, const std::string&, const Headers&) override { return {}; }
};

static bool wait_idle(Downloads& d) {
  for (int i = 0; i < 300; ++i) {
    if (d.pending() == 0) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

static void test_downloads() {
  const std::string dir = std::filesystem::temp_directory_path().string() + "/podshelf-dl-" + std::to_string(::getpid());
  std::filesystem::remove_all(dir);
  FakeAudioHttp http;
  Podcast show;
  show.feed_url = "https://f/1";
  show.title = "My Show: Part/1";
  Episode a, b, bad;
  a.guid = "ga";
  a.title = "Episode A";
  a.audio_url = "https://a/1.mp3?token=1";
  a.published = 200;
  b.guid = "gb";
  b.title = "Episode B";
  b.audio_url = "https://a/2";
  b.mime = "audio/x-m4a";
  b.published = 100;
  bad.guid = "gx";
  bad.title = "Missing";
  bad.audio_url = "https://missing/3.mp3";
  {
    Downloads d(http, dir);
    d.start();
    CHECK(d.enqueue(show, a));
    CHECK(!d.enqueue(show, a));  // already queued
    CHECK(d.enqueue(show, b));
    CHECK(d.enqueue(show, bad));
    CHECK(wait_idle(d));
    const std::string fa = d.local_file("ga");
    CHECK(!fa.empty());
    CHECK(fa.find("/My Show_ Part_1/Episode A [") != std::string::npos);
    CHECK(fa.size() > 4 && fa.compare(fa.size() - 4, 4, ".mp3") == 0);
    const std::string fb = d.local_file("gb");
    CHECK(fb.size() > 4 && fb.compare(fb.size() - 4, 4, ".m4a") == 0);
    CHECK_EQ(std::filesystem::file_size(fa), 5000u);
    CHECK_EQ(d.used_bytes(), 10000u);
    CHECK(d.local_file("gx").empty());
    auto x = d.get("gx");
    CHECK(x.has_value() && x->status == Download::Status::Failed);
    const auto list = d.list();
    CHECK_EQ(list.size(), 3u);
    if (list.size() == 3) {
      CHECK_EQ(list[0].guid, "gx");  // failed before finished
      CHECK_EQ(list[1].guid, "ga");  // newest finished first
    }
    CHECK(d.free_bytes() > 0);
  }
  {
    Downloads d(http, dir);  // remembered after a restart
    d.start();
    CHECK(!d.local_file("ga").empty());
    CHECK(d.get("gx").has_value());
    const std::string fa = d.local_file("ga");
    d.remove("ga");
    CHECK(d.local_file("ga").empty());
    CHECK(!std::filesystem::exists(fa));
    CHECK_EQ(d.remove_show("https://f/1"), 2);
    CHECK(d.list().empty());
    CHECK(!std::filesystem::exists(std::filesystem::path(fa).parent_path()));
  }
  {
    Downloads d(http, dir);
    d.start();
    CHECK(d.list().empty());
  }
  std::filesystem::remove_all(dir);
  CHECK_EQ(format_bytes(1536), "2 KB");
  CHECK_EQ(format_bytes(340ull * 1024 * 1024), "340 MB");
  CHECK_EQ(format_bytes(1288490189ull), "1.2 GB");
  Episode e;
  e.duration = 100;
  CHECK_EQ(estimate_size(e), 1600000u);
  e.size = 42;
  CHECK_EQ(estimate_size(e), 42u);
}

static void test_links() {
  CHECK(classify_link("https://www.youtube.com/playlist?list=PL123") == LinkKind::YouTube);
  CHECK(classify_link("youtu.be/abc") == LinkKind::None || classify_link("https://youtu.be/abc") == LinkKind::YouTube);
  CHECK(classify_link("https://youtu.be/abc") == LinkKind::YouTube);
  CHECK(classify_link("https://open.spotify.com/show/2rnC") == LinkKind::Spotify);
  CHECK(classify_link("https://podcasts.apple.com/de/podcast/easy-german/id1482297423?l=en") == LinkKind::ApplePodcasts);
  CHECK_EQ(apple_podcast_id("https://podcasts.apple.com/de/podcast/easy-german/id1482297423?l=en"), "1482297423");
  CHECK_EQ(apple_podcast_id("https://itunes.apple.com/podcast?id=42"), "42");
  CHECK(classify_link("https://feeds.example.com/show.xml") == LinkKind::Feed);
  CHECK(classify_link("coffee break german") == LinkKind::None);
  CHECK(!language_topics().empty());
  bool norwegian = false;
  for (const auto& t : language_topics()) norwegian = norwegian || t.label == std::string("Norwegian");
  CHECK(norwegian);
  // The demo directory answers lookups.
  Podcast p;
  std::string err;
  CHECK(lookup_apple_podcast(demo_http(), "1", p, err));
  CHECK(!p.feed_url.empty());
}

int main() {
  test_text();
  test_rss();
  test_search();
  test_arabic_keys();
  test_abs_parsers();
  test_abs_client_demo();
  test_state();
  test_tracks();
  test_downloads();
  test_links();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
