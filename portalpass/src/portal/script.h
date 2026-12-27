#pragma once

#include <map>
#include <string>
#include <vector>

namespace portalpass::portal {

// One piece of a value a page's script puts together, for example the letters of the last name, at most 11.
struct Piece {
  struct Step {
    enum class Do { Replace, Cut, Lower, Upper, Trim };
    Do what = Do::Trim;
    std::string pattern, with;  // Replace: a regular expression as JavaScript writes it
    bool all = false, any_case = false;
    size_t from = 0, to = std::string::npos;  // Cut
  };
  std::string box;   // the visible field it comes from; empty: fixed text
  std::string text;
  std::vector<Step> steps;
};
using Recipe = std::vector<Piece>;

struct Assignment {
  size_t at = 0;      // where in the script
  std::string value;  // the right-hand side
  std::string guard;  // the condition of an "if" right before it
};

std::string strip_comments(const std::string& js);
// "<name> = ...", or with a property "<name>.value = ...", also through getElementById("<name>").
std::vector<Assignment> assignments(const std::string& js, const std::string& name, const std::string& property);

// Reads how a script makes a value out of visible fields: text, fields and variables joined with '+', and
// replace, substring, trim and the like. Scripts are never run. `boxes`: names and ids -> field.
// False when there is anything it doesn't know.
bool read_recipe(const std::string& js, const Assignment& from, const std::map<std::string, std::string>& boxes, Recipe& out);

std::string cook(const Recipe& r, const std::map<std::string, std::string>& values);
std::string describe(const Recipe& r);  // "lastname (changed) + visitid"

}  // namespace portalpass::portal
