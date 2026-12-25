#include "source/catalog.h"

#include <filesystem>
#include <fstream>
#include <set>

#include "core/log.h"
#include "source/archive.h"
#include "source/extension.h"

namespace zerostream::source {
namespace fs = std::filesystem;

Catalog::Catalog(net::Http& http, std::string dir, std::shared_ptr<ext::Host> host)
    : dir_(std::move(dir)), host_(std::move(host)), archive_(std::make_shared<Archive>(http)) {
  std::error_code ec;
  fs::create_directories(dir_ + "/extensions", ec);
  installed_ = ext::Installed(dir_);
  if (!host_) host_ = std::make_shared<ext::Host>(dir_);
  host_->set_jars(installed_.jar_paths());
  std::ifstream in(dir_ + "/sources.json");
  json j = json::parse(in, nullptr, false);
  if (j.is_array()) providers_ = std::move(j);
  rebuild();
}

std::shared_ptr<Source> Catalog::find(const std::string& id) const {
  for (const auto& s : sources_) if (s->id() == id) return s;
  return archive_;
}

bool Catalog::has(const std::string& id) const {
  for (const auto& s : sources_) if (s->id() == id) return true;
  return false;
}

void Catalog::refresh() {
  rebuild();
  save();
}

media::Result<json> Catalog::probe(ext::Host& host, std::vector<std::string> jars) {
  host.set_jars(std::move(jars));
  return host.loaded();
}

std::string Catalog::apply(const json& loaded) {
  providers_ = jarr(loaded, "providers");
  rebuild();
  save();
  std::string failed;
  for (const auto& f : jarr(loaded, "failed")) {
    log::warn("extension %s: %s", jstr(f, "jar").c_str(), jstr(f, "error").c_str());
    if (!failed.empty()) failed += "\n";
    failed += fs::path(jstr(f, "jar")).stem().string() + ": " + jstr(f, "error");
  }
  return failed;
}

void Catalog::rebuild() {
  // Only sources whose extension is still installed.
  std::set<std::string> jars;
  for (const auto& path : installed_.jar_paths()) jars.insert(fs::path(path).stem().string());
  json kept = json::array();
  sources_ = {archive_};
  for (const auto& p : providers_) {
    const std::string key = jstr(p, "key");
    if (!jars.count(key.substr(0, key.find('/')))) continue;
    auto s = std::make_shared<Extension>(host_, p);
    kept.push_back(s->describe());
    sources_.push_back(std::move(s));
  }
  providers_ = std::move(kept);
}

void Catalog::save() const {
  std::ofstream out(dir_ + "/sources.json.tmp", std::ios::trunc);
  out << providers_.dump(1, ' ', false, json::error_handler_t::replace);
  out.close();
  std::error_code ec;
  if (out) fs::rename(dir_ + "/sources.json.tmp", dir_ + "/sources.json", ec);
  if (!out || ec) log::error("cannot save the list of sources");
}

}  // namespace zerostream::source
