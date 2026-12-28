// The settings of a session: where it goes on the first page, the terminal and the rest behind "More settings".
#include <algorithm>
#include <cstdlib>

#include "platform/platform.h"
#include "term/render.h"
#include "ui/form.h"

namespace zutty::ui {

void terminal_size(const Profile& p, int& cols, int& rows) {
  const auto& f = term::kFonts[std::clamp(p.font, 0, term::kFontCount - 1)];
  cols = p.fixed_size ? 80 : platform::kScreenW / f.w;
  // Nothing tells the other side how wide the picture is, so it writes for 80 columns. The view folds long lines.
  if (p.kind == Kind::Serial || p.kind == Kind::Raw) cols = std::max(cols, 80);
  rows = p.fixed_size ? 24 : platform::kScreenH / f.h;
}

namespace {

enum class Mode { New, Existing, Usb };

std::vector<std::string> font_names() {
  std::vector<std::string> v;
  static const char* const size[] = {"Tiny", "Small", "Medium", "Large", "Huge"};
  for (int i = 0; i < term::kFontCount; ++i)
    v.push_back(std::string(size[i]) + ", " + std::to_string(platform::kScreenW / term::kFonts[i].w) + " x " + std::to_string(platform::kScreenH / term::kFonts[i].h));
  return v;
}

std::string join(const std::vector<std::string>& v) {
  std::string s;
  for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
  return s;
}

std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  for (const char c : s + ",") {
    if (c != ',') {
      if (c != ' ' || !cur.empty()) cur += c;
      continue;
    }
    while (!cur.empty() && cur.back() == ' ') cur.pop_back();
    if (!cur.empty()) out.push_back(cur);
    cur.clear();
  }
  return out;
}

std::string trim(std::string s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  s.erase(0, std::min(s.find_first_not_of(' '), s.size()));
  return s;
}

void more_settings(App& app, std::shared_ptr<Profile> p) {
  std::vector<Field> f;
  const bool ssh = p->kind == Kind::Ssh, serial = p->kind == Kind::Serial;
  std::vector<std::string> schemes;
  int scheme = 0;
  for (int i = 0; i < term::kSchemeCount; ++i) {
    schemes.push_back(term::kSchemes[i].name);
    if (p->scheme == term::kSchemes[i].id) scheme = i;
  }
  f.push_back(choice_field("font", "Letters", font_names(), p->font, "Also with fn+S and fn+D in a session"));
  f.push_back(choice_field("size", "Terminal size", {"What fits", "80 x 24"}, p->fixed_size, "80 x 24: for full-screen menus, the view moves along"));
  f.push_back(choice_field("scheme", "Colours", schemes, scheme));
  f.push_back(choice_field("log", "Log to a file", {"No", "Readable text", "Everything"}, p->log, "In ~/Zutty/logs, a new file each time"));
  if (ssh) {
    f.push_back(toggle_field("old", "Old devices", p->old_devices, "Allows outdated, weak encryption as well"));
    f.push_back(text_field("jump", "Go through", p->jump, "A host in between: user@host or user@host:port"));
    f.push_back(text_field("tunnels", "Tunnels", join(p->tunnels), "L 8080 localhost:80, R 9000 host:22, D 1080"));
    f.push_back(text_field("command", "Command", p->command, "Runs this instead of a login shell"));
    f.push_back(toggle_field("compress", "Compression", p->compress, "For slow lines"));
  }
  if (!serial) {
    f.push_back(text_field("keepalive", "Keepalive (s)", std::to_string(p->keepalive), "Seconds between signs of life, 0: none"));
    f.back().digits_only = true;
  }
  if (!ssh) {
    f.push_back(choice_field("enter", "Enter sends", {p->kind == Kind::Telnet ? "Telnet new line" : "CR", "CR LF", "LF"}, p->enter));
    f.push_back(choice_field("echo", "Local echo", {"Auto", "On", "Off"}, p->echo, "Shows what you type when the other side doesn't"));
    f.push_back(choice_field("edit", "Line editing", {"Auto", "On", "Off"}, p->line_edit, "On: a line is sent when you press Enter"));
    f.push_back(toggle_field("lfcr", "LF starts a line", p->lf_cr, "When the text runs down like stairs"));
  }
  f.push_back(choice_field("bs", "Backspace sends", {"Ctrl+? (127)", "Ctrl+H (8)"}, p->backspace_h));
  f.push_back(choice_field("charset", "Characters", {"UTF-8", "ISO 8859-1", "CP437 (DOS)"}, p->charset));
  if (!serial) f.push_back(text_field("term", "Terminal type", p->term, "xterm-256color fits nearly everything, else vt100"));
  f.push_back(button_field("ok", "Done"));
  app.nav->push(std::make_unique<FormScreen>(app, "More settings", f, [&app, p](FormScreen& s, const std::string&) {
    Profile n = *p;
    const auto has = [&](const char* id) { return s.field(id) != nullptr; };
    n.font = s.choice("font");
    n.fixed_size = s.choice("size") == 1;
    n.scheme = term::kSchemes[s.choice("scheme")].id;
    n.log = s.choice("log");
    if (has("old")) n.old_devices = s.on("old"), n.jump = trim(s.value("jump")), n.tunnels = split(s.value("tunnels")), n.command = trim(s.value("command")), n.compress = s.on("compress");
    if (has("keepalive")) n.keepalive = std::clamp(std::atoi(s.value("keepalive").c_str()), 0, 3600);
    if (has("enter")) n.enter = s.choice("enter"), n.echo = s.choice("echo"), n.line_edit = s.choice("edit"), n.lf_cr = s.on("lfcr");
    n.backspace_h = s.choice("bs") == 1;
    n.charset = s.choice("charset");
    if (has("term")) n.term = trim(s.value("term")).empty() ? "xterm-256color" : trim(s.value("term"));
    Profile probe = n;  // the host may not be typed yet
    if (probe.host.empty()) probe.host = "x";
    if (!probe.port) probe.port = 1;
    if (const std::string e = check(probe); !e.empty()) return s.set_status(e, true);
    *p = n;
    app.nav->remove(&s);
  }));
}

void edit(App& app, Profile start, Mode mode, const std::string& old_name) {
  auto p = std::make_shared<Profile>(std::move(start));
  auto form = std::make_unique<FormScreen>(app, mode == Mode::New ? "New session" : mode == Mode::Usb ? "Plugged-in adapters" : "Edit session", std::vector<Field>{}, nullptr);
  FormScreen* s = form.get();
  std::vector<Field> f;
  const auto when = [&](std::function<bool()> v) { f.back().visible = std::move(v); };
  const auto kind = [s, mode] { return mode == Mode::Usb ? Kind::Serial : static_cast<Kind>(s->choice("kind")); };
  const auto net = [kind] { return kind() != Kind::Serial; };
  const auto ssh = [kind] { return kind() == Kind::Ssh; };
  const auto serial = [kind] { return kind() == Kind::Serial; };

  if (mode != Mode::Usb) {
    f.push_back(choice_field("kind", "Connection", {"SSH", "Telnet", "Raw", "Serial"}, static_cast<int>(p->kind)));
    f.push_back(text_field("host", "Host", p->host, "Name or IP address")), when(net);
    f.push_back(text_field("port", "Port", p->port && p->port != default_port(p->kind) ? std::to_string(p->port) : "", "Empty: 22 for SSH, 23 for Telnet")), when(net);
    f.back().digits_only = true;
    f.push_back(text_field("user", "User", p->user, "Empty: asks each time")), when(ssh);
    std::vector<std::string> keys = {"Any, or password"};
    int key = 0;
    for (const auto& k : private_keys()) {
      keys.push_back(k);
      if (k == p->key) key = static_cast<int>(keys.size()) - 1;
    }
    if (!p->key.empty() && key == 0) keys.push_back(p->key), key = static_cast<int>(keys.size()) - 1;
    f.push_back(choice_field("key", "Key", keys, key, "Keys are made on the first page: M, SSH keys")), when(ssh);
    std::vector<std::string> ports = {"First USB adapter"};
    int port = 0;
    for (const auto& x : net::list_serial()) {
      ports.push_back(x.path);
      if (x.path == p->device) port = static_cast<int>(ports.size()) - 1;
    }
    if (!p->device.empty() && port == 0) ports.push_back(p->device), port = static_cast<int>(ports.size()) - 1;
    f.push_back(choice_field("device", "Serial port", ports, port)), when(serial);
  }
  f.push_back(text_field("baud", "Speed (baud)", std::to_string(p->baud), "Often 9600 or 115200. \"Find the speed\" is in the menu.")), when(serial);
  f.back().digits_only = true;
  f.push_back(choice_field("bits", "Data bits", {"5", "6", "7", "8"}, p->data_bits - 5)), when(serial);
  static const std::string parities = "noems";
  f.push_back(choice_field("parity", "Parity", {"None", "Odd", "Even", "Mark", "Space"}, static_cast<int>(parities.find(p->parity)))), when(serial);
  f.push_back(choice_field("stop", "Stop bits", {"1", "2"}, p->stop_bits - 1)), when(serial);
  f.push_back(choice_field("flow", "Flow control", {"None", "XON/XOFF", "RTS/CTS"}, p->flow)), when(serial);
  if (mode != Mode::Usb) f.push_back(text_field("name", "Name", p->name, "For the list. Empty: the address"));
  f.push_back(button_field("more", "More settings"));
  f.push_back(button_field("save", "Save"));
  if (mode == Mode::New) f.push_back(button_field("connect", "Connect without saving"));

  const auto collect = [p, mode](FormScreen& x) {
    if (mode != Mode::Usb) {
      p->kind = static_cast<Kind>(x.choice("kind"));
      p->host = trim(x.value("host"));
      p->port = x.value("port").empty() ? default_port(p->kind) : std::atoi(x.value("port").c_str());
      p->user = trim(x.value("user"));
      p->key = x.choice("key") ? x.choice_text("key") : "";
      p->device = x.choice("device") ? x.choice_text("device") : "";
      p->name = trim(x.value("name"));
      // admin@switch in the host row, as in PuTTY.
      if (const size_t at = p->host.rfind('@'); p->kind == Kind::Ssh && at != std::string::npos) p->user = p->host.substr(0, at), p->host = p->host.substr(at + 1);
    }
    p->baud = static_cast<uint32_t>(std::strtoul(x.value("baud").c_str(), nullptr, 10));
    p->data_bits = 5 + x.choice("bits");
    p->parity = parities[static_cast<size_t>(x.choice("parity"))];
    p->stop_bits = 1 + x.choice("stop");
    p->flow = x.choice("flow");
  };
  form->set_fields(f, [&app, p, mode, old_name, collect](FormScreen& x, const std::string& button) {
    collect(x);
    if (button == "more") return more_settings(app, p);
    if (p->kind == Kind::Raw && x.value("port").empty()) return x.focus("port"), x.set_status("A raw connection needs a port", true);
    if (const std::string e = check(*p); !e.empty()) return x.set_status(e, true);
    if (button == "connect") {
      app.nav->remove(&x);
      return app.start(*p);
    }
    if (mode == Mode::Usb) {
      app.store.usb = *p;
    } else {
      if (p->name.empty()) p->name = p->target();
      if (p->name != old_name && app.store.find(p->name)) return x.focus("name"), x.set_status("There is already a session with this name", true);
      if (Profile* o = old_name.empty() ? nullptr : app.store.find(old_name)) *o = *p;
      else app.store.sessions.push_back(*p);
      app.store.sort();
      for (const auto& r : app.sessions)
        if (!old_name.empty() && r->saved_as == old_name) r->saved_as = p->name;
    }
    app.save_store();
    app.nav->remove(&x);
  });
  app.nav->push(std::move(form));
}

}  // namespace

void new_session(App& app, Profile start) { edit(app, std::move(start), Mode::New, ""); }
void edit_usb(App& app) { edit(app, app.store.usb, Mode::Usb, ""); }
void edit_session(App& app, const std::string& name) {
  if (const Profile* p = app.store.find(name)) edit(app, *p, Mode::Existing, name);
}

void save_as(App& app, std::shared_ptr<net::Session> session) {
  app.ask("Save this session", "Name", session->profile.title(), "", [&app, session](const std::string& t) -> std::string {
    const std::string name = trim(t);
    if (name.empty()) return "Type a name";
    if (app.store.find(name)) return "There is already a session with this name";
    Profile p = session->profile;
    p.name = name;
    if (session->from_usb) p.device.clear();  // whichever port it is plugged into next time
    app.store.sessions.push_back(p);
    app.store.sort();
    app.save_store();
    session->saved_as = session->profile.name = name;
    session->from_usb = false;
    app.info("Saved");
    return "";
  });
}

}  // namespace zutty::ui
