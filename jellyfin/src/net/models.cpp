#include "net/models.h"

#include <cstdio>
#include <cstdlib>
#include <nlohmann/json.hpp>

namespace finch::jf {
namespace {

using nlohmann::json;

// Safe getters: Jellyfin sends null for many fields and json::value() would throw on them.
std::string str(const json& j, const char* key) {
  if (!j.is_object()) return {};
  auto it = j.find(key);
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

int64_t i64(const json& j, const char* key, int64_t fallback = 0) {
  if (!j.is_object()) return fallback;
  auto it = j.find(key);
  if (it == j.end()) return fallback;
  if (it->is_number_integer()) return it->get<int64_t>();
  if (it->is_number_float()) {
    const double d = it->get<double>();
    if (d > -9.2e18 && d < 9.2e18) return static_cast<int64_t>(d);
  }
  return fallback;
}

int i32(const json& j, const char* key, int fallback = 0) {
  const int64_t v = i64(j, key, fallback);
  return (v > 2147483647LL || v < -2147483647LL) ? fallback : static_cast<int>(v);
}

double num(const json& j, const char* key) {
  if (!j.is_object()) return 0;
  auto it = j.find(key);
  return (it != j.end() && it->is_number()) ? it->get<double>() : 0.0;
}

bool flag(const json& j, const char* key) {
  if (!j.is_object()) return false;
  auto it = j.find(key);
  return it != j.end() && it->is_boolean() && it->get<bool>();
}

const json* child(const json& j, const char* key) {
  if (!j.is_object()) return nullptr;
  auto it = j.find(key);
  return it == j.end() ? nullptr : &*it;
}

// Parses with exceptions turned off: a bad body gives a "discarded" value.
bool parse_json(const std::string& body, json& out) {
  out = json::parse(body, nullptr, /*allow_exceptions=*/false);
  return !out.is_discarded();
}

Item to_item(const json& j) {
  Item it;
  it.id = str(j, "Id");
  it.name = str(j, "Name");
  it.type = str(j, "Type");
  it.collection_type = str(j, "CollectionType");
  it.media_type = str(j, "MediaType");
  it.series_name = str(j, "SeriesName");
  it.series_id = str(j, "SeriesId");
  it.season_id = str(j, "SeasonId");
  it.album = str(j, "Album");
  it.album_artist = str(j, "AlbumArtist");
  it.overview = str(j, "Overview");
  it.index_number = i32(j, "IndexNumber", -1);
  it.parent_index_number = i32(j, "ParentIndexNumber", -1);
  it.year = i32(j, "ProductionYear", 0);
  it.runtime_ticks = i64(j, "RunTimeTicks", 0);
  it.is_folder = flag(j, "IsFolder");
  it.child_count = i32(j, "ChildCount", -1);
  if (const json* a = child(j, "Artists"); a && a->is_array()) {
    for (const auto& v : *a) {
      if (v.is_string()) it.artists.push_back(v.get<std::string>());
    }
  }
  if (const json* t = child(j, "ImageTags"); t && t->is_object()) {
    it.primary_tag = str(*t, "Primary");
    it.thumb_tag = str(*t, "Thumb");
  }
  auto first_tag = [&j](const char* key) -> std::string {
    const json* a = child(j, key);
    if (a && a->is_array() && !a->empty() && a->front().is_string()) return a->front().get<std::string>();
    return {};
  };
  it.backdrop_tag = first_tag("BackdropImageTags");
  it.parent_backdrop_id = str(j, "ParentBackdropItemId");
  it.parent_backdrop_tag = first_tag("ParentBackdropImageTags");
  it.parent_thumb_id = str(j, "ParentThumbItemId");
  it.parent_thumb_tag = str(j, "ParentThumbImageTag");
  it.series_primary_tag = str(j, "SeriesPrimaryImageTag");
  it.album_id = str(j, "AlbumId");
  it.album_primary_tag = str(j, "AlbumPrimaryImageTag");
  it.primary_aspect = num(j, "PrimaryImageAspectRatio");
  it.official_rating = str(j, "OfficialRating");
  it.community_rating = num(j, "CommunityRating");
  it.status = str(j, "Status");
  if (const json* g = child(j, "Genres"); g && g->is_array()) {
    for (const auto& v : *g) {
      if (v.is_string() && it.genres.size() < 4) it.genres.push_back(v.get<std::string>());
    }
  }
  {
    const std::string end = str(j, "EndDate");  // "2022-04-08T00:00:00.0000000Z"
    if (end.size() >= 4) it.end_year = std::atoi(end.substr(0, 4).c_str());
  }
  if (const json* u = child(j, "UserData"); u && u->is_object()) {
    it.user.position_ticks = i64(*u, "PlaybackPositionTicks", 0);
    it.user.played = flag(*u, "Played");
    it.user.unplayed_count = i32(*u, "UnplayedItemCount", 0);
    it.user.played_percentage = num(*u, "PlayedPercentage");
    it.user.favorite = flag(*u, "IsFavorite");
  }
  return it;
}

}  // namespace

bool Item::playable() const {
  if (is_folder) return false;
  return media_type == "Video" || media_type == "Audio" || type == "Movie" || type == "Episode" ||
         type == "Audio" || type == "Video" || type == "MusicVideo" || type == "AudioBook";
}

bool Item::is_audio() const { return media_type == "Audio" || type == "Audio" || type == "AudioBook"; }

Result<PublicInfo> parse_public_info(const std::string& body) {
  json j;
  if (!parse_json(body, j) || !j.is_object()) return Result<PublicInfo>::fail(ErrorKind::Parse, "not a Jellyfin server");
  PublicInfo p;
  p.id = str(j, "Id");
  p.name = str(j, "ServerName");
  p.version = str(j, "Version");
  if (p.id.empty() && p.version.empty()) return Result<PublicInfo>::fail(ErrorKind::Parse, "not a Jellyfin server");
  return Result<PublicInfo>::of(p);
}

Result<Session> parse_auth(const std::string& body) {
  json j;
  if (!parse_json(body, j) || !j.is_object()) return Result<Session>::fail(ErrorKind::Parse, "bad sign-in answer");
  Session s;
  s.token = str(j, "AccessToken");
  if (const json* u = child(j, "User")) {
    s.user_id = str(*u, "Id");
    s.user_name = str(*u, "Name");
  }
  if (s.token.empty() || s.user_id.empty()) return Result<Session>::fail(ErrorKind::Parse, "bad sign-in answer");
  return Result<Session>::of(s);
}

Result<ItemPage> parse_items(const std::string& body) {
  json j;
  if (!parse_json(body, j)) return Result<ItemPage>::fail(ErrorKind::Parse, "bad list answer");
  ItemPage page;
  const json* arr = nullptr;
  if (j.is_array()) {
    arr = &j;
  } else if (j.is_object()) {
    arr = child(j, "Items");
    page.total = i32(j, "TotalRecordCount", 0);
    page.start = i32(j, "StartIndex", 0);
  }
  if (!arr || !arr->is_array()) return Result<ItemPage>::fail(ErrorKind::Parse, "bad list answer");
  page.items.reserve(arr->size());
  for (const auto& e : *arr) {
    if (!e.is_object()) continue;
    Item it = to_item(e);
    if (!it.id.empty()) page.items.push_back(std::move(it));
  }
  if (page.total < static_cast<int>(page.items.size()) + page.start) {
    page.total = page.start + static_cast<int>(page.items.size());
  }
  return Result<ItemPage>::of(std::move(page));
}

Result<Item> parse_item(const std::string& body) {
  json j;
  if (!parse_json(body, j) || !j.is_object()) return Result<Item>::fail(ErrorKind::Parse, "bad item answer");
  Item it = to_item(j);
  if (it.id.empty()) return Result<Item>::fail(ErrorKind::Parse, "bad item answer");
  return Result<Item>::of(std::move(it));
}

Result<QuickConnectState> parse_quick_connect(const std::string& body) {
  json j;
  if (!parse_json(body, j) || !j.is_object()) {
    return Result<QuickConnectState>::fail(ErrorKind::Parse, "bad Quick Connect answer");
  }
  QuickConnectState q;
  q.secret = str(j, "Secret");
  q.code = str(j, "Code");
  q.authenticated = flag(j, "Authenticated");
  if (q.secret.empty()) return Result<QuickConnectState>::fail(ErrorKind::Parse, "bad Quick Connect answer");
  return Result<QuickConnectState>::of(q);
}

Result<PlaybackInfo> parse_playback_info(const std::string& body) {
  json j;
  if (!parse_json(body, j) || !j.is_object()) return Result<PlaybackInfo>::fail(ErrorKind::Parse, "bad playback answer");
  PlaybackInfo p;
  p.play_session_id = str(j, "PlaySessionId");
  const json* sources = child(j, "MediaSources");
  if (sources && sources->is_array() && !sources->empty()) {
    const json& src = (*sources)[0];
    p.media_source_id = str(src, "Id");
    if (const json* streams = child(src, "MediaStreams"); streams && streams->is_array()) {
      for (const auto& s : *streams) {
        MediaTrack t;
        t.type = str(s, "Type");
        t.index = i32(s, "Index", -1);
        t.is_default = flag(s, "IsDefault");
        t.label = str(s, "DisplayTitle");
        if (t.label.empty()) t.label = str(s, "Language");
        if (t.label.empty()) t.label = "Track " + std::to_string(t.index);
        if (t.index < 0) continue;
        if (t.type == "Audio") p.audio.push_back(t);
        else if (t.type == "Subtitle") p.subtitles.push_back(t);
      }
    }
  }
  if (p.media_source_id.empty()) return Result<PlaybackInfo>::fail(ErrorKind::Parse, "no playable source");
  return Result<PlaybackInfo>::of(std::move(p));
}

std::string format_ticks(int64_t ticks) {
  if (ticks < 0) ticks = 0;
  const int64_t total = ticks / 10000000;
  const int64_t h = total / 3600;
  const int64_t m = (total / 60) % 60;
  const int64_t s = total % 60;
  char buf[32];
  if (h > 0) std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", (long long)h, (long long)m, (long long)s);
  else std::snprintf(buf, sizeof(buf), "%lld:%02lld", (long long)m, (long long)s);
  return buf;
}

std::string subtitle_line(const Item& it) {
  std::string out;
  auto add = [&out](const std::string& part) {
    if (part.empty()) return;
    if (!out.empty()) out += "  ·  ";
    out += part;
  };
  if (it.type == "Episode") {
    std::string se;
    if (it.parent_index_number >= 0) se += "S" + std::to_string(it.parent_index_number);
    if (it.index_number >= 0) se += (se.empty() ? "E" : " E") + std::to_string(it.index_number);
    add(it.series_name);
    add(se);
  } else if (it.is_audio()) {
    add(it.artists.empty() ? it.album_artist : it.artists.front());
    add(it.album);
  } else if (it.type == "MusicAlbum") {
    add(it.album_artist);
  }
  if (it.year > 0 && it.type != "Episode") add(std::to_string(it.year));
  if (it.runtime_ticks > 0) {
    const int64_t minutes = it.runtime_ticks / 600000000;
    add(minutes >= 1 ? std::to_string(minutes) + " min" : format_ticks(it.runtime_ticks));
  }
  return out;
}

std::string list_label(const Item& it) {
  if (it.type == "Episode" && it.index_number >= 0) return std::to_string(it.index_number) + ". " + it.name;
  if (it.is_audio() && it.index_number > 0) return std::to_string(it.index_number) + ". " + it.name;
  return it.name.empty() ? std::string("(no name)") : it.name;
}

std::string runtime_text(int64_t ticks) {
  const int64_t minutes = ticks / 600000000;
  if (minutes <= 0) return ticks > 0 ? format_ticks(ticks) : std::string();
  if (minutes < 60) return std::to_string(minutes) + "m";
  return std::to_string(minutes / 60) + "h " + std::to_string(minutes % 60) + "m";
}

std::string info_line(const Item& it) {
  std::string out;
  auto add = [&out](const std::string& part) {
    if (part.empty()) return;
    if (!out.empty()) out += " \xC2\xB7 ";  // middle dot
    out += part;
  };
  if (it.type == "Episode") {
    std::string se;
    if (it.parent_index_number >= 0) se += "S" + std::to_string(it.parent_index_number);
    if (it.index_number >= 0) se += (se.empty() ? "E" : ":E") + std::to_string(it.index_number);
    add(se);
  }
  if (it.type == "Series" && it.year > 0) {
    if (it.status == "Continuing") add(std::to_string(it.year) + "\xE2\x80\x93Present");
    else if (it.end_year > it.year) add(std::to_string(it.year) + "\xE2\x80\x93" + std::to_string(it.end_year));
    else add(std::to_string(it.year));
  } else if (it.year > 0) {
    add(std::to_string(it.year));
  }
  if (it.type == "MusicAlbum") add(it.album_artist);
  add(it.official_rating);
  if (it.type != "Series" && it.type != "MusicAlbum") add(runtime_text(it.runtime_ticks));
  if (it.community_rating > 0) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "\xE2\x98\x85 %.1f", it.community_rating);  // star
    add(buf);
  }
  return out;
}

ImageRef poster_ref(const Item& it) {
  if (!it.primary_tag.empty()) return {it.id, "Primary", it.primary_tag};
  if (!it.album_primary_tag.empty() && !it.album_id.empty()) return {it.album_id, "Primary", it.album_primary_tag};
  if (!it.series_primary_tag.empty() && !it.series_id.empty()) return {it.series_id, "Primary", it.series_primary_tag};
  return {};
}

ImageRef landscape_ref(const Item& it) {
  if (!it.thumb_tag.empty()) return {it.id, "Thumb", it.thumb_tag};
  // Episode stills, library covers and home videos are already 16:9.
  const bool wide_primary = it.type == "Episode" || it.type == "CollectionFolder" || it.type == "UserView" ||
                            it.primary_aspect > 1.3;
  if (wide_primary && !it.primary_tag.empty()) return {it.id, "Primary", it.primary_tag};
  if (!it.parent_thumb_tag.empty() && !it.parent_thumb_id.empty()) return {it.parent_thumb_id, "Thumb", it.parent_thumb_tag};
  if (!it.backdrop_tag.empty()) return {it.id, "Backdrop", it.backdrop_tag};
  if (!it.parent_backdrop_tag.empty() && !it.parent_backdrop_id.empty()) {
    return {it.parent_backdrop_id, "Backdrop", it.parent_backdrop_tag};
  }
  return poster_ref(it);  // cropped to fit
}

ImageRef backdrop_ref(const Item& it) {
  if (!it.backdrop_tag.empty()) return {it.id, "Backdrop", it.backdrop_tag};
  if (!it.parent_backdrop_tag.empty() && !it.parent_backdrop_id.empty()) {
    return {it.parent_backdrop_id, "Backdrop", it.parent_backdrop_tag};
  }
  if (!it.thumb_tag.empty()) return {it.id, "Thumb", it.thumb_tag};
  return {};
}

}  // namespace finch::jf
