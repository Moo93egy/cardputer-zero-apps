#pragma once

#include <string>
#include <vector>

#include "media/models.h"
#include "net/http.h"

// CloudStream repositories: a JSON file that names lists of extensions. The format is the one the
// Android app reads (docs: recloudstream.github.io/csdocs).
namespace zerostream::ext {

// One extension in a repository's list, or an installed one.
struct Plugin {
  std::string internal_name;  // the same across versions
  std::string name;
  std::string description;
  std::string language;       // "en"
  std::vector<std::string> authors;
  std::vector<std::string> types;  // "Movie", "TvSeries", "Live", ...
  int version = 0;
  int status = 1;             // 0 down, 1 ok, 2 slow, 3 beta
  std::string cs3_url;        // the Android file
  std::string jar_url;        // the cross-platform file; empty: Android only
  std::string jar_hash;       // "sha256-<hex>", may be empty
  long jar_size = 0;
  std::string repository;     // address of the repository it came from
  std::string file;           // installed: name of the jar in the extensions folder

  bool runs_here() const { return !jar_url.empty(); }
  std::string id() const { return repository + "|" + internal_name; }
};

struct Repository {
  std::string url;
  std::string name;
  std::string description;
};

struct RepositoryContents {
  Repository repository;
  std::vector<Plugin> plugins;  // those that run here first, then by name
};

// What the person typed as a web address: "https://...", "cloudstreamrepo://...", "https://cs.repo/?..."
// or "example.com/repo.json". Empty: it is not an address. CloudStream's short codes ("abc") are
// looked up by fetch_repository.
std::string repository_address(const std::string& typed);
bool is_short_code(const std::string& typed);

media::Result<Repository> parse_repository(const std::string& body, std::vector<std::string>& lists);
media::Result<std::vector<Plugin>> parse_plugins(const std::string& body, const std::string& repository);

// Downloads a repository and its lists. Blocks.
media::Result<RepositoryContents> fetch_repository(net::Http& http, const std::string& typed);

// The installed extensions: jar files in <dir>/extensions and what is known about them in
// <dir>/extensions.json. Thread safe only in that install() may run on a worker; the list itself is
// changed on the UI thread.
class Installed {
 public:
  Installed() = default;
  explicit Installed(std::string dir);

  const std::vector<Plugin>& plugins() const { return plugins_; }
  const Plugin* find(const std::string& id) const;
  std::string folder() const { return dir_ + "/extensions"; }
  std::vector<std::string> jar_paths() const;

  // Downloads and checks the jar and writes it next to the others. Blocks; does not touch the list.
  // Gives the plugin with `file` set, for add().
  media::Result<Plugin> download(net::Http& http, const Plugin& p) const;
  void add(const Plugin& p);  // replaces an older version
  void remove(const std::string& id);
  void remove_repository(const std::string& url);

 private:
  void save() const;
  std::string dir_;
  std::vector<Plugin> plugins_;
};

}  // namespace zerostream::ext
