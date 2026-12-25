#pragma once

#include "net/http.h"
#include "source/source.h"

namespace zerostream::source {

// The built-in source: films and series on the Internet Archive that are marked as public domain.
class Archive : public Source {
 public:
  explicit Archive(net::Http& http) : http_(http) {}
  std::string id() const override { return "archive"; }
  std::string name() const override { return "Public Domain Films"; }
  std::string language() const override { return "en"; }
  std::vector<std::string> sections() const override;
  media::Result<std::vector<media::Row>> home(int section) override;
  media::Result<std::vector<media::Entry>> search(const std::string& query) override;
  media::Result<media::Details> open(const media::Entry& e) override;
  media::Result<media::Links> links(const media::Entry& e) override;

  // Parsers, apart for the tests.
  static media::Result<std::vector<media::Entry>> parse_search(const std::string& body);
  static media::Result<media::Details> parse_item(const std::string& body, const media::Entry& e);
  static media::Result<media::Links> parse_links(const std::string& body, const std::string& data);

 private:
  media::Result<std::vector<media::Entry>> query(const std::string& q, int rows);
  media::Result<std::string> get(const std::string& url);
  net::Http& http_;
};

}  // namespace zerostream::source
