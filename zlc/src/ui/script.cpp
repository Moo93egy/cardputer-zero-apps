#include "ui/script.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

#include "core/log.h"

namespace zlc::ui {
namespace {

KeyEvent named_key(const std::string& n) {
  KeyEvent k;
  if (n == "up") k.key = Key::Up;
  else if (n == "down") k.key = Key::Down;
  else if (n == "left") k.key = Key::Left;
  else if (n == "right") k.key = Key::Right;
  else if (n == "enter") k.key = Key::Enter;
  else if (n == "esc") k.key = Key::Esc;
  else if (n == "tab") k.key = Key::Tab;
  else if (n == "bs") k.key = Key::Backspace;
  else if (n == "lang") k.key = Key::SwitchLanguage;
  else if (n == "pp") k.key = Key::PlayPause;
  else if (n == "next") k.key = Key::Next;
  else if (n == "prev") k.key = Key::Prev;
  else if (n == "volup") k.key = Key::VolumeUp;
  else if (n == "voldown") k.key = Key::VolumeDown;
  else if (n == "pgdn") k.key = Key::PageDown;
  else if (n == "pgup") k.key = Key::PageUp;
  else if (n == "home") k.key = Key::Home;
  else if (n == "end") k.key = Key::End;
  return k;
}

}  // namespace

Script::Script(const std::string& path) : rng_(1) {
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line[0] != '#') lines_.push_back(line);
  }
  const char* d = std::getenv("ZLC_SHOT_DIR");
  shot_dir_ = d && *d ? d : ".";
  log::info("script: %zu commands", lines_.size());
}

bool Script::tick(uint32_t now, std::vector<KeyEvent>& keys, platform::Platform& plat, bool busy) {
  if (static_cast<int32_t>(now - wait_until_) < 0) return true;
  if (hold_ms_) {
    if (now - hold_from_ >= hold_ms_) hold_ms_ = 0;
    else keys.push_back(held_);
    return true;
  }
  if (monkey_left_ > 0) {
    static const Key pool[] = {Key::Up, Key::Down, Key::Left, Key::Right, Key::Enter, Key::Enter, Key::Esc,
                               Key::Tab, Key::Backspace, Key::PlayPause, Key::Next, Key::Prev, Key::Char};
    KeyEvent k;
    k.key = pool[rng_() % (sizeof(pool) / sizeof(pool[0]))];
    if (k.key == Key::Char) k.ch = static_cast<char>(' ' + rng_() % 95), k.shift = k.ch >= 'A' && k.ch <= 'Z', k.ctrl = rng_() % 8 == 0 && k.ch != 'q';
    keys.push_back(k);
    --monkey_left_;
    wait_until_ = now + 30;
    return true;
  }
  if (pc_ >= lines_.size()) return false;
  std::istringstream ss(lines_[pc_]);
  std::string cmd;
  ss >> cmd;
  if (cmd == "idle") {
    if (busy) return true;
    wait_until_ = now + 150;  // let the result draw
    ++pc_;
    return true;
  }
  ++pc_;
  if (cmd == "hold") {  // a key and how many ms
    std::string n;
    ss >> n >> hold_ms_;
    held_ = named_key(n);
    hold_from_ = now;
    keys.push_back(held_);
    held_.repeat = true;
  } else if (cmd == "key") {
    std::string n;
    ss >> n;
    KeyEvent k = named_key(n.substr(n.rfind('+') + 1));
    k.ctrl = n.find("ctrl+") != std::string::npos;
    k.shift = n.find("shift+") != std::string::npos;
    k.alt = n.find("alt+") != std::string::npos;
    if (k.key == Key::None && !n.empty()) {
      k.key = Key::Char;
      k.ch = n.size() > 4 && n.compare(n.size() - 5, 5, "space") == 0 ? ' ' : n.back();
      if (k.shift && k.ch >= 'a' && k.ch <= 'z') k.ch = static_cast<char>(k.ch - 'a' + 'A');
    }
    keys.push_back(k);
    wait_until_ = now + 60;
  } else if (cmd == "type") {
    std::string rest;
    std::getline(ss, rest);
    if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
    for (char c : rest) keys.push_back(KeyEvent{Key::Char, c, false, c >= 'A' && c <= 'Z'});
    wait_until_ = now + 60;
  } else if (cmd == "wait") {
    int ms = 0;
    ss >> ms;
    wait_until_ = now + static_cast<uint32_t>(ms);
  } else if (cmd == "shot") {
    std::string n;
    ss >> n;
    if (!plat.snapshot(shot_dir_ + "/" + n + ".ppm")) log::warn("script: snapshot %s failed", n.c_str());
  } else if (cmd == "monkey") {
    unsigned seed = 1;
    ss >> monkey_left_ >> seed;
    rng_.seed(seed);
  } else if (cmd == "quit") {
    return false;
  }
  return true;
}

}  // namespace zlc::ui
