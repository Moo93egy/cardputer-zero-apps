#include "media/entry_json.h"

namespace zerostream::media {

json to_json(const Entry& e) {
  json j = {{"k", kind_name(e.kind)}, {"src", e.source}, {"id", e.id}, {"n", e.name}};
  auto put = [&j](const char* k, const std::string& v) {
    if (!v.empty()) j[k] = v;
  };
  put("img", e.image);
  put("data", e.data);
  put("sid", e.series_id);
  put("sn", e.series_name);
  put("g", e.genre);
  if (!e.image_headers.empty()) j["imgh"] = e.image_headers;
  if (e.year) j["y"] = e.year;
  if (e.rating > 0) j["r"] = e.rating;
  if (e.duration_s) j["d"] = e.duration_s;
  if (e.season >= 0) j["s"] = e.season;
  if (e.episode >= 0) j["e"] = e.episode;
  return j;
}

bool from_json(const json& j, Entry& e) {
  if (!j.is_object() || !kind_from_name(jstr(j, "k"), e.kind)) return false;
  e.source = jstr(j, "src");
  e.id = jstr(j, "id");
  if (e.id.empty() || e.source.empty()) return false;
  e.name = jstr(j, "n");
  e.image = jstr(j, "img");
  for (const auto& h : jarr(j, "imgh")) if (h.is_string()) e.image_headers.push_back(h.get<std::string>());
  e.data = jstr(j, "data");
  e.series_id = jstr(j, "sid");
  e.series_name = jstr(j, "sn");
  e.genre = jstr(j, "g");
  e.year = jint(j, "y");
  if (auto it = j.find("r"); it != j.end() && it->is_number()) e.rating = it->get<double>();
  e.duration_s = jint(j, "d");
  e.season = jint(j, "s", -1);
  e.episode = jint(j, "e", -1);
  return true;
}

}  // namespace zerostream::media
