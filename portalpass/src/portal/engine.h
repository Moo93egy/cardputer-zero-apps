#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/redact.h"
#include "net/fetch.h"
#include "net/netinfo.h"
#include "net/tls.h"
#include "portal/html.h"

namespace portalpass::portal {

// Something that explains a failed sign-in, in plain words.
struct Finding {
  enum class Level { Info, Warning, Problem };
  std::string id;
  Level level = Level::Info;
  std::string title;   // fits one line
  std::string detail;  // what it means and what to do
};

struct State {
  enum class Kind {
    NoNetwork,     // not connected
    Online,        // the internet answers
    SignIn,        // a form is ready to fill in
    NeedsBrowser,  // the page only works with scripts
    Untrusted,     // the certificate needs a decision
    Stuck,         // a step of the portal cannot be reached
    Blocked,       // no internet and no sign-in page either
  };
  Kind kind = Kind::NoNetwork;
  net::NetInfo net;
  Page page;
  int form = -1;             // index in page.forms, for SignIn
  std::string message;       // what the portal said, or what failed
  bool after_submit = false; // this is the answer to a sign-in
  std::string host;          // host that failed (Stuck) or shows the page
  net::CertInfo cert;        // Untrusted
  std::vector<Finding> findings;

  const Form* sign_in_form() const { return form >= 0 && form < static_cast<int>(page.forms.size()) ? &page.forms[static_cast<size_t>(form)] : nullptr; }
};

struct Step {
  std::string what;    // "GET https://..." with values removed
  std::string result;  // "302, to https://..." or the error
  int ms = 0;
};

using Values = std::map<std::string, std::string>;  // field name -> value; checkboxes: "1" or ""

// Finds the sign-in page, follows it, sends the form and checks the result. All calls block: use a worker.
class Engine {
 public:
  struct Env {
    std::function<net::NetInfo()> netinfo;
    std::function<void(const net::NetInfo&)> use_network;  // point the lookups at this network
    std::function<net::Dns::Answer(const std::string&)> network_lookup;
    std::function<net::Dns::Answer(const std::string&)> system_lookup;  // what other programs get
    std::function<void(int)> sleep_ms;
    net::Fetcher* fetcher = nullptr;
  };
  explicit Engine(Env env) : env_(std::move(env)) {}

  State check();                          // is there a portal? opens its page
  State open(const std::string& url);     // the person typed or picked an address
  State submit(const State& at, const Values& values, int button);  // button: index into inputs, or -1
  bool online(bool quiet = false);        // a quick look, no page is opened; quiet: not in the report
  void trust(const std::string& host_port, const std::string& pin) { pins_[host_port] = pin; }
  const std::map<std::string, std::string>& pins() const { return pins_; }
  void set_user_agent(const std::string& ua) { user_agent_ = ua; }

  Redactor& redactor() { return redactor_; }
  void note(const std::string& what, const std::string& result) { add_step({what, result, 0}); }
  // The whole story as text, safe to share. `browser_log` comes from the full browser.
  std::string report(const State& s, const std::vector<std::string>& browser_log) const;
  const std::vector<Step>& steps() const { return steps_; }

  // The fields a form sends, as a browser would send them (tested on its own).
  static net::Params build_params(const Page& page, const Form& form, const Values& values, int button);

 private:
  net::Response request(const net::Request& r);
  State follow(net::Request first, State s);
  State arrived(net::Response r, const std::string& url, State s);
  void diagnose(State& s);
  void add_step(Step s);
  bool probe(State& s, net::Response& portal, std::string& portal_url);

  Env env_;
  Redactor redactor_;
  std::string user_agent_;
  std::map<std::string, std::string> pins_;
  std::vector<Step> steps_;
  std::vector<std::string> hosts_;   // every host met on the way
  std::vector<Finding> met_;         // found while following
  std::string last_url_;
  std::vector<std::pair<std::string, std::string>> sources_;  // pages a person would see: address, source
  long long clock_error_ = 0;        // seconds this device is ahead of the network's date
  bool plain_http_form_ = false;
  bool quiet_ = false;
};

}  // namespace portalpass::portal
