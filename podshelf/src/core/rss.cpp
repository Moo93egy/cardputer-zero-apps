#include "core/rss.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <pugixml.hpp>

#include "core/text.h"

namespace podshelf {

namespace {

// Child by local name, ignoring the namespace prefix ("itunes:image" matches "image" with any prefix).
pugi::xml_node child_local(const pugi::xml_node& parent, const char* local, const char* prefix = nullptr) {
  for (pugi::xml_node c = parent.first_child(); c; c = c.next_sibling()) {
    const char* name = c.name();
    const char* colon = std::strchr(name, ':');
    if (prefix) {
      if (colon && std::strncmp(name, prefix, static_cast<size_t>(colon - name)) == 0 &&
          std::strlen(prefix) == static_cast<size_t>(colon - name) && std::strcmp(colon + 1, local) == 0) {
        return c;
      }
    } else if (!colon && std::strcmp(name, local) == 0) {
      return c;
    }
  }
  return {};
}

std::string text_of(const pugi::xml_node& n) {
  if (!n) return {};
  std::string s;
  for (pugi::xml_node c = n.first_child(); c; c = c.next_sibling()) {
    if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata) s += c.value();
  }
  return trim(s);
}

bool is_audio(const std::string& mime, const std::string& url) {
  if (starts_with(mime, "audio/")) return true;
  if (starts_with(mime, "video/")) return true;  // mpv plays the sound of video podcasts too
  const std::string u = to_lower(url.substr(0, url.find('?')));
  for (const char* ext : {".mp3", ".m4a", ".aac", ".ogg", ".opus", ".oga", ".flac", ".wav", ".mp4", ".m4b"}) {
    if (u.size() >= std::strlen(ext) && u.compare(u.size() - std::strlen(ext), std::strlen(ext), ext) == 0) return true;
  }
  return mime.empty() || mime == "application/octet-stream";
}

}  // namespace

bool parse_feed(const std::string& xml, const std::string& feed_url, Feed& out, std::string& error) {
  pugi::xml_document doc;
  const pugi::xml_parse_result res = doc.load_buffer(xml.data(), xml.size(), pugi::parse_default | pugi::parse_cdata);
  if (!res) {
    error = std::string("Not a valid feed (") + res.description() + ")";
    return false;
  }
  pugi::xml_node channel = doc.child("rss").child("channel");
  if (!channel) {
    error = "Not a podcast feed";
    return false;
  }
  out = Feed{};
  out.podcast.feed_url = feed_url;
  out.podcast.title = strip_html(text_of(child_local(channel, "title")));
  out.podcast.author = text_of(child_local(channel, "author", "itunes"));
  if (out.podcast.author.empty()) out.podcast.author = text_of(child_local(channel, "managingEditor"));
  if (auto img = child_local(channel, "image", "itunes")) out.podcast.artwork_url = img.attribute("href").value();
  if (out.podcast.artwork_url.empty()) out.podcast.artwork_url = text_of(child_local(child_local(channel, "image"), "url"));
  out.description = strip_html(text_of(child_local(channel, "description")));
  if (out.description.empty()) out.description = strip_html(text_of(child_local(channel, "summary", "itunes")));

  for (pugi::xml_node item = channel.child("item"); item; item = item.next_sibling("item")) {
    pugi::xml_node enc = child_local(item, "enclosure");
    if (!enc) continue;
    Episode ep;
    ep.audio_url = trim(enc.attribute("url").value());
    ep.mime = to_lower(trim(enc.attribute("type").value()));
    if (ep.audio_url.empty() || !is_audio(ep.mime, ep.audio_url)) continue;
    ep.title = strip_html(text_of(child_local(item, "title")));
    if (ep.title.empty()) ep.title = "Untitled episode";
    ep.guid = text_of(child_local(item, "guid"));
    if (ep.guid.empty()) ep.guid = ep.audio_url;
    ep.published = parse_rfc822(text_of(child_local(item, "pubDate")));
    ep.duration = parse_duration(text_of(child_local(item, "duration", "itunes")));
    ep.size = std::strtoull(trim(enc.attribute("length").value()).c_str(), nullptr, 10);
    if (ep.size < 1024) ep.size = 0;  // feeds often put 0 or 1 here when they do not know
    std::string desc = text_of(child_local(item, "summary", "itunes"));
    if (desc.empty()) desc = text_of(child_local(item, "description"));
    ep.description = strip_html(desc);
    if (ep.description.size() > 2000) ep.description = ep.description.substr(0, 2000) + "...";
    out.episodes.push_back(std::move(ep));
  }
  // Newest first. Feeds without dates keep their own order.
  std::stable_sort(out.episodes.begin(), out.episodes.end(),
                   [](const Episode& a, const Episode& b) { return a.published > b.published; });
  return true;
}

}  // namespace podshelf
