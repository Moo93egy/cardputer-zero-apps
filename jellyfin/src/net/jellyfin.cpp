#include "net/jellyfin.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <random>

#include "core/log.h"
#include "net/url.h"

namespace finch::jf {
namespace {

using nlohmann::json;

constexpr const char* kFields = "Overview,ChildCount,PrimaryImageAspectRatio,Genres";
// Ask for the image tags of each item (one of each kind is enough for cards and backdrops).
constexpr const char* kImages = "EnableImages=true&ImageTypeLimit=1&EnableImageTypes=Primary,Backdrop,Thumb";

std::string header_escape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\' || c == '\r' || c == '\n') continue;
    out += c;
  }
  return out;
}

ErrorKind kind_for(long status) {
  if (status == 0) return ErrorKind::Network;
  if (status == 401 || status == 403) return ErrorKind::Unauthorized;
  if (status == 404) return ErrorKind::NotFound;
  return ErrorKind::Http;
}

std::string message_for(const net::HttpResponse& r) {
  if (r.status == 0) return r.error.empty() ? "no answer from the server" : r.error;
  if (r.status == 401 || r.status == 403) return "the server refused the sign-in";
  if (r.status == 404) return "not found on the server";
  return "server error " + std::to_string(r.status);
}

std::string query_string(const ItemQuery& q, const std::string& user_id, bool with_user) {
  std::string s;
  auto add = [&s](const char* k, const std::string& v) {
    if (v.empty()) return;
    s += s.empty() ? "?" : "&";
    s += k;
    s += "=";
    s += net::url_encode(v);
  };
  if (with_user) add("userId", user_id);
  add("ParentId", q.parent_id);
  add("IncludeItemTypes", q.include_types);
  add("SortBy", q.sort_by);
  add("SortOrder", q.sort_order);
  add("searchTerm", q.search);
  add("Filters", q.filters);
  add("ArtistIds", q.artist_id);
  add("Recursive", q.recursive ? "true" : "false");
  add("StartIndex", std::to_string(q.start));
  add("Limit", std::to_string(q.limit));
  add("Fields", kFields);
  add("EnableTotalRecordCount", "true");
  s += s.empty() ? "?" : "&";
  s += kImages;
  return s;
}

}  // namespace

std::string random_hex(int bytes) {
  static thread_local std::mt19937_64 rng(std::random_device{}() ^
                                           static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (int i = 0; i < bytes; ++i) {
    const auto b = static_cast<unsigned>(rng() & 0xff);
    out += hex[b >> 4];
    out += hex[b & 15];
  }
  return out;
}

Client::Client(net::Http& http, ClientInfo info, std::string base_url)
    : http_(http), info_(std::move(info)), base_(net::normalize_base(base_url)) {}

void Client::set_session(const Session& s) {
  std::lock_guard<std::mutex> lock(mutex_);
  session_ = s;
}

Session Client::session() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return session_;
}

std::string Client::auth_header() const {
  const Session s = session();
  std::string h = "MediaBrowser Client=\"" + header_escape(info_.client) + "\", Device=\"" +
                  header_escape(info_.device) + "\", DeviceId=\"" + header_escape(info_.device_id) +
                  "\", Version=\"" + header_escape(info_.version) + "\"";
  if (!s.token.empty()) h += ", Token=\"" + header_escape(s.token) + "\"";
  return h;
}

net::HttpResponse Client::get(const std::string& path, long timeout_ms, const char* accept) {
  net::HttpRequest req;
  req.url = base_ + path;
  req.timeout_ms = timeout_ms;
  req.headers.push_back({"Authorization", auth_header()});
  req.headers.push_back({"Accept", accept});
  auto r = http_.send(req);
  if (r.status != 200) log::warn("GET %s -> %ld %s", path.c_str(), r.status, r.error.c_str());
  return r;
}

net::HttpResponse Client::post(const std::string& path, const std::string& body, long timeout_ms) {
  net::HttpRequest req;
  req.method = "POST";
  req.url = base_ + path;
  req.body = body.empty() ? "{}" : body;
  req.timeout_ms = timeout_ms;
  req.headers.push_back({"Authorization", auth_header()});
  req.headers.push_back({"Accept", "application/json"});
  auto r = http_.send(req);
  if (r.status < 200 || r.status >= 300) log::warn("POST %s -> %ld %s", path.c_str(), r.status, r.error.c_str());
  return r;
}

net::HttpResponse Client::del(const std::string& path) {
  net::HttpRequest req;
  req.method = "DELETE";
  req.url = base_ + path;
  req.headers.push_back({"Authorization", auth_header()});
  return http_.send(req);
}

net::HttpResponse Client::get_with_fallback(const std::string& modern, const std::string& legacy) {
  if (legacy_routes_ == 1) return get(legacy);
  auto r = get(modern);
  if (r.status == 404 || r.status == 405) {
    auto old = get(legacy);
    if (old.status == 200) legacy_routes_ = 1;
    return old;
  }
  if (r.status == 200) legacy_routes_ = 0;
  return r;
}

template <typename T>
Result<T> Client::check(const net::HttpResponse& r, Result<T> (*parse)(const std::string&)) {
  if (r.status != 200) return Result<T>::fail(kind_for(r.status), message_for(r), r.status);
  return parse(r.body);
}

Result<PublicInfo> Client::public_info(long timeout_ms) {
  return check(get("/System/Info/Public", timeout_ms), parse_public_info);
}

Result<Session> Client::authenticate(const std::string& user, const std::string& password) {
  const json body = {{"Username", user}, {"Pw", password}};
  auto r = post("/Users/AuthenticateByName", body.dump(-1, ' ', false, json::error_handler_t::replace));
  if (r.status == 401) return Result<Session>::fail(ErrorKind::Unauthorized, "Wrong user name or password", 401);
  return check(r, parse_auth);
}

Result<QuickConnectState> Client::quick_connect_initiate() {
  auto r = post("/QuickConnect/Initiate", "");
  if (r.status == 401 || r.status == 403 || r.status == 404) {
    return Result<QuickConnectState>::fail(ErrorKind::Invalid, "Quick Connect is off on this server", r.status);
  }
  return check(r, parse_quick_connect);
}

Result<QuickConnectState> Client::quick_connect_check(const std::string& secret) {
  return check(get("/QuickConnect/Connect?secret=" + net::url_encode(secret), 6000), parse_quick_connect);
}

Result<Session> Client::quick_connect_authenticate(const std::string& secret) {
  const json body = {{"Secret", secret}};
  return check(post("/Users/AuthenticateWithQuickConnect", body.dump()), parse_auth);
}

void Client::logout() { post("/Sessions/Logout", "", 3000); }

Result<ItemPage> Client::views() {
  const std::string uid = session().user_id;
  return check(get_with_fallback("/UserViews?userId=" + uid, "/Users/" + uid + "/Views"), parse_items);
}

Result<ItemPage> Client::resume(int limit) {
  const std::string uid = session().user_id;
  const std::string q = "Limit=" + std::to_string(limit) + "&MediaTypes=Video&Fields=" + kFields + "&" + kImages;
  return check(get_with_fallback("/UserItems/Resume?userId=" + uid + "&" + q, "/Users/" + uid + "/Items/Resume?" + q),
               parse_items);
}

Result<ItemPage> Client::next_up(int limit, const std::string& series_id) {
  const std::string uid = session().user_id;
  std::string q = "/Shows/NextUp?userId=" + uid + "&Limit=" + std::to_string(limit) + "&Fields=" + kFields + "&" + kImages;
  if (!series_id.empty()) q += "&SeriesId=" + net::url_encode(series_id);
  return check(get(q), parse_items);
}

Result<ItemPage> Client::latest(const std::string& parent_id, int limit) {
  const std::string uid = session().user_id;
  const std::string q = "ParentId=" + net::url_encode(parent_id) + "&Limit=" + std::to_string(limit) + "&Fields=" + kFields +
                        "&" + kImages;
  return check(get_with_fallback("/Items/Latest?userId=" + uid + "&" + q, "/Users/" + uid + "/Items/Latest?" + q),
               parse_items);
}

Result<std::string> Client::image(const ImageRef& ref, int w, int h) {
  if (!ref.valid()) return Result<std::string>::fail(ErrorKind::Invalid, "no image");
  const std::string path = "/Items/" + net::url_encode(ref.item_id) + "/Images/" + net::url_encode(ref.type) +
                           "?fillWidth=" + std::to_string(w) + "&fillHeight=" + std::to_string(h) +
                           "&quality=80&format=Jpg&tag=" + net::url_encode(ref.tag);
  net::HttpResponse r = get(path, 8000, "image/jpeg,image/*");
  if (r.status != 200) return Result<std::string>::fail(kind_for(r.status), message_for(r), r.status);
  if (r.body.empty() || r.body.size() > 2 * 1024 * 1024) return Result<std::string>::fail(ErrorKind::Parse, "bad image");
  return Result<std::string>::of(std::move(r.body));
}

Result<ItemPage> Client::items(const ItemQuery& q) {
  const std::string uid = session().user_id;
  return check(get_with_fallback("/Items" + query_string(q, uid, true), "/Users/" + uid + "/Items" + query_string(q, uid, false)),
               parse_items);
}

Result<Item> Client::item(const std::string& id) {
  const std::string uid = session().user_id;
  return check(get_with_fallback("/Items/" + net::url_encode(id) + "?userId=" + uid,
                                 "/Users/" + uid + "/Items/" + net::url_encode(id)),
               parse_item);
}

Result<PlaybackInfo> Client::playback_info(const std::string& item_id) {
  const std::string uid = session().user_id;
  auto r = post("/Items/" + net::url_encode(item_id) + "/PlaybackInfo?userId=" + uid, "{}");
  auto res = check(r, parse_playback_info);
  if (!res.ok()) {
    // Old servers or odd items: play the item as its own source with our own session id.
    log::warn("playback info failed (%s), using defaults", res.error.message.c_str());
    PlaybackInfo p;
    p.media_source_id = item_id;
    p.play_session_id = random_hex(16);
    return Result<PlaybackInfo>::of(p);
  }
  if (res.value.play_session_id.empty()) res.value.play_session_id = random_hex(16);
  return res;
}

std::string Client::video_url(const Item& item, const PlaybackInfo& pb, const StreamOptions& o) const {
  const Session s = session();
  // Always ask the server for a small H.264 stream: the CP0 decodes in software, and a 320 px
  // stream keeps the CPU, the RAM and the Wi-Fi far from their limits.
  std::string u = base_ + "/Videos/" + net::url_encode(item.id) + "/master.m3u8?MediaSourceId=" +
                  net::url_encode(pb.media_source_id) + "&PlaySessionId=" + net::url_encode(pb.play_session_id) +
                  "&DeviceId=" + net::url_encode(info_.device_id) + "&ApiKey=" + net::url_encode(s.token) +
                  "&VideoCodec=h264&AudioCodec=aac,mp3&MaxWidth=" + std::to_string(o.max_width) +
                  "&VideoBitrate=" + std::to_string(o.video_bitrate) + "&AudioBitrate=" + std::to_string(o.audio_bitrate) +
                  "&MaxAudioChannels=2&TranscodingMaxAudioChannels=2&SegmentContainer=ts&MinSegments=1"
                  "&BreakOnNonKeyFrames=True&h264-profile=high,main,baseline&h264-level=" + std::to_string(o.h264_level);
  if (o.max_height > 0) u += "&MaxHeight=" + std::to_string(o.max_height);
  if (o.max_framerate > 0) u += "&MaxFramerate=" + std::to_string(o.max_framerate);
  if (o.audio_stream_index >= 0) u += "&AudioStreamIndex=" + std::to_string(o.audio_stream_index);
  if (o.subtitle_stream_index >= 0) {
    u += "&SubtitleStreamIndex=" + std::to_string(o.subtitle_stream_index) + "&SubtitleMethod=Encode";
  }
  return u;
}

std::string Client::audio_url(const Item& item, const std::string& play_session_id, const StreamOptions& o) const {
  const Session s = session();
  return base_ + "/Audio/" + net::url_encode(item.id) + "/universal?UserId=" + net::url_encode(s.user_id) +
         "&DeviceId=" + net::url_encode(info_.device_id) + "&ApiKey=" + net::url_encode(s.token) +
         "&PlaySessionId=" + net::url_encode(play_session_id) + "&MaxStreamingBitrate=" +
         std::to_string(std::max(o.audio_bitrate, 128000)) +
         "&Container=mp3,aac,m4a%7Caac,m4b%7Caac,flac,ogg,opus,webma,wav&TranscodingContainer=mp3"
         "&TranscodingProtocol=http&AudioCodec=mp3&MaxAudioChannels=2";
}

void Client::report_start(const std::string& item_id, const std::string& msid, const std::string& sid,
                          int64_t ticks, bool audio) {
  const json body = {{"ItemId", item_id},      {"MediaSourceId", msid}, {"PlaySessionId", sid},
                     {"PositionTicks", ticks}, {"CanSeek", true},       {"IsPaused", false},
                     {"PlayMethod", audio ? "DirectStream" : "Transcode"}};
  post("/Sessions/Playing", body.dump(), 5000);
}

void Client::report_progress(const std::string& item_id, const std::string& msid, const std::string& sid,
                             int64_t ticks, bool paused, bool audio) {
  const json body = {{"ItemId", item_id},      {"MediaSourceId", msid}, {"PlaySessionId", sid},
                     {"PositionTicks", ticks}, {"CanSeek", true},       {"IsPaused", paused},
                     {"PlayMethod", audio ? "DirectStream" : "Transcode"}, {"EventName", "timeupdate"}};
  post("/Sessions/Playing/Progress", body.dump(), 5000);
}

void Client::report_stopped(const std::string& item_id, const std::string& msid, const std::string& sid,
                            int64_t ticks) {
  const json body = {{"ItemId", item_id}, {"MediaSourceId", msid}, {"PlaySessionId", sid}, {"PositionTicks", ticks}};
  post("/Sessions/Playing/Stopped", body.dump(), 4000);
  // Ask the server to stop the transcode right away (frees its CPU).
  del("/Videos/ActiveEncodings?DeviceId=" + net::url_encode(info_.device_id) + "&PlaySessionId=" + net::url_encode(sid));
}

void Client::set_played(const std::string& item_id, bool played) {
  const std::string uid = session().user_id;
  const std::string path = "/UserPlayedItems/" + net::url_encode(item_id) + "?userId=" + uid;
  auto r = played ? post(path, "") : del(path);
  if (r.status == 404) {
    const std::string legacy = "/Users/" + uid + "/PlayedItems/" + net::url_encode(item_id);
    played ? post(legacy, "") : del(legacy);
  }
}

void Client::set_favorite(const std::string& item_id, bool favorite) {
  const std::string uid = session().user_id;
  const std::string path = "/UserFavoriteItems/" + net::url_encode(item_id) + "?userId=" + uid;
  auto r = favorite ? post(path, "") : del(path);
  if (r.status == 404) {
    const std::string legacy = "/Users/" + uid + "/FavoriteItems/" + net::url_encode(item_id);
    favorite ? post(legacy, "") : del(legacy);
  }
}

std::vector<std::pair<std::string, std::string>> discover_servers(int timeout_ms) {
  std::vector<std::pair<std::string, std::string>> out;
  const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return out;
  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(7359);
  to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
  const char msg[] = "Who is JellyfinServer?";
  sendto(fd, msg, sizeof(msg) - 1, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));

  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  for (;;) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
    if (left <= 0) break;
    pollfd p{fd, POLLIN, 0};
    if (poll(&p, 1, static_cast<int>(left)) <= 0) break;
    char buf[2048];
    const ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) continue;
    const json j = json::parse(std::string(buf, static_cast<size_t>(n)), nullptr, false);
    if (!j.is_object()) continue;
    auto get = [&j](const char* k) {
      auto it = j.find(k);
      return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    const std::string addr = get("Address");
    if (addr.empty()) continue;
    bool dup = false;
    for (const auto& e : out) dup = dup || e.second == addr;
    if (!dup) out.push_back({get("Name").empty() ? addr : get("Name"), addr});
  }
  close(fd);
  return out;
}

}  // namespace finch::jf
