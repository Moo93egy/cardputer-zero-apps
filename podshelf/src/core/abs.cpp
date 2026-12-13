#include "core/abs.h"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "core/text.h"

namespace podshelf {

using nlohmann::json;

namespace {

std::string str(const json& j, const char* key) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return {};
  if (it->is_string()) return it->get<std::string>();
  if (it->is_number()) return it->dump();
  return {};
}

double num(const json& j, const char* key) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_number()) return 0;
  return it->get<double>();
}

std::string names(const json& arr) {
  std::string out;
  if (!arr.is_array()) return out;
  for (const auto& a : arr) {
    const std::string n = a.is_object() ? str(a, "name") : (a.is_string() ? a.get<std::string>() : "");
    if (n.empty()) continue;
    if (!out.empty()) out += ", ";
    out += n;
  }
  return out;
}

AbsItem item_from(const json& j) {
  AbsItem it;
  it.id = str(j, "id");
  it.library_id = str(j, "libraryId");
  it.media_type = str(j, "mediaType");
  const json media = j.value("media", json::object());
  const json meta = media.value("metadata", json::object());
  it.title = str(meta, "title");
  it.author = str(meta, "authorName");
  if (it.author.empty()) it.author = names(meta.value("authors", json::array()));
  if (it.author.empty()) it.author = str(meta, "author");  // podcasts
  it.narrator = str(meta, "narratorName");
  if (it.narrator.empty()) it.narrator = names(meta.value("narrators", json::array()));
  it.description = strip_html(str(meta, "description"));
  it.duration = num(media, "duration");
  it.num_episodes = static_cast<int>(num(media, "numEpisodes"));
  if (it.num_episodes == 0 && media.contains("episodes") && media["episodes"].is_array()) {
    it.num_episodes = static_cast<int>(media["episodes"].size());
  }
  if (j.contains("mediaProgress") && j["mediaProgress"].is_object()) {
    const auto& p = j["mediaProgress"];
    it.progress.current_time = num(p, "currentTime");
    it.progress.duration = num(p, "duration");
    it.progress.progress = num(p, "progress");
    it.progress.finished = p.value("isFinished", false);
  }
  return it;
}

}  // namespace

std::vector<AbsLibrary> abs_parse_libraries(const std::string& text) {
  std::vector<AbsLibrary> out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded()) return out;
  const json arr = j.is_array() ? j : j.value("libraries", json::array());
  for (const auto& l : arr) {
    AbsLibrary lib{str(l, "id"), str(l, "name"), str(l, "mediaType")};
    if (lib.media_type.empty()) lib.media_type = "book";
    if (!lib.id.empty()) out.push_back(std::move(lib));
  }
  return out;
}

std::vector<AbsItem> abs_parse_items(const std::string& text, int* total) {
  std::vector<AbsItem> out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return out;
  if (total) *total = static_cast<int>(num(j, "total"));
  for (const auto& r : j.value("results", json::array())) out.push_back(item_from(r));
  return out;
}

std::vector<AbsItem> abs_parse_search(const std::string& text) {
  std::vector<AbsItem> out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return out;
  for (const char* key : {"book", "podcast"}) {
    for (const auto& r : j.value(key, json::array())) {
      if (r.contains("libraryItem")) out.push_back(item_from(r["libraryItem"]));
    }
  }
  return out;
}

std::vector<AbsItem> abs_parse_in_progress(const std::string& text) {
  std::vector<AbsItem> out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return out;
  for (const auto& r : j.value("libraryItems", json::array())) out.push_back(item_from(r));
  return out;
}

std::map<std::string, AbsProgress> abs_parse_me_progress(const std::string& text) {
  std::map<std::string, AbsProgress> out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return out;
  for (const auto& p : j.value("mediaProgress", json::array())) {
    AbsProgress ap;
    ap.current_time = num(p, "currentTime");
    ap.duration = num(p, "duration");
    ap.progress = num(p, "progress");
    ap.finished = p.value("isFinished", false);
    std::string key = str(p, "libraryItemId");
    const std::string ep = str(p, "episodeId");
    if (!ep.empty()) key += "/" + ep;
    out[key] = ap;
  }
  return out;
}

bool abs_parse_item_detail(const std::string& text, AbsItem& item, std::vector<AbsEpisode>& episodes,
                           std::vector<Chapter>& chapters) {
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || str(j, "id").empty()) return false;
  item = item_from(j);
  episodes.clear();
  chapters.clear();
  const json media = j.value("media", json::object());
  for (const auto& c : media.value("chapters", json::array())) {
    chapters.push_back(Chapter{str(c, "title"), num(c, "start"), num(c, "end")});
  }
  for (const auto& e : media.value("episodes", json::array())) {
    AbsEpisode ep;
    ep.id = str(e, "id");
    ep.title = str(e, "title");
    ep.duration = num(e, "duration");
    if (ep.duration == 0 && e.contains("audioFile") && e["audioFile"].is_object()) ep.duration = num(e["audioFile"], "duration");
    if (e.contains("publishedAt") && e["publishedAt"].is_number()) {
      ep.published = static_cast<std::time_t>(e["publishedAt"].get<double>() / 1000);
    } else {
      ep.published = parse_rfc822(str(e, "pubDate"));
    }
    episodes.push_back(std::move(ep));
  }
  std::stable_sort(episodes.begin(), episodes.end(),
                   [](const AbsEpisode& a, const AbsEpisode& b) { return a.published > b.published; });
  return true;
}

bool abs_parse_session(const std::string& text, const std::string& server, AbsSession& out) {
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || str(j, "id").empty()) return false;
  out = AbsSession{};
  out.id = str(j, "id");
  out.title = str(j, "displayTitle");
  out.author = str(j, "displayAuthor");
  out.current_time = num(j, "currentTime");
  out.duration = num(j, "duration");
  for (const auto& t : j.value("audioTracks", json::array())) {
    const std::string url = str(t, "contentUrl");
    if (url.empty()) continue;
    out.tracks.push_back(Track{join_url(server, url), num(t, "startOffset"), num(t, "duration")});
  }
  for (const auto& c : j.value("chapters", json::array())) {
    out.chapters.push_back(Chapter{str(c, "title"), num(c, "start"), num(c, "end")});
  }
  return !out.tracks.empty();
}

// --- client ---

HttpResponse AbsClient::request(const std::string& path, const std::string* body) {
  const std::string url = join_url(acct_.server, path);
  auto send = [&] {
    Headers h{{"Authorization", "Bearer " + acct_.bearer()}};
    return body ? http_.post_json(url, *body, h) : http_.get(url, h);
  };
  HttpResponse r = send();
  if (r.status == 401 && acct_.api_key.empty() && !acct_.refresh_token.empty() && refresh()) r = send();
  return r;
}

bool AbsClient::refresh() {
  Headers h{{"x-refresh-token", acct_.refresh_token}, {"x-return-tokens", "true"}};
  const HttpResponse r = http_.post_json(join_url(acct_.server, "/auth/refresh"), "{}", h);
  if (!r.ok()) return false;
  const json j = json::parse(r.body, nullptr, false);
  if (j.is_discarded() || !j.contains("user")) return false;
  const json& u = j["user"];
  const std::string access = str(u, "accessToken");
  if (access.empty()) return false;
  acct_.access_token = access;
  const std::string refresh = str(u, "refreshToken");
  if (!refresh.empty()) acct_.refresh_token = refresh;
  tokens_changed_ = true;
  return true;
}

bool AbsClient::fail(const HttpResponse& r) {
  error_ = describe_failure(r);
  return false;
}

bool AbsClient::login(const std::string& server, const std::string& username, const std::string& password) {
  acct_ = AbsAccount{};
  acct_.server = normalize_server(server);
  acct_.username = username;
  const std::string body = json{{"username", username}, {"password", password}}.dump();
  const HttpResponse r = http_.post_json(join_url(acct_.server, "/login"), body, {{"x-return-tokens", "true"}});
  if (r.status == 401) {
    error_ = "Wrong user name or password";
    return false;
  }
  if (!r.ok()) return fail(r);
  const json j = json::parse(r.body, nullptr, false);
  if (j.is_discarded() || !j.contains("user")) {
    error_ = "This does not look like an Audiobookshelf server";
    return false;
  }
  const json& u = j["user"];
  acct_.access_token = str(u, "accessToken");
  if (acct_.access_token.empty()) acct_.access_token = str(u, "token");  // servers before 2.26
  acct_.refresh_token = str(u, "refreshToken");
  if (acct_.access_token.empty()) {
    error_ = "The server sent no token";
    return false;
  }
  tokens_changed_ = true;
  return true;
}

bool AbsClient::login_api_key(const std::string& server, const std::string& key) {
  acct_ = AbsAccount{};
  acct_.server = normalize_server(server);
  acct_.api_key = trim(key);
  const HttpResponse r = request("/api/me", nullptr);
  if (r.status == 401) {
    error_ = "The server did not accept this API key";
    return false;
  }
  if (!r.ok()) return fail(r);
  const json j = json::parse(r.body, nullptr, false);
  if (!j.is_discarded()) acct_.username = str(j, "username");
  tokens_changed_ = true;
  return true;
}

bool AbsClient::libraries(std::vector<AbsLibrary>& out) {
  const HttpResponse r = request("/api/libraries", nullptr);
  if (!r.ok()) return fail(r);
  out = abs_parse_libraries(r.body);
  return true;
}

void AbsClient::merge_progress(std::vector<AbsItem>& items) {
  const HttpResponse r = request("/api/me", nullptr);
  if (!r.ok()) return;
  const auto prog = abs_parse_me_progress(r.body);
  for (auto& it : items) {
    if (auto p = prog.find(it.id); p != prog.end()) it.progress = p->second;
  }
}

bool AbsClient::library_items(const std::string& library_id, int page, int limit, std::vector<AbsItem>& out,
                              int& total) {
  const std::string path = "/api/libraries/" + library_id + "/items?minified=1&sort=media.metadata.title&limit=" +
                           std::to_string(limit) + "&page=" + std::to_string(page);
  const HttpResponse r = request(path, nullptr);
  if (!r.ok()) return fail(r);
  out = abs_parse_items(r.body, &total);
  merge_progress(out);
  return true;
}

bool AbsClient::search(const std::string& library_id, const std::string& query, std::vector<AbsItem>& out) {
  const HttpResponse r =
      request("/api/libraries/" + library_id + "/search?limit=25&q=" + url_encode(query), nullptr);
  if (!r.ok()) return fail(r);
  out = abs_parse_search(r.body);
  merge_progress(out);
  return true;
}

bool AbsClient::items_in_progress(std::vector<AbsItem>& out) {
  const HttpResponse r = request("/api/me/items-in-progress", nullptr);
  if (!r.ok()) return fail(r);
  out = abs_parse_in_progress(r.body);
  merge_progress(out);
  return true;
}

bool AbsClient::item_detail(const std::string& id, AbsItem& item, std::vector<AbsEpisode>& episodes,
                            std::vector<Chapter>& chapters) {
  const HttpResponse r = request("/api/items/" + id + "?expanded=1", nullptr);
  if (!r.ok()) return fail(r);
  if (!abs_parse_item_detail(r.body, item, episodes, chapters)) {
    error_ = "Unexpected answer from the server";
    return false;
  }
  const HttpResponse me = request("/api/me", nullptr);
  if (me.ok()) {
    const auto prog = abs_parse_me_progress(me.body);
    if (auto p = prog.find(item.id); p != prog.end()) item.progress = p->second;
    for (auto& ep : episodes) {
      if (auto p = prog.find(item.id + "/" + ep.id); p != prog.end()) ep.progress = p->second;
    }
  }
  return true;
}

bool AbsClient::start_session(const std::string& item_id, const std::string& episode_id, AbsSession& out) {
  const json body = {
      {"deviceInfo",
       {{"clientName", "PodShelf"},
        {"clientVersion", PODSHELF_VERSION_STRING},
        {"manufacturer", "M5Stack"},
        {"model", "Cardputer Zero"},
        {"deviceName", "Cardputer Zero"}}},
      {"forceDirectPlay", true},
      {"forceTranscode", false},
      {"mediaPlayer", "mpv"},
      {"supportedMimeTypes",
       {"audio/mpeg", "audio/mp4", "audio/x-m4b", "audio/aac", "audio/ogg", "audio/opus", "audio/flac", "audio/wav",
        "audio/webm"}}};
  const std::string payload = body.dump();
  std::string path = "/api/items/" + item_id + "/play";
  if (!episode_id.empty()) path += "/" + episode_id;
  const HttpResponse r = request(path, &payload);
  if (!r.ok()) return fail(r);
  if (!abs_parse_session(r.body, acct_.server, out)) {
    error_ = "The server sent no audio for this item";
    return false;
  }
  return true;
}

bool AbsClient::sync_session(const std::string& session_id, double current_time, double listened, double duration) {
  const std::string payload =
      json{{"currentTime", current_time}, {"timeListened", listened}, {"duration", duration}}.dump();
  const HttpResponse r = request("/api/session/" + session_id + "/sync", &payload);
  return r.ok() || fail(r);
}

bool AbsClient::close_session(const std::string& session_id, double current_time, double listened, double duration) {
  const std::string payload =
      json{{"currentTime", current_time}, {"timeListened", listened}, {"duration", duration}}.dump();
  const HttpResponse r = request("/api/session/" + session_id + "/close", &payload);
  return r.ok() || fail(r);
}

bool AbsClient::logout() {
  if (acct_.refresh_token.empty()) return true;
  const HttpResponse r =
      http_.post_json(join_url(acct_.server, "/logout"), "{}", {{"x-refresh-token", acct_.refresh_token}});
  return r.ok();
}

}  // namespace podshelf
