#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "portal/script.h"

namespace portalpass::portal {

struct Input {
  std::string name;
  std::string type;   // text, password, email, tel, number, hidden, checkbox, radio, select, submit, button, textarea
  std::string value;
  std::string label;  // what the person reads next to it
  std::string id;
  std::string onclick;
  bool checked = false;
  bool disabled = false;
  std::vector<std::pair<std::string, std::string>> options;  // select, radio: value, label
  Recipe recipe;  // hidden, filled by the page's script from visible fields

  bool visible() const { return type != "hidden" && !disabled; }
  bool is_button() const { return type == "submit" || type == "button"; }
  bool is_entry() const { return visible() && !is_button(); }
};

struct Form {
  std::string action;  // absolute; empty when it is not a web address
  std::string raw_action;  // as written in the page
  bool scripted = false;   // the page's script sends it, without the button's own value
  bool guessed = false;    // the script does something we can't read
  std::string method = "GET";
  std::string name;
  std::string onsubmit;
  std::vector<Input> inputs;

  bool has_password() const;
  bool is_login() const;     // asks who you are: a password box, or a hidden password a script fills
  std::string key(size_t input) const;  // the input's name, or "#3" for one without a name
  bool has_entries() const;  // anything to fill in or tick
  Input* find(const std::string& name);
  const Input* find(const std::string& name) const;
};

// The parts of a sign-in page that matter. Not a browser: scripts are only searched, never run.
struct Page {
  std::string url;
  std::string title;
  std::string source;   // the page itself, for the report
  std::string text;     // visible text, one block per line
  std::vector<Form> forms;
  std::string refresh;  // <meta http-equiv=refresh>, absolute
  int refresh_s = 0;
  std::string scripts;  // all inline scripts, and event handlers of <body>
  std::vector<std::string> script_files;  // absolute
  std::vector<std::string> frames;        // absolute
  bool loose_password = false;            // a password box outside any form: only scripts can send it
  std::string wispr_login;                // LoginURL of a WISPr answer

  // The form to show: the one with a password, else the one with something to fill in, else one with a button.
  int main_form() const;
  // "location.href = '...'" in a script, absolute.
  std::string script_redirect() const;
  // A form a script sends by itself (a hand-over between two servers): its index, or -1.
  int auto_form() const;
};

// Cisco controllers: does what the script of their sample page does when the button is pressed. Finds the
// address the form goes to, fills redirect_url, and pairs hidden user name and password boxes with the
// visible ones ("Family name", "Badge number"). False: not such a form.
bool prepare_cisco_form(const Page& page, Form& form);
Page parse_page(const std::string& html, const std::string& url);
std::string decode_entities(const std::string& s);
// Sentences that look like an error message ("Invalid user name or password").
std::string error_text(const Page& page);

}  // namespace portalpass::portal
