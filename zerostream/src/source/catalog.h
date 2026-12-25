#pragma once

#include <memory>
#include <string>
#include <vector>

#include "ext/host.h"
#include "ext/repository.h"
#include "net/http.h"
#include "source/source.h"

namespace zerostream::source {

// All sources: the built-in one and those in the installed extensions. What the extensions hold is
// remembered in <dir>/sources.json, so the list is there at once and Java only starts when an
// extension is really used.
//
// UI thread only, except where noted.
class Catalog {
 public:
  // `dir`: the folder for extensions. `host`: null makes the real one.
  Catalog(net::Http& http, std::string dir, std::shared_ptr<ext::Host> host = nullptr);

  const std::vector<std::shared_ptr<Source>>& sources() const { return sources_; }
  // Never null: the built-in source when `id` is gone.
  std::shared_ptr<Source> find(const std::string& id) const;
  // Does this source still exist (its extension may be removed)?
  bool has(const std::string& id) const;

  ext::Installed& installed() { return installed_; }
  const std::shared_ptr<ext::Host>& host() const { return host_; }

  // After installed() changed: drops the sources that are gone.
  void refresh();
  // Starts the extensions again and asks which sources they hold. Blocks: call on a worker, with copies of host() and
  // installed().jar_paths().
  static media::Result<json> probe(ext::Host& host, std::vector<std::string> jars);
  // Takes the answer of probe(). Gives the text of what did not load; empty when all did.
  std::string apply(const json& loaded);

 private:
  void rebuild();
  void save() const;
  std::string dir_;
  std::shared_ptr<ext::Host> host_;
  std::shared_ptr<Source> archive_;
  ext::Installed installed_;
  json providers_ = json::array();
  std::vector<std::shared_ptr<Source>> sources_;
};

}  // namespace zerostream::source
