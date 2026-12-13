#include "core/demo.h"

#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <ctime>
#include <thread>
#include <string>

namespace podshelf {

namespace {

using nlohmann::json;

struct DemoShow {
  const char* slug;
  const char* title;
  const char* author;
  const char* genre;
  const char* episodes[6];
};

const DemoShow kShows[] = {
    {"workshop", "The Quiet Workshop", "Mara Lind", "Technology",
     {"Soldering in the dark", "Tiny keyboards, big ideas", "Batteries that last a week", "Linux on a card",
      "Debugging by ear", "The first prototype"}},
    {"orbit", "Orbit Notes", "Sam Okafor", "Science",
     {"Why the Moon drifts away", "A year on a comet", "Radio from Jupiter", "Building a backyard telescope",
      "Rings and moons", "Starlight is old"}},
    {"kitchen", "Kitchen Science Hour", "Ines & Theo", "Food",
     {"The chemistry of bread", "Cold brew, warm math", "Salt, explained", "Why onions make you cry",
      "Fermentation for beginners", "The perfect boiled egg"}},
    // A made-up Arabic show, so the demo shows right-to-left titles.
    {"finjan", "فنجان علوم", "ليلى حداد", "Science",
     {"لماذا السماء زرقاء؟", "قصة الخبز", "النجوم فوق الصحراء", "كيف يعمل الراديو", "رحلة إلى المريخ",
      "أسرار المحيط"}},
};

std::string feed_xml(const DemoShow& s) {
  std::string x = "<?xml version=\"1.0\"?><rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\"><channel>";
  x += std::string("<title>") + s.title + "</title><itunes:author>" + s.author + "</itunes:author>";
  x += "<description>A demo show for the PodShelf simulator.</description>";
  for (int i = 0; i < 6; ++i) {
    // Weekly episodes, newest on Sat 28 Nov 2026.
    const std::time_t t = 1795860000 - static_cast<std::time_t>(i) * 7 * 86400;
    std::tm tm{};
    gmtime_r(&t, &tm);
    char date[64];
    std::strftime(date, sizeof date, "%a, %d %b %Y 08:00:00 GMT", &tm);
    x += "<item><title>" + std::to_string(48 - i) + ". " + s.episodes[i] + "</title>";
    x += "<guid>demo-" + std::string(s.slug) + "-" + std::to_string(i) + "</guid>";
    x += std::string("<pubDate>") + date + "</pubDate>";
    x += "<itunes:duration>" + std::to_string(1500 + i * 431) + "</itunes:duration>";
    x += "<description>&lt;p&gt;Episode notes for " + std::string(s.episodes[i]) + ".&lt;/p&gt;</description>";
    x += "<enclosure url=\"https://demo.invalid/" + std::string(s.slug) + "/" + std::to_string(i) +
         ".mp3\" type=\"audio/mpeg\" length=\"" + std::to_string((1500 + i * 431) * 16000) + "\"/></item>";
  }
  return x + "</channel></rss>";
}

std::string search_json() {
  json r = json::array();
  for (const auto& s : kShows) {
    r.push_back({{"collectionName", s.title},
                 {"artistName", s.author},
                 {"feedUrl", std::string("https://demo.invalid/feed/") + s.slug},
                 {"primaryGenreName", s.genre},
                 {"trackCount", 48}});
  }
  return json{{"resultCount", r.size()}, {"results", r}}.dump();
}

struct DemoBook {
  const char* id;
  const char* title;
  const char* author;
  const char* narrator;
  double duration;
  double current;
};

const DemoBook kBooks[] = {
    {"b1", "Pride and Prejudice", "Jane Austen", "Karen Savage", 43920, 15120},
    {"b2", "The Time Machine", "H. G. Wells", "Mark Nelson", 12900, 0},
    {"b3", "Moby-Dick", "Herman Melville", "Stewart Wills", 89400, 30600},
    {"b4", "A Study in Scarlet", "Arthur Conan Doyle", "David Clarke", 17460, 0},
    {"b5", "Frankenstein", "Mary Shelley", "Cori Samuel", 29880, 0},
    {"b6", "The Wind in the Willows", "Kenneth Grahame", "Adrian Praetzellis", 25200, 0},
};

json book_json(const DemoBook& b) {
  return {{"id", b.id},
          {"libraryId", "lib-books"},
          {"mediaType", "book"},
          {"media",
           {{"metadata", {{"title", b.title}, {"authorName", b.author}, {"narratorName", b.narrator}}},
            {"duration", b.duration}}}};
}

std::string abs_answer(const std::string& url, const std::string* body) {
  if (url.find("/login") != std::string::npos) {
    return json{{"user", {{"username", "demo"}, {"accessToken", "demo-access"}, {"refreshToken", "demo-refresh"}}}}.dump();
  }
  if (url.find("/api/libraries/lib-books/items") != std::string::npos || url.find("/search") != std::string::npos) {
    json r = json::array();
    for (const auto& b : kBooks) r.push_back(book_json(b));
    if (url.find("/search") != std::string::npos) {
      json s = json::array();
      for (const auto& b : r) s.push_back({{"libraryItem", b}});
      return json{{"book", s}}.dump();
    }
    return json{{"results", r}, {"total", r.size()}}.dump();
  }
  if (url.find("/api/libraries") != std::string::npos) {
    return json{{"libraries",
                 {{{"id", "lib-books"}, {"name", "Audiobooks"}, {"mediaType", "book"}},
                  {{"id", "lib-pods"}, {"name", "Podcasts"}, {"mediaType", "podcast"}}}}}
        .dump();
  }
  if (url.find("/api/me/items-in-progress") != std::string::npos) {
    return json{{"libraryItems", {book_json(kBooks[0]), book_json(kBooks[2])}}}.dump();
  }
  if (url.find("/api/me") != std::string::npos) {
    json p = json::array();
    for (const auto& b : kBooks) {
      if (b.current > 0) {
        p.push_back({{"libraryItemId", b.id}, {"currentTime", b.current}, {"duration", b.duration},
                     {"progress", b.current / b.duration}, {"isFinished", false}});
      }
    }
    return json{{"username", "demo"}, {"mediaProgress", p}}.dump();
  }
  if (url.find("/play") != std::string::npos && body) {
    const DemoBook& b = kBooks[0];
    return json{{"id", "demo-session"},
                {"displayTitle", b.title},
                {"displayAuthor", b.author},
                {"currentTime", b.current},
                {"duration", b.duration},
                {"audioTracks",
                 {{{"index", 1}, {"startOffset", 0}, {"duration", 21960}, {"contentUrl", "/api/items/b1/file/1"}},
                  {{"index", 2}, {"startOffset", 21960}, {"duration", 21960}, {"contentUrl", "/api/items/b1/file/2"}}}},
                {"chapters", {{{"title", "Chapter 1"}, {"start", 0}, {"end", 1800}}}}}
        .dump();
  }
  if (url.find("/api/items/") != std::string::npos) {
    for (const auto& b : kBooks) {
      if (url.find(std::string("/api/items/") + b.id) != std::string::npos) {
        json j = book_json(b);
        json ch = json::array();
        const int n = 12;
        for (int i = 0; i < n; ++i) {
          ch.push_back({{"id", i}, {"title", "Chapter " + std::to_string(i + 1)},
                        {"start", b.duration * i / n}, {"end", b.duration * (i + 1) / n}});
        }
        j["media"]["chapters"] = ch;
        j["media"]["metadata"]["description"] = "<p>A public domain classic, read by volunteers.</p>";
        return j.dump();
      }
    }
  }
  if (url.find("/sync") != std::string::npos || url.find("/close") != std::string::npos) return "{}";
  return {};
}

class DemoHttp : public Http {
 public:
  HttpResponse get(const std::string& url, const Headers&) override { return answer(url, nullptr); }
  HttpResponse post_json(const std::string& url, const std::string& body, const Headers&) override {
    return answer(url, &body);
  }

  // Pretends to download: a short silent file, written slowly so the progress can be seen.
  HttpResponse download(const std::string& url, const std::string& path, const Progress& progress) override {
    HttpResponse r;
    if (url.find("demo.invalid/") == std::string::npos) {
      r.status = 404;
      return r;
    }
    const uint64_t total = 24ull * 1024 * 1024;  // what the progress shows
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
      r.error = "Cannot write the file";
      return r;
    }
    std::fclose(f);
    // A sparse file: shows the full size but takes no space.
    std::filesystem::resize_file(path, total);
    for (int step = 1; step <= 20; ++step) {
      std::this_thread::sleep_for(std::chrono::milliseconds(60));
      if (progress && !progress(total * step / 20, total)) {
        r.error = "Cancelled";
        return r;
      }
    }
    r.status = 200;
    return r;
  }

 private:
  static HttpResponse answer(const std::string& url, const std::string* body) {
    HttpResponse r;
    if (url.find("itunes.apple.com/lookup") != std::string::npos) {
      r.status = 200;
      json all = json::parse(search_json());
      all["results"] = json::array({all["results"][0]});
      r.body = all.dump();
      return r;
    }
    if (url.find("itunes.apple.com/search") != std::string::npos) {
      r.status = 200;
      r.body = search_json();
      return r;
    }
    for (const auto& s : kShows) {
      if (url == std::string("https://demo.invalid/feed/") + s.slug) {
        r.status = 200;
        r.body = feed_xml(s);
        return r;
      }
    }
    r.body = abs_answer(url, body);
    r.status = r.body.empty() ? 404 : 200;
    return r;
  }
};

}  // namespace

Http& demo_http() {
  static DemoHttp http;
  return http;
}

}  // namespace podshelf
