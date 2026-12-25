#pragma once

#include <memory>

#include "ext/host.h"
#include "source/source.h"

namespace zerostream::source {

// A source inside a CloudStream extension, reached through the host process.
class Extension : public Source {
 public:
  Extension(std::shared_ptr<ext::Host> host, const json& provider);
  std::string id() const override { return "ext:" + key_; }
  std::string name() const override { return name_; }
  std::string language() const override { return lang_; }
  std::vector<std::string> sections() const override { return sections_; }
  media::Result<std::vector<media::Row>> home(int section) override;
  media::Result<std::vector<media::Entry>> search(const std::string& query) override;
  media::Result<media::Details> open(const media::Entry& e) override;
  media::Result<media::Links> links(const media::Entry& e) override;

  // Parsers, apart for the tests.
  static std::vector<media::Entry> parse_items(const json& items, const std::string& source);
  static media::Details parse_details(const json& answer, const media::Entry& e);
  static media::Links parse_links(const json& answer);
  // What is needed to list the source without starting the host.
  json describe() const;

 private:
  media::Result<json> ask(json message);
  std::shared_ptr<ext::Host> host_;
  std::string key_, name_, lang_;
  std::vector<std::string> sections_;
};

}  // namespace zerostream::source
