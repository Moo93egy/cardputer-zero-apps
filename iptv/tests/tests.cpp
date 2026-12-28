// Unit tests for what breaks IPTV players: Xtream answers with every field in the wrong type,
// odd M3U files, huge guides that arrive in pieces, catch-up addresses. No framework: plain checks.
#include <zlib.h>

#include <chrono>
#include <ctime>
#include <map>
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
#include "iptv/models.h"
#include "iptv/source.h"
#include "net/url.h"
#include "platform/keys.h"
#include "core/log.h"
#include "video/hls.h"
#include "video/player.h"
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

using namespace smartzeros;
using iptv::Kind;

void test_xtream_account() {
  auto r = iptv::parse_xtream_account(
      R"J({"user_info":{"username":"u","auth":1,"status":"Active","exp_date":"1893456000","is_trial":"0","active_cons":"1","max_connections":"2"},
          "server_info":{"url":"tv.example.com","port":"8080","https_port":"8443","server_protocol":"http","timezone":"Europe/Berlin"}})J");
  CHECK(r.ok() && r.value.expires == 1893456000 && r.value.max_connections == 2 && r.value.active_connections == 1);
  CHECK(r.value.server_url == "http://tv.example.com:8080" && r.value.timezone == "Europe/Berlin");
  // exp_date null (never expires), numbers as numbers
  r = iptv::parse_xtream_account(R"J({"user_info":{"auth":1,"status":"Active","exp_date":null,"max_connections":1},"server_info":{}})J");
  CHECK(r.ok() && r.value.expires == 0 && r.value.max_connections == 1);
  CHECK(iptv::parse_xtream_account(R"J({"user_info":{"auth":0}})J").error.kind == iptv::ErrorKind::Unauthorized);
  CHECK(iptv::parse_xtream_account(R"J({"user_info":{"auth":1,"status":"Expired"}})J").error.kind == iptv::ErrorKind::Expired);
  CHECK(iptv::parse_xtream_account("<html>nginx</html>").error.kind == iptv::ErrorKind::Parse);
  CHECK(iptv::parse_xtream_account("[]").error.kind == iptv::ErrorKind::Parse);
}

void test_xtream_lists() {
  auto c = iptv::parse_xtream_categories(R"J([{"category_id":"5","category_name":" News "},{"category_id":7,"category_name":null},{"x":1},"junk"])J");
  CHECK(c.ok() && c.value.size() == 2 && c.value[0].name == "News" && c.value[1].id == "7" && c.value[1].name == "Category 7");
  CHECK(iptv::parse_xtream_categories("{}").ok());  // some panels send {} for none
  auto l = iptv::parse_xtream_streams(
      R"J([{"num":1,"name":"One","stream_id":11,"stream_icon":"http://x/1.png","epg_channel_id":"one.de","category_id":"5","tv_archive":1,"tv_archive_duration":"3"},
          {"num":"2","name":"Two","stream_id":"12","stream_icon":null,"epg_channel_id":null,"category_id":5,"tv_archive":"0"},
          {"name":"No id"}, null, 5])J",
      Kind::Live);
  CHECK(l.ok() && l.value.size() == 2);
  CHECK(l.value[0].id == "11" && l.value[0].archive && l.value[0].archive_days == 3 && l.value[0].epg_id == "one.de");
  CHECK(l.value[1].num == 2 && l.value[1].image.empty() && l.value[1].category_id == "5" && !l.value[1].archive);
  auto v = iptv::parse_xtream_streams(
      R"J([{"name":"Film (2019)","stream_id":3,"rating":"7.5","container_extension":"mkv","added":"1700000000"},
          {"name":"Other","stream_id":4,"rating":"","rating_5based":4.5,"year":"2021"},
          {"name":"Bad","stream_id":5,"rating":"NaN"}])J",
      Kind::Movie);
  CHECK(v.ok() && v.value.size() == 3 && v.value[0].rating == 7.5 && v.value[0].ext == "mkv" && v.value[0].year == 2019);
  CHECK(v.value[1].rating == 9.0 && v.value[1].year == 2021 && v.value[2].rating == 0);
  auto s = iptv::parse_xtream_streams(R"J([{"name":"Show","series_id":9,"cover":"http://x/c.jpg","releaseDate":"2020-01-02","rating":"8"}])J", Kind::Series);
  CHECK(s.ok() && s.value[0].id == "9" && s.value[0].image == "http://x/c.jpg" && s.value[0].year == 2020);
  CHECK(!iptv::parse_xtream_streams("not json", Kind::Live).ok());
}

void test_xtream_details() {
  iptv::Entry m;
  m.kind = Kind::Movie;
  m.id = "3";
  m.name = "Film";
  auto r = iptv::parse_xtream_vod_info(
      R"J({"info":{"plot":"A plot.","cast":"A, B","director":"D","genre":"Drama","releasedate":"2018-04-01","duration":"01:52:00","rating":"6.6","movie_image":"http://x/p.jpg"},
          "movie_data":{"container_extension":"mp4"}})J",
      m);
  CHECK(r.ok() && r.value.plot == "A plot." && r.value.duration_s == 6720 && r.value.year == 2018 && r.value.ext == "mp4" &&
        r.value.image == "http://x/p.jpg");
  CHECK(iptv::parse_xtream_vod_info(R"J({"info":[]})J", m).ok());  // empty info as an array
  iptv::Entry show;
  show.kind = Kind::Series;
  show.id = "9";
  show.name = "Show";
  // episodes as an object of seasons
  auto si = iptv::parse_xtream_series_info(
      R"J({"seasons":[{"season_number":1,"name":"Season One"}],"info":{"plot":"P"},
          "episodes":{"2":[{"id":"22","episode_num":"1","title":"S2E1","container_extension":"mkv","info":{"duration_secs":1500}}],
                      "1":[{"id":"12","episode_num":2,"title":"S1E2"},{"id":"11","episode_num":1,"title":"S1E1","info":[]}]}})J",
      show);
  CHECK(si.ok() && si.value.seasons.size() == 2 && si.value.seasons[0].number == 1 && si.value.seasons[0].name == "Season One");
  CHECK(si.value.seasons[0].episodes.size() == 2 && si.value.seasons[0].episodes[0].id == "11");
  CHECK(si.value.seasons[1].episodes[0].duration_s == 1500 && si.value.seasons[1].episodes[0].series_id == "9");
  CHECK(si.value.show.plot == "P");
  // episodes as an array of arrays (other panels)
  si = iptv::parse_xtream_series_info(R"J({"episodes":[[{"id":"1","season":1,"episode_num":1}],[{"id":"2","season":2,"episode_num":1}]]})J", show);
  CHECK(si.ok() && si.value.seasons.size() == 2);
  CHECK(iptv::parse_xtream_series_info(R"J({"episodes":null,"seasons":null})J", show).ok());
}

void test_epg() {
  auto r = iptv::parse_xtream_epg(
      R"J({"epg_listings":[{"title":"TmV3cw==","description":"VG9kYXk=","start":"2026-12-12 20:00:00","end":"2026-12-12 20:30:00","start_timestamp":"1797105600","stop_timestamp":"1797107400","has_archive":1},
                          {"title":"Plain title!","start_timestamp":1797107400,"stop_timestamp":1797109200},
                          {"title":"","start_timestamp":1,"stop_timestamp":2},
                          {"title":"Ym9ndXM=","start_timestamp":5,"stop_timestamp":4}]})J");
  CHECK(r.ok() && r.value.size() == 2);
  CHECK(r.value[0].title == "News" && r.value[0].description == "Today" && r.value[0].has_archive && r.value[0].server_start == "2026-12-12 20:00:00");
  CHECK(r.value[1].title == "Plain title!");
  CHECK(iptv::parse_xtream_epg(R"J({"epg_listings":false})J").ok());
  CHECK(iptv::base64_decode("SGVsbG8=") == "Hello");
  CHECK(iptv::base64_decode("Not base64!") == "Not base64!");
  CHECK(iptv::parse_server_time("1970-01-02 00:00:00") == 86400);
}

void test_m3u() {
  const std::string pl =
      "\xEF\xBB\xBF#EXTM3U url-tvg=\"http://g/guide.xml.gz,http://g/2.xml\"\r\n"
      "#EXTINF:-1 tvg-id=\"one.de\" tvg-name=\"One\" tvg-logo=\"http://l/1.png\" group-title=\"News\" catchup=\"shift\" catchup-days=\"5\",One HD\r\n"
      "http://s/live/u/p/1.ts\r\n"
      "#EXTINF:-1 tvg-id=\"\" group-title=\"News\",Two, with a comma\n"
      "#EXTVLCOPT:http-user-agent=Foo\n"
      "http://s/live/u/p/2.ts\n"
      "#EXTINF:0,No group\n"
      "#EXTGRP:Music\n"
      "http://s/3.m3u8\n"
      "#EXTINF:-1 tvg-logo=\"http://l/m.jpg\" group-title=\"Films\",Some Film (2020)\n"
      "http://s/movie/u/p/10.mkv\n"
      "#EXTINF:-1 group-title=\"Shows\",Great Show S01 E02\n"
      "http://s/series/u/p/20.mp4\n"
      "#EXTINF:-1 group-title=\"Shows\",Great Show S01E01 Pilot\n"
      "http://s/series/u/p/19.mp4\n"
      "not a url\n";
  auto r = iptv::parse_m3u(pl);
  CHECK(r.ok());
  const auto& p = r.value;
  CHECK(p.epg_url == "http://g/guide.xml.gz");
  CHECK(p.live.size() == 3 && p.movies.size() == 1 && p.series_episodes.size() == 2);
  CHECK(p.live[0].name == "One HD" && p.live[0].epg_id == "one.de" && p.live[0].archive && p.live[0].archive_days == 5 &&
        p.live[0].catchup == "shift" && p.live[0].image == "http://l/1.png");
  CHECK(p.live[1].name == "Two, with a comma" && p.live[1].category_id == p.live[0].category_id);
  CHECK(p.live_groups.size() == 2 && p.live_groups[0].name == "News" && p.live_groups[0].count == 2 && p.live_groups[1].name == "Music");
  CHECK(p.movies[0].year == 2020 && p.movies[0].ext == "mkv");
  CHECK(!iptv::parse_m3u("<html>login</html>").ok());
  CHECK(iptv::parse_m3u("#EXTM3U\n").ok());
}

// A transport that answers from a map (Source tests).
class MapHttp : public net::Http {
 public:
  std::map<std::string, std::string> pages;
  std::string last_url;
  net::HttpResponse send(const net::HttpRequest& r) override {
    last_url = r.url;
    net::HttpResponse res;
    for (const auto& [k, v] : pages) {
      if (r.url.find(k) != std::string::npos) {
        res.status = 200;
        if (r.on_chunk) {
          // In small pieces, as a slow download would.
          for (size_t i = 0; i < v.size(); i += 7) r.on_chunk(v.data() + i, std::min<size_t>(7, v.size() - i));
        } else {
          res.body = v;
        }
        return res;
      }
    }
    res.status = 404;
    return res;
  }
};

std::string gzip(const std::string& in) {
  z_stream z{};
  deflateInit2(&z, 9, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
  std::string out(in.size() + 256, '\0');
  z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
  z.avail_in = static_cast<uInt>(in.size());
  z.next_out = reinterpret_cast<Bytef*>(&out[0]);
  z.avail_out = static_cast<uInt>(out.size());
  deflate(&z, Z_FINISH);
  out.resize(z.total_out);
  deflateEnd(&z);
  return out;
}

void test_xmltv_and_source_m3u() {
  const time_t now = std::time(nullptr);
  auto stamp = [](time_t t) {
    std::tm tm{};
    gmtime_r(&t, &tm);
    char b[32];
    std::strftime(b, sizeof(b), "%Y%m%d%H%M%S +0000", &tm);
    return std::string(b);
  };
  std::string xml = "<?xml version=\"1.0\"?><tv><channel id=\"one.de\"><display-name>One</display-name></channel>"
                    "<channel id=\"named\"><display-name>Two, with a comma</display-name></channel>";
  xml += "<programme start=\"" + stamp(now - 3600) + "\" stop=\"" + stamp(now - 600) + "\" channel=\"one.de\"><title lang=\"en\">Earlier &amp; Before</title></programme>";
  xml += "<programme start=\"" + stamp(now - 600) + "\" stop=\"" + stamp(now + 1200) + "\" channel=\"one.de\"><title>Now On</title><desc>About it</desc></programme>";
  xml += "<programme start=\"" + stamp(now + 1200) + "\" stop=\"" + stamp(now + 3000) + "\" channel=\"named\"><title><![CDATA[Next <b>Up</b>]]></title></programme>";
  xml += "<programme start=\"" + stamp(now) + "\" stop=\"" + stamp(now + 60) + "\" channel=\"unknown\"><title>Skip</title></programme></tv>";
  CHECK(iptv::parse_xmltv_time("20261212200000 +0100") == iptv::parse_xmltv_time("20261212190000 +0000"));

  MapHttp http;
  http.pages["/list.m3u"] =
      "#EXTM3U x-tvg-url=\"http://g/guide.xml.gz\"\n"
      "#EXTINF:-1 tvg-id=\"one.de\" group-title=\"News\" catchup=\"shift\",One\nhttp://s/1.ts\n"
      "#EXTINF:-1 group-title=\"News\" catchup=\"default\" catchup-source=\"http://s/2.ts?start={utc}&end={utcend}\",Two, with a comma\nhttp://s/2.ts\n";
  http.pages["/guide.xml.gz"] = gzip(xml);
  store::Profile prof;
  prof.type = store::Profile::Type::M3u;
  prof.m3u_url = "http://p/list.m3u";
  iptv::Source src(http, prof);
  auto acc = src.login();
  CHECK(acc.ok() && acc.value.live_count == 2);
  auto cats = src.categories(Kind::Live);
  CHECK(cats.ok() && cats.value.size() == 1);
  auto all = src.all(Kind::Live);
  CHECK(all.ok() && all.value.size() == 2);
  auto g = src.load_xmltv();
  CHECK(g.ok() && g.value == 3);
  auto e1 = src.epg(all.value[0], 4);
  CHECK(e1.ok() && e1.value.size() == 1 && e1.value[0].title == "Now On" && e1.value[0].description == "About it");
  auto e2 = src.epg(all.value[1], 4);  // no tvg-id: matched by name
  CHECK(e2.ok() && e2.value.size() == 1 && e2.value[0].title == "Next <b>Up</b>");
  auto arc = src.archive(all.value[0]);
  CHECK(arc.ok() && arc.value.size() == 2 && arc.value[0].title == "Earlier & Before" && arc.value[0].has_archive);
  // Catch-up addresses.
  const std::string u1 = src.catchup_url(all.value[0], arc.value[0]);
  CHECK(u1.rfind("http://s/1.ts?utc=" + std::to_string(arc.value[0].start) + "&lutc=", 0) == 0);
  const std::string u2 = src.catchup_url(all.value[1], arc.value[0]);
  CHECK(u2 == "http://s/2.ts?start=" + std::to_string(arc.value[0].start) + "&end=" + std::to_string(arc.value[0].end));
  CHECK(src.stream_url(all.value[0], store::LiveFormat::Hls) == "http://s/1.ts");
}

void test_source_xtream() {
  MapHttp http;
  http.pages["action=get_live_streams"] = R"J([{"num":1,"name":"A","stream_id":1,"category_id":"1"},{"num":2,"name":"B","stream_id":2,"category_id":"2"}])J";
  http.pages["tv.example.com:8080/player_api.php?username=u%40x&password=p%2Fw"] = R"J({"user_info":{"auth":1,"status":"Active"},"server_info":{}})J";
  store::Profile prof;
  prof.server = "tv.example.com:8080/player_api.php";
  prof.username = "u@x";
  prof.password = "p/w";
  iptv::Source src(http, prof);
  auto acc = src.login();
  CHECK(acc.ok());
  CHECK(http.last_url.rfind("http://tv.example.com:8080/player_api.php?username=u%40x&password=p%2Fw", 0) == 0);
  auto all = src.all(Kind::Live);
  CHECK(all.ok() && all.value.size() == 2);
  auto one = src.entries(Kind::Live, "2");  // cut from the full list, no new request
  CHECK(one.ok() && one.value.size() == 1 && one.value[0].name == "B");
  CHECK(src.stream_url(all.value[0], store::LiveFormat::Ts) == "http://tv.example.com:8080/live/u@x/p%2Fw/1.ts");
  CHECK(src.stream_url(all.value[0], store::LiveFormat::Hls) == "http://tv.example.com:8080/live/u@x/p%2Fw/1.m3u8");
  iptv::Entry ep;
  ep.kind = Kind::Episode;
  ep.id = "77";
  ep.ext = "mkv";
  CHECK(src.stream_url(ep, store::LiveFormat::Ts) == "http://tv.example.com:8080/series/u@x/p%2Fw/77.mkv");
  iptv::Programme p;
  p.server_start = "2026-12-12 20:00:00";
  p.start = 1000;
  p.end = 1000 + 45 * 60;
  CHECK(src.catchup_url(all.value[0], p) == "http://tv.example.com:8080/timeshift/u@x/p%2Fw/45/2026-12-12:20-00/1.ts");
  // A server that is down.
  store::Profile bad = prof;
  bad.server = "http://nowhere";
  iptv::Source down(http, bad);
  CHECK(!down.login().ok());
}

void test_refresh() {
  MapHttp http;
  http.pages["action=get_live_categories"] = R"J([{"category_id":"1","category_name":"News"},{"category_id":"2","category_name":"Sport"}])J";
  http.pages["action=get_live_streams"] = R"J([{"num":1,"name":"A","stream_id":1,"category_id":"1"}])J";
  http.pages["action=get_vod_streams"] = R"J([{"name":"Film","stream_id":9,"category_id":"7"}])J";
  store::Profile prof;
  prof.server = "tv.example.com";
  prof.username = "u";
  prof.password = "p";
  iptv::Source src(http, prof);
  CHECK(src.categories(Kind::Live).value.size() == 2);
  CHECK(src.entries(Kind::Live, "1").value.size() == 1);
  CHECK(src.all(Kind::Live).value.size() == 1);
  CHECK(src.all(Kind::Movie).value.size() == 1);
  // The server changes: the kept lists stay until a refresh.
  http.pages["action=get_live_categories"] = R"J([{"category_id":"1","category_name":"News"}])J";
  http.pages["action=get_live_streams"] = R"J([{"num":1,"name":"A","stream_id":1,"category_id":"1"},{"num":2,"name":"B","stream_id":2,"category_id":"1"}])J";
  http.pages["action=get_vod_streams"] = "[]";
  CHECK(src.entries(Kind::Live, "1").value.size() == 1);
  CHECK(src.revision(Kind::Live) == 0);
  CHECK(src.refresh(Kind::Live, "1").ok());
  CHECK(src.revision(Kind::Live) == 1);
  CHECK(src.revision(Kind::Movie) == 0);
  CHECK(src.categories(Kind::Live).value.size() == 1);
  CHECK(src.entries(Kind::Live, "1").value.size() == 2);
  CHECK(src.all(Kind::Live).value.size() == 2);
  CHECK(src.all(Kind::Movie).value.size() == 1);  // another kind is not touched
  // The server is down, or fails half way: everything stays.
  const auto live = http.pages["action=get_live_streams"];
  http.pages.erase("action=get_live_streams");
  http.pages["action=get_live_categories"] = "[]";
  CHECK(!src.refresh(Kind::Live, "1").ok());
  CHECK(src.categories(Kind::Live).value.size() == 1);
  CHECK(src.entries(Kind::Live, "1").value.size() == 2);
  CHECK(src.revision(Kind::Live) == 1);

  // A playlist is read again as a whole.
  MapHttp web;
  web.pages["list.m3u"] = "#EXTM3U\n#EXTINF:-1 group-title=\"G\",One\nhttp://x/1.ts\n";
  store::Profile m3u;
  m3u.type = store::Profile::Type::M3u;
  m3u.m3u_url = "http://h/list.m3u";
  iptv::Source pl(web, m3u);
  CHECK(pl.login().ok());
  CHECK(pl.all(Kind::Live).value.size() == 1);
  web.pages["list.m3u"] += "#EXTINF:-1 group-title=\"H\",Two\nhttp://x/2.ts\n";
  CHECK(pl.refresh(Kind::Live, "").ok());
  CHECK(pl.all(Kind::Live).value.size() == 2);
  CHECK(pl.categories(Kind::Live).value.size() == 2);
  CHECK(pl.revision(Kind::Movie) == 1);
  web.pages.clear();
  CHECK(!pl.refresh(Kind::Live, "").ok());
  CHECK(pl.all(Kind::Live).value.size() == 2);
}

void test_redact() {
  const std::string t = log::redact("opening http://tv.example.com:8080/live/user/secret/12.ts now, https://u:p@h.tv/x?password=y");
  CHECK(t.find("secret") == std::string::npos && t.find("user") == std::string::npos && t.find("u:p") == std::string::npos);
  CHECK(t.find("tv.example.com:8080") != std::string::npos && t.find(" now") != std::string::npos);
}

// The playlist of a channel, as Xtream servers and playlists give it: one variant stays.
void test_variant() {
  const std::string master =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2300000,RESOLUTION=1280x720\n"
      "mid.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=6000000,RESOLUTION=1920x1080\nhigh.m3u8\n";
  const std::string one = player::one_variant(master, "http://h/live/u/p/5.m3u8", 2500000);
  CHECK(one.find("http://h/live/u/p/mid.m3u8") != std::string::npos);
  CHECK(one.find("low") == std::string::npos && one.find("high") == std::string::npos);
  CHECK(player::one_variant("#EXTM3U\n#EXTINF:6,\na.ts\n", "http://h/x.m3u8", 2500000).empty());
}

void test_fuzz() {
  // Random bytes and cut-off answers must never crash a parser.
  std::mt19937 rng(7);
  const std::string seeds[] = {
      R"J([{"num":1,"name":"One","stream_id":11,"stream_icon":"http://x/1.png","category_id":"5","tv_archive":1}])J",
      R"J({"episodes":{"1":[{"id":"12","episode_num":2,"title":"S1E2","info":{"duration":"00:42:00"}}]}})J",
      R"J({"epg_listings":[{"title":"TmV3cw==","start_timestamp":"1","stop_timestamp":"2"}]})J",
      "#EXTM3U\n#EXTINF:-1 tvg-id=\"a\" group-title=\"G\",N\nhttp://x\n"};
  for (const auto& seed : seeds) {
    for (int i = 0; i < 400; ++i) {
      std::string s = seed;
      const int n = 1 + static_cast<int>(rng() % 6);
      for (int k = 0; k < n && !s.empty(); ++k) {
        const size_t at = rng() % s.size();
        switch (rng() % 3) {
          case 0: s[at] = static_cast<char>(rng() % 256); break;
          case 1: s.erase(at, 1 + rng() % 4); break;
          default: s = s.substr(0, at); break;
        }
      }
      iptv::Entry e;
      (void)iptv::parse_xtream_streams(s, Kind::Live);
      (void)iptv::parse_xtream_series_info(s, e);
      (void)iptv::parse_xtream_vod_info(s, e);
      (void)iptv::parse_xtream_epg(s);
      (void)iptv::parse_xtream_account(s);
      (void)iptv::parse_m3u(s);
      iptv::XmltvParser x(nullptr, 0, 4000000000);
      x.feed(s.data(), s.size());
      x.finish();
    }
  }
  CHECK(true);
}

// Numbers no provider should send. The sanitizer build stops at any overflow.
void test_absurd_numbers() {
  const std::string text = "A guide text that is much longer than four letters, \xC3\xA4 \xF0\x9F\x93\xBA";
  CHECK(iptv::base64_decode("QSBndWlkZSB0ZXh0IHRoYXQgaXMgbXVjaCBsb25nZXIgdGhhbiBmb3VyIGxldHRlcnMsIMOkIPCfk7o=") == text);

  auto live = iptv::parse_xtream_streams(
      R"J([{"stream_id":1,"name":"A","tv_archive":1,"tv_archive_duration":30000},
          {"stream_id":2,"name":"B","tv_archive":1,"tv_archive_duration":"4294967296","num":99999999999},
          {"stream_id":3,"name":"C","tv_archive":1,"tv_archive_duration":-5,"num":1e300}])J", Kind::Live);
  CHECK(live.ok() && live.value.size() == 3);
  CHECK(live.value[0].archive_days == iptv::kMaxArchiveDays && live.value[1].archive_days == iptv::kMaxArchiveDays);
  CHECK(live.value[2].archive_days == 0 && live.value[2].num == 0 && live.value[1].num > 0);

  auto films = iptv::parse_xtream_streams(
      R"J([{"stream_id":1,"name":"A","episode_run_time":99999999},{"stream_id":2,"name":"B","episode_run_time":"9223372036854775807"},
          {"stream_id":3,"name":"C","episode_run_time":90}])J", Kind::Movie);
  CHECK(films.ok() && films.value[0].duration_s == 0 && films.value[1].duration_s == 0 && films.value[2].duration_s == 5400);
  for (const char* info : {R"J({"info":{"duration_secs":99999999999}})J", R"J({"info":{"duration":"999999:00:00"}})J",
                           R"J({"info":{"episode_run_time":9223372036854775807}})J"}) {
    auto m = iptv::parse_xtream_vod_info(info, iptv::Entry());
    CHECK(m.ok() && m.value.duration_s == 0);
  }
  CHECK(iptv::duration_text(2147483647) == "596523h 14m" && iptv::duration_text(5429) == "1h 30m" && iptv::duration_text(5430) == "1h 31m");

  auto pl = iptv::parse_m3u(
      "#EXTM3U\n#EXTINF:-1 tvg-chno=\"2147483647\" catchup=\"shift\" catchup-days=\"99999999999\",A\nhttp://x/1\n"
      "#EXTINF:-1 catchup-days=\"30000\",B\nhttp://x/2\n#EXTINF:-1 timeshift=\"7\",C\nhttp://x/3\n");
  CHECK(pl.ok() && pl.value.live.size() == 3);
  CHECK(pl.value.live[0].num == 1 && pl.value.live[1].num == 2);
  CHECK(pl.value.live[0].archive_days == iptv::kMaxArchiveDays && pl.value.live[1].archive_days == iptv::kMaxArchiveDays &&
        pl.value.live[2].archive_days == 7);

  CHECK(iptv::parse_server_time("-2147483648-01-01 00:00:00") == 0 && iptv::parse_server_time("2026--2147483648-01 00:00:00") == 0);
  auto acc = iptv::parse_xtream_account(R"J({"user_info":{"auth":1,"status":"Active","exp_date":"-9223372036854775808"}})J");
  CHECK(acc.ok() && acc.value.expires == 0);

  // The past programmes of a channel with an absurd archive, also when it comes from elsewhere than a parser.
  const long long now = std::time(nullptr);
  MapHttp http;
  http.pages["action=get_simple_data_table"] =
      R"J({"epg_listings":[{"title":"UGFzdA==","start_timestamp":)J" + std::to_string(now - 7200) + R"J(,"stop_timestamp":)J" +
      std::to_string(now - 3600) + R"J(,"has_archive":1},{"title":"SHVnZQ==","start_timestamp":5,"stop_timestamp":9223372036854775807}]})J";
  store::Profile prof;
  prof.server = "h";
  prof.username = "u";
  iptv::Source src(http, prof);
  src.set_epg_offset(60);
  iptv::Entry ch;
  ch.id = "1";
  ch.archive = true;
  for (int days : {30000, 2147483647}) {
    ch.archive_days = days;
    auto arc = src.archive(ch);
    CHECK(arc.ok() && arc.value.size() == 1 && arc.value[0].title == "Past");
  }
}

void test_store() {
  char tmpl[] = "/tmp/smartzeros_store_XXXXXX";
  const std::string dir = mkdtemp(tmpl);
  store::Config c;
  store::Profile p;
  p.id = "abc123";
  p.name = "Home";
  p.type = store::Profile::Type::M3u;
  p.m3u_url = "http://x/list.m3u";
  c.profiles.push_back(p);
  c.active_profile = "abc123";
  c.live_format = store::LiveFormat::Hls;
  c.epg_offset_min = -90;
  CHECK(store::save(dir, c));
  bool damaged = true;
  store::Config l = store::load(dir, &damaged);
  CHECK(!damaged && l.profiles.size() == 1 && l.active() && l.active()->m3u_url == "http://x/list.m3u" &&
        l.live_format == store::LiveFormat::Hls && l.epg_offset_min == -90);
  {
    FILE* f = std::fopen((dir + "/config.json").c_str(), "w");
    std::fputs("{broken", f);
    std::fclose(f);
  }
  l = store::load(dir, &damaged);
  CHECK(damaged && l.profiles.empty());

  store::Library lib(dir, "abc123");
  iptv::Entry ch;
  ch.kind = Kind::Live;
  ch.id = "5";
  ch.name = "Five";
  ch.archive = true;
  ch.archive_days = 3;
  iptv::Entry ep;
  ep.kind = Kind::Episode;
  ep.id = "9";
  ep.series_id = "s1";
  ep.series_name = "Show";
  ep.season = 1;
  ep.episode = 2;
  CHECK(lib.toggle_favorite(ch) && lib.is_favorite(ch));
  lib.record(ep, 100, 1000);
  lib.record(ch, 0, 0);
  lib.record(ep, 950, 1000);  // moves to the front, updated
  store::Library again(dir, "abc123");
  CHECK(again.is_favorite(ch) && again.favorites(Kind::Live).size() == 1 && again.favorites(Kind::Live)[0].archive_days == 3);
  CHECK(again.history().size() == 2 && again.history()[0].entry.id == "9" && again.history()[0].finished());
  CHECK(again.last_episode("s1") && again.last_episode("s1")->entry.episode == 2);
  CHECK(!again.toggle_favorite(ch) && !again.is_favorite(ch));
  if (std::system(("rm -rf " + dir).c_str()) != 0) std::fprintf(stderr, "cleanup failed\n");
}

void test_format() {
  CHECK(iptv::format_time(3723) == "1:02:03");
  CHECK(iptv::format_time(65) == "1:05");
  CHECK(iptv::duration_text(6720) == "1h 52m");
  iptv::Entry e;
  e.year = 2019;
  e.rating = 7.8;
  e.duration_s = 3000;
  e.genre = "Drama, Crime";
  CHECK(iptv::info_line(e) == "2019 \xC2\xB7 \xE2\x98\x85 7.8 \xC2\xB7 50m \xC2\xB7 Drama");
  CHECK(iptv::looks_adult("XXX Adults 18+") && !iptv::looks_adult("Sports"));
  CHECK(iptv::xml_unescape("a &amp; b &#233; &#x41;") == "a & b \xC3\xA9 A");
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
  using smartzeros::ui::Key;
  CHECK(smartzeros::ui::map_evdev_key(30, false).ch == 'a');
  CHECK(smartzeros::ui::map_evdev_key(30, true).ch == 'A');
  CHECK(smartzeros::ui::map_evdev_key(26, false, smartzeros::ui::KeyLayout::Cp0).ch == '!');
  CHECK(smartzeros::ui::map_evdev_key(103, false).key == Key::Up);
  CHECK(smartzeros::ui::map_evdev_key(9999, false).key == Key::None);
  CHECK(smartzeros::ui::translate_navigation_key({Key::Char, 'f', false}).key == Key::Up);
}

void test_hdmi_detect() {
  char tmpl[] = "/tmp/smartzeros_drm_XXXXXX";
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
  char t1[] = "/tmp/smartzeros_run_XXXXXX";
  char t2[] = "/tmp/smartzeros_x11_XXXXXX";
  const std::string run = mkdtemp(t1), x11 = mkdtemp(t2);
  setenv("SMARTZEROS_RUNTIME_DIR", run.c_str(), 1);
  setenv("SMARTZEROS_X11_DIR", x11.c_str(), 1);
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
  unsetenv("SMARTZEROS_RUNTIME_DIR");
  unsetenv("SMARTZEROS_X11_DIR");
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

void test_title_search() {
  std::vector<std::string> t;
  for (const char* n : {"The Godfather", "Amélie", "Father of the Bride", "ÉCOLE", "فِيلم أحمد", "المدرسة", "مصطفى", "君の名は"}) t.push_back(iptv::fold(n));
  auto find = [&t](const char* q) { return iptv::search_titles(t, q); };
  using V = std::vector<int>;
  CHECK(find("") == (V{0, 1, 2, 3, 4, 5, 6, 7}) && find("  ").size() == 8);
  CHECK(find("father") == (V{2, 0}));  // the one that starts with it first
  CHECK(find("father the") == (V{2, 0}) && find("god  THE") == (V{0}));
  CHECK(find("amelie") == (V{1}) && find("AMÉLIE") == (V{1}) && find("ecole") == (V{3}));
  CHECK(find("احمد") == (V{4}) && find("أحمد") == (V{4}) && find("فيلم") == (V{4}));
  CHECK(find("مدرسه") == (V{5}) && find("مصطفي") == (V{6}) && find("名") == (V{7}));
  CHECK(find("zzz").empty());
  CHECK(iptv::fold("\xC3") == "\xC3" && iptv::fold("a\xD8") == "a\xD8");  // cut in the middle of a letter
}

}  // namespace

int main() {
  test_xtream_account();
  test_xtream_lists();
  test_xtream_details();
  test_epg();
  test_m3u();
  test_xmltv_and_source_m3u();
  test_source_xtream();
  test_refresh();
  test_redact();
  test_variant();
  test_fuzz();
  test_absurd_numbers();
  test_store();
  test_format();
  test_pictures();
  test_worker();
  test_keys();
  test_hdmi_detect();
  test_desktop_detect();
  test_audio_choice();
  test_title_search();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
