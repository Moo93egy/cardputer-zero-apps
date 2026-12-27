// The portal's form, drawn with our own fields.
#include <algorithm>

#include "ui/app.h"
#include "ui/form.h"

namespace portalpass::ui {

std::unique_ptr<Screen> make_sign_in_screen(App& app, const std::string& error, std::function<void(portal::State)> done) {
  const portal::Form form = *app.state.sign_in_form();
  const net::Url to = net::parse_url(form.action);
  const store::Login* saved = app.saved_login();
  auto known = [&](const std::string& name) -> const std::string* {
    if (auto it = app.typed.find(name); it != app.typed.end()) return &it->second;
    if (saved) if (auto it = saved->values.find(name); it != saved->values.end()) return &it->second;
    return nullptr;
  };

  std::vector<Field> f;
  f.push_back(note_field((to.tls() ? "Goes encrypted to " : "NOT ENCRYPTED, goes to ") + to.host));
  std::string first_empty, first_button;
  for (size_t i = 0; i < form.inputs.size(); ++i) {
    const portal::Input& in = form.inputs[i];
    if (!in.is_entry() || (in.name.empty() && in.type != "checkbox")) continue;
    const std::string id = "f" + std::to_string(i);
    const std::string* v = known(form.key(i));
    if (in.type == "checkbox") {
      f.push_back(toggle_field(id, in.label.empty() ? "I agree" : in.label, v ? !v->empty() : in.checked, in.label));
    } else if (in.type == "select" || in.type == "radio") {
      std::vector<std::string> names;
      int at = 0;
      for (size_t o = 0; o < in.options.size(); ++o) {
        names.push_back(in.options[o].second.empty() ? in.options[o].first : in.options[o].second);
        if (in.options[o].first == (v ? *v : in.value)) at = static_cast<int>(o);
      }
      f.push_back(choice_field(id, in.label, names, at));
    } else {
      Field t = in.type == "password" ? password_field(id, in.label, in.label) : text_field(id, in.label, "", in.label);
      t.value = v ? *v : in.value;
      if (t.value.empty() && first_empty.empty()) first_empty = id;
      f.push_back(t);
    }
  }
  const bool login = form.is_login() || std::any_of(form.inputs.begin(), form.inputs.end(), [](const portal::Input& i) { return i.type == "text" || i.type == "email" || i.type == "tel"; });
  if (login) {
    f.push_back(toggle_field("remember", "Remember", saved != nullptr, "Keep it on this device for " + app.state.net.ssid));
    if (to.tls()) f.push_back(toggle_field("auto", "Automatic", saved && saved->automatic, "Sign in without asking when the app opens"));
  }
  for (size_t i = 0; i < form.inputs.size(); ++i) {
    if (!form.inputs[i].is_button()) continue;
    const std::string id = "b" + std::to_string(i);
    if (first_button.empty()) first_button = id;
    f.push_back(button_field(id, form.inputs[i].label));
  }
  if (first_button.empty()) f.push_back(button_field(first_button = "b", login ? "Sign in" : "Continue"));

  const std::string title = app.state.page.title.empty() ? "Sign in" : app.state.page.title;
  auto screen = std::make_unique<FormScreen>(app, title, std::move(f), [&app, form, to, login, done](FormScreen& fs, const std::string& b) {
    portal::Values v;
    for (size_t i = 0; i < form.inputs.size(); ++i) {
      const portal::Input& in = form.inputs[i];
      const std::string id = "f" + std::to_string(i);
      if (!fs.field(id)) continue;
      // A box without a name is never sent: the page's script only lets you go on once it is ticked.
      if (in.type == "checkbox" && in.name.empty() && !fs.on(id)) {
        fs.focus(id);
        fs.set_status("Tick \"" + (in.label.empty() ? "I agree" : in.label) + "\" first", true);
        return;
      }
      if (in.type == "checkbox") v[form.key(i)] = fs.on(id) ? "1" : "";
      else if (in.type == "select" || in.type == "radio") v[in.name] = in.options.empty() ? "" : in.options[static_cast<size_t>(fs.choice(id))].first;
      else v[in.name] = fs.value(id);
    }
    app.typed = v;
    if (login && !app.demo) {
      auto& all = app.config.logins;
      const std::string network = app.state.net.ssid, origin = to.origin();
      all.erase(std::remove_if(all.begin(), all.end(), [&](const store::Login& l) { return l.network == network && l.origin == origin; }), all.end());
      if (fs.on("remember")) all.push_back({network, origin, v, fs.on("auto")});
      app.save();
    }
    const int button = b.size() > 1 ? std::atoi(b.c_str() + 1) : -1;
    fs.set_busy(true, "Signing in...");
    auto e = app.engine;
    app.work->run(fs.alive(), [e, at = app.state, v, button] { return e->submit(at, v, button); }, [done](portal::State s) { done(std::move(s)); });
  });
  screen->focus(first_empty.empty() ? first_button : first_empty);
  if (!error.empty()) screen->set_status(error, true);
  return screen;
}

}  // namespace portalpass::ui
