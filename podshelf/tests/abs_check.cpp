// Manual end-to-end check against a running Audiobookshelf server (not part of ctest).
// Usage: abs_check <server> <user> <password>   Plays the first book through mpv for a few seconds.
#include <chrono>
#include <cstdio>
#include <thread>

#include "core/abs.h"
#include "player/player.h"

using namespace podshelf;

static int failures = 0;
#define EXPECT(cond, what)                                              \
  do {                                                                  \
    const bool ok_ = (cond);                                            \
    std::printf("%s %s\n", ok_ ? "PASS" : "FAIL", what);                \
    if (!ok_) ++failures;                                               \
  } while (0)

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  AbsClient c(default_http(), AbsAccount{});
  EXPECT(!c.login(argv[1], argv[2], "wrong-password"), "wrong password is refused");
  std::printf("     error: %s\n", c.error().c_str());
  EXPECT(c.login(argv[1], argv[2], argv[3]), "login");
  EXPECT(!c.account().refresh_token.empty(), "refresh token received (2.26+)");

  std::vector<AbsLibrary> libs;
  EXPECT(c.libraries(libs) && !libs.empty(), "libraries");
  std::vector<AbsItem> items;
  int total = 0;
  EXPECT(c.library_items(libs[0].id, 0, 50, items, total) && !items.empty(), "library items");
  const AbsItem first = items[0];
  std::printf("     item: %s by %s, %.1f s\n", first.title.c_str(), first.author.c_str(), first.duration);

  AbsItem detail;
  std::vector<AbsEpisode> eps;
  std::vector<Chapter> chapters;
  EXPECT(c.item_detail(first.id, detail, eps, chapters), "item detail");
  std::printf("     chapters: %zu\n", chapters.size());

  std::vector<AbsItem> found;
  EXPECT(c.search(libs[0].id, first.title.substr(0, 4), found) && !found.empty(), "search");

  AbsSession s;
  EXPECT(c.start_session(first.id, "", s), "start playback session");
  std::printf("     tracks: %zu, first: %s\n", s.tracks.size(), s.tracks.empty() ? "" : s.tracks[0].url.c_str());

  auto p = make_player(false);
  p->load(s.tracks, 12, {c.auth_header()});
  for (int i = 0; i < 150; ++i) {
    p->poll();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  const PlayerStatus st = p->status();
  std::printf("     player: pos=%.2f dur=%.1f err=%s\n", st.position, st.duration, st.error.c_str());
  EXPECT(st.error.empty() && st.position > 12 && st.position < 16, "mpv plays the second file with the auth header");

  EXPECT(c.sync_session(s.id, st.position, 3, s.duration), "sync progress");
  EXPECT(c.close_session(s.id, st.position, 0, s.duration), "close session");
  std::vector<AbsItem> prog;
  EXPECT(c.items_in_progress(prog), "items in progress");
  AbsItem after;
  EXPECT(c.item_detail(first.id, after, eps, chapters) && after.progress.current_time > 12,
         "server saved the position");
  std::printf("     saved at %.1f s (finished=%d)\n", after.progress.current_time, after.progress.finished);

  // Refresh: break the access token and make a call.
  AbsAccount broken = c.account();
  broken.access_token = "expired";
  AbsClient c2(default_http(), broken);
  std::vector<AbsLibrary> libs2;
  EXPECT(c2.libraries(libs2) && c2.tokens_changed(), "expired access token is refreshed");
  EXPECT(c2.logout(), "logout");

  std::printf("%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
