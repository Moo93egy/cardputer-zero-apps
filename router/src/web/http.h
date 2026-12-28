// Just enough HTTP for one page and its requests.
#pragma once

#include <map>
#include <string>

namespace zerorouter::web {

struct Request {
  std::string method, path, body;
  std::map<std::string, std::string> headers;  // names in lower case
  std::string cookie(const std::string& name) const;
};
enum class Parsed { More, Done, Bad };
// Reads one request from what has arrived. 256 KB at most.
Parsed parse(const std::string& in, Request& out);
std::string answer(int code, const std::string& type, const std::string& body, const std::string& more_headers = "");

}  // namespace zerorouter::web
