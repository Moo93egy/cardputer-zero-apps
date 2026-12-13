#pragma once

#include <map>
#include <string>
#include <vector>

#include "core/http.h"
#include "core/models.h"
#include "core/state.h"

namespace podshelf {

struct AbsLibrary {
  std::string id;
  std::string name;
  std::string media_type;  // "book" or "podcast"
};

struct AbsProgress {
  double current_time = 0;
  double duration = 0;
  double progress = 0;  // 0..1
  bool finished = false;
};

struct AbsItem {
  std::string id;
  std::string library_id;
  std::string media_type;  // "book" or "podcast"
  std::string title;
  std::string author;
  std::string narrator;
  std::string description;
  double duration = 0;
  int num_episodes = 0;
  AbsProgress progress;
};

struct AbsEpisode {
  std::string id;
  std::string title;
  double duration = 0;
  std::time_t published = 0;
  AbsProgress progress;
};

struct AbsSession {
  std::string id;
  std::string title;
  std::string author;
  double current_time = 0;
  double duration = 0;
  std::vector<Track> tracks;  // absolute URLs
  std::vector<Chapter> chapters;
};

// Parsers, separate so they are unit tested with saved server answers.
std::vector<AbsLibrary> abs_parse_libraries(const std::string& json);
std::vector<AbsItem> abs_parse_items(const std::string& json, int* total = nullptr);
std::vector<AbsItem> abs_parse_search(const std::string& json);
std::vector<AbsItem> abs_parse_in_progress(const std::string& json);
// Progress of every item from GET /api/me, keyed "itemId" or "itemId/episodeId".
std::map<std::string, AbsProgress> abs_parse_me_progress(const std::string& json);
bool abs_parse_item_detail(const std::string& json, AbsItem& item, std::vector<AbsEpisode>& episodes,
                           std::vector<Chapter>& chapters);
bool abs_parse_session(const std::string& json, const std::string& server, AbsSession& out);

// Audiobookshelf REST client. Not thread safe: use one per worker job, made from a copy of the account.
// When the server hands out new tokens (2.26+ refresh), `account()` has them and `tokens_changed()` is true.
class AbsClient {
 public:
  AbsClient(Http& http, AbsAccount account) : http_(http), acct_(std::move(account)) {}

  const AbsAccount& account() const { return acct_; }
  bool tokens_changed() const { return tokens_changed_; }
  const std::string& error() const { return error_; }

  // Password sign-in. On success the account holds the server, user and tokens.
  bool login(const std::string& server, const std::string& username, const std::string& password);
  // API key sign-in: checks the key with GET /api/me.
  bool login_api_key(const std::string& server, const std::string& key);

  bool libraries(std::vector<AbsLibrary>& out);
  bool library_items(const std::string& library_id, int page, int limit, std::vector<AbsItem>& out, int& total);
  bool search(const std::string& library_id, const std::string& query, std::vector<AbsItem>& out);
  bool items_in_progress(std::vector<AbsItem>& out);
  bool item_detail(const std::string& id, AbsItem& item, std::vector<AbsEpisode>& episodes,
                   std::vector<Chapter>& chapters);
  bool start_session(const std::string& item_id, const std::string& episode_id, AbsSession& out);
  bool sync_session(const std::string& session_id, double current_time, double listened, double duration);
  bool close_session(const std::string& session_id, double current_time, double listened, double duration);
  bool logout();

  // Header that authorizes media requests (mpv sends it with every audio request).
  std::string auth_header() const { return "Authorization: Bearer " + acct_.bearer(); }

 private:
  HttpResponse request(const std::string& path, const std::string* body);
  bool refresh();
  bool fail(const HttpResponse& r);
  void merge_progress(std::vector<AbsItem>& items);

  Http& http_;
  AbsAccount acct_;
  bool tokens_changed_ = false;
  std::string error_;
};

}  // namespace podshelf
