#include <algorithm>
#include <memory>

#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

namespace {

Row item_row(const AbsItem& it) {
  Row r;
  r.title = it.title.empty() ? "Untitled" : it.title;
  r.tile = r.title;
  std::string sub = it.author;
  if (it.media_type == "podcast") {
    if (it.num_episodes > 0) sub += (sub.empty() ? "" : "  ·  ") + std::to_string(it.num_episodes) + " episodes";
  } else if (it.progress.finished) {
    r.right = LV_SYMBOL_OK;
    r.right_color = color::kOk;
  } else if (it.progress.current_time > 0 && it.duration > 0) {
    r.progress = it.progress.current_time / it.duration;
    sub += (sub.empty() ? "" : "  ·  ") + format_length(it.duration - it.progress.current_time) + " left";
  } else if (it.duration > 0) {
    sub += (sub.empty() ? "" : "  ·  ") + format_length(it.duration);
  }
  r.subtitle = sub.empty() ? " " : sub;
  return r;
}

}  // namespace

// --- Login ---

void AbsLoginScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Audiobookshelf sign-in", color::kAccent2);
  const AbsAccount& acct = app_.state().abs();
  const char* labels[] = {"Server", "User", "Password"};
  const char* hints[] = {"192.168.1.5:13378 or https://abs.example.com", "User name (empty for an API key)",
                         "Password or API key"};
  for (int i = 0; i < 3; ++i) {
    const int y = kHeaderH + 6 + i * 30;
    lv_obj_t* l = make_label(root, app_.fonts().small, color::kDim, labels[i]);
    lv_obj_set_pos(l, 8, y + 4);
    fields_.push_back(std::make_unique<TextField>(app_, root, 70, y, kScreenW - 78, hints[i], i == 2));
  }
  fields_[0]->set_value(acct.server);
  fields_[1]->set_value(acct.username);
  status_ = make_label(root, app_.fonts().small, color::kDim, "");
  lv_obj_set_width(status_, kScreenW - 16);
  lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_pos(status_, 8, kHeaderH + 96);
  make_footer(app_, root, "Tab Next field|Enter Sign in|Esc Back");
  focus(acct.server.empty() ? 0 : (acct.username.empty() ? 1 : 2));
}

void AbsLoginScreen::focus(int index) {
  focus_ = (index + 3) % 3;
  for (int i = 0; i < 3; ++i) fields_[i]->set_focus(i == focus_);
}

void AbsLoginScreen::tick() {
  header_->tick();
  for (auto& f : fields_) f->tick();
}

void AbsLoginScreen::submit() {
  if (busy_) return;
  const std::string server = trim(fields_[0]->value());
  const std::string user = trim(fields_[1]->value());
  const std::string secret = fields_[2]->value();
  if (server.empty()) {
    focus(0);
    lv_label_set_text(status_, "Type the address of your Audiobookshelf server.");
    return;
  }
  if (secret.empty()) {
    focus(2);
    lv_label_set_text(status_, user.empty() ? "Type an API key, or a user name and password."
                                            : "Type your password.");
    return;
  }
  busy_ = true;
  lv_obj_set_style_text_color(status_, rgb(color::kDim), 0);
  lv_label_set_text(status_, "Signing in...");
  Http* http = &app_.http();
  async([this, http, server, user, secret]() -> std::function<void()> {
    auto client = std::make_shared<AbsClient>(*http, AbsAccount{});
    const bool ok = user.empty() ? client->login_api_key(server, secret) : client->login(server, user, secret);
    return [this, ok, client] {
      busy_ = false;
      if (!ok) {
        lv_obj_set_style_text_color(status_, rgb(color::kError), 0);
        lv_label_set_text(status_, client->error().c_str());
        return;
      }
      app_.state().abs() = client->account();
      app_.save_state();
      app_.toast("Signed in");
      app_.pop();  // back to the Books tab, which loads the libraries; this screen is gone now
    };
  });
}

bool AbsLoginScreen::key(const ui::KeyEvent& e) {
  if (e.key == ui::Key::Tab || e.key == ui::Key::Down) {
    focus(focus_ + 1);
    return true;
  }
  if (e.key == ui::Key::Up) {
    focus(focus_ - 1);
    return true;
  }
  if (e.key == ui::Key::Enter) {
    if (focus_ < 2 && fields_[2]->value().empty()) {
      focus(focus_ + 1);
    } else {
      submit();
    }
    return true;
  }
  if (fields_[focus_]->key(e)) return true;
  return e.key == ui::Key::Backspace;  // Backspace in an empty field does not leave the screen
}

// --- Audiobookshelf home (Books tab) ---

void AbsHomeScreen::build(lv_obj_t* root) {
  header_ = Header::tabs(app_, root, kTabBooks);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH, color::kAccent2);
  footer_ = make_footer(app_, root, "");
  load();
}

void AbsHomeScreen::load() {
  entries_.clear();
  if (!app_.state().abs().signed_in()) {
    Row r{"Connect Audiobookshelf", "Sign in to your own server"};
    r.icon = LV_SYMBOL_DIRECTORY;
    list_->set_rows({section_row("YOUR AUDIOBOOKS"), r}, 1);
    entries_ = {Entry{Entry::Kind::None, {}, {}}, Entry{Entry::Kind::SignIn, {}, {}}};
    set_footer(app_, footer_, "Enter Sign in|Z/C Tabs|Esc Back");
    return;
  }
  set_footer(app_, footer_, "Enter Open|Z/C Tabs|Esc Back");
  if (list_->size() == 0) list_->set_message("Loading your libraries...");
  struct Result {
    bool ok = false;
    std::string error;
    std::vector<AbsItem> progress;
    std::vector<AbsLibrary> libraries;
  };
  abs([this](AbsClient& c) -> std::function<void()> {
    auto r = std::make_shared<Result>();
    r->ok = c.libraries(r->libraries);
    if (r->ok) {
      c.items_in_progress(r->progress);
    } else {
      r->error = c.error();
    }
    return [this, r] {
      if (!r->ok) {
        list_->set_message(r->error + "\n\nCheck the server, or sign out in Settings.");
        return;
      }
      entries_.clear();
      std::vector<Row> rows;
      auto add = [&](Row row, Entry e) {
        rows.push_back(std::move(row));
        entries_.push_back(std::move(e));
      };
      for (const auto& it : r->progress) {
        if (rows.size() >= 6) break;
        if (rows.empty()) add(section_row("CONTINUE"), Entry{Entry::Kind::None, {}, {}});
        add(item_row(it), Entry{Entry::Kind::Item, it, {}});
      }
      add(section_row("LIBRARIES"), Entry{Entry::Kind::None, {}, {}});
      for (const auto& lib : r->libraries) {
        Row row{lib.name, lib.media_type == "podcast" ? "Podcast library" : "Audiobook library"};
        row.icon = lib.media_type == "podcast" ? LV_SYMBOL_AUDIO : LV_SYMBOL_DIRECTORY;
        row.right = LV_SYMBOL_RIGHT;
        add(row, Entry{Entry::Kind::Library, {}, lib});
      }
      std::string host = app_.state().abs().server;
      if (auto p = host.find("://"); p != std::string::npos) host = host.substr(p + 3);
      add(section_row("ACCOUNT"), Entry{Entry::Kind::None, {}, {}});
      Row out{"Sign out", host};
      out.icon = LV_SYMBOL_CLOSE;
      add(out, Entry{Entry::Kind::SignOut, {}, {}});
      list_->set_rows(rows, std::max(0, list_->selected()));
    };
  });
}

bool AbsHomeScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
  if (e.key != ui::Key::Enter) return false;
  const int i = list_->selected();
  if (i < 0 || i >= static_cast<int>(entries_.size())) return true;
  const Entry& en = entries_[i];
  switch (en.kind) {
    case Entry::Kind::None: break;
    case Entry::Kind::SignIn: app_.push(std::make_unique<AbsLoginScreen>(app_)); break;
    case Entry::Kind::Item: app_.push(std::make_unique<AbsItemScreen>(app_, en.item)); break;
    case Entry::Kind::Library: app_.push(std::make_unique<AbsLibraryScreen>(app_, en.library)); break;
    case Entry::Kind::SignOut:
      app_.abs_async([](AbsClient& c) -> std::function<void()> {
        c.logout();
        return nullptr;
      });
      app_.state().abs() = AbsAccount{};
      app_.save_state();
      app_.toast("Signed out");
      list_->set_rows({});
      load();
      break;
  }
  return true;
}

}  // namespace podshelf::app

namespace podshelf::app {

// --- Library ---

void AbsLibraryScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, lib_.name, color::kAccent2);
  field_ = std::make_unique<TextField>(app_, root, 6, kHeaderH + 4, kScreenW - 12, "Search this library");
  const int top = kHeaderH + 30;
  list_ = std::make_unique<ListView>(app_, root, top, kScreenH - top - kFooterH, color::kAccent2);
  make_footer(app_, root, "Enter Open|Tab Search|Esc Back");
  list_->set_message("Loading...");
  load_page();
}

void AbsLibraryScreen::tick() {
  header_->tick();
  field_->tick();
}

void AbsLibraryScreen::load_page() {
  if (busy_) return;
  busy_ = true;
  const std::string id = lib_.id;
  const int page = page_;
  abs([this, id, page](AbsClient& c) -> std::function<void()> {
    auto items = std::make_shared<std::vector<AbsItem>>();
    int total = 0;
    const bool ok = c.library_items(id, page, 50, *items, total);
    const std::string err = c.error();
    return [this, ok, err, items, total] {
      busy_ = false;
      if (!ok) {
        if (items_.empty()) list_->set_message(err);
        else app_.toast(err, true);
        return;
      }
      total_ = total;
      ++page_;
      items_.insert(items_.end(), items->begin(), items->end());
      show();
    };
  });
}

void AbsLibraryScreen::run_search() {
  const std::string q = trim(field_->value());
  if (q.empty()) {  // empty search: back to the whole library
    searching_ = false;
    items_.clear();
    page_ = 0;
    list_->set_message("Loading...");
    load_page();
    return;
  }
  busy_ = true;
  searching_ = true;
  list_->set_message("Searching...");
  const std::string id = lib_.id;
  abs([this, id, q](AbsClient& c) -> std::function<void()> {
    auto items = std::make_shared<std::vector<AbsItem>>();
    const bool ok = c.search(id, q, *items);
    const std::string err = c.error();
    return [this, ok, err, items] {
      busy_ = false;
      if (!ok) {
        list_->set_message(err);
        return;
      }
      items_ = *items;
      field_->set_focus(false);
      show();
    };
  });
}

void AbsLibraryScreen::show() {
  if (items_.empty()) {
    list_->set_message(searching_ ? "Nothing found." : "This library is empty.");
    return;
  }
  std::vector<Row> rows;
  for (const auto& it : items_) rows.push_back(item_row(it));
  if (!searching_ && static_cast<int>(items_.size()) < total_) {
    rows.push_back(Row{"Load more...", std::to_string(total_ - static_cast<int>(items_.size())) + " more"});
  }
  list_->set_rows(rows, std::max(0, list_->selected()));
}

bool AbsLibraryScreen::key(const ui::KeyEvent& e) {
  if (field_->focused()) {
    if (e.key == ui::Key::Enter) {
      run_search();
      return true;
    }
    if (e.key == ui::Key::Esc || e.key == ui::Key::Down || e.key == ui::Key::Tab) {
      field_->set_focus(false);
      return true;
    }
    if (field_->key(e)) return true;
    return e.key == ui::Key::Backspace;
  }
  if (e.key == ui::Key::Tab) {
    field_->set_focus(true);
    return true;
  }
  if (list_->key(e)) return true;
  if (e.key != ui::Key::Enter) return false;
  const int i = list_->selected();
  if (i < 0) return true;
  if (i >= static_cast<int>(items_.size())) {
    load_page();
    return true;
  }
  app_.push(std::make_unique<AbsItemScreen>(app_, items_[i]));
  return true;
}

// --- Item (book or podcast) ---

void AbsItemScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, item_.title, color::kAccent2);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH, color::kAccent2);
  make_footer(app_, root, "Enter Play|Esc Back");
  list_->set_message("Loading...");
  load();
}

void AbsItemScreen::load() {
  const std::string id = item_.id;
  abs([this, id](AbsClient& c) -> std::function<void()> {
    auto item = std::make_shared<AbsItem>();
    auto eps = std::make_shared<std::vector<AbsEpisode>>();
    auto chapters = std::make_shared<std::vector<Chapter>>();
    const bool ok = c.item_detail(id, *item, *eps, *chapters);
    const std::string err = c.error();
    return [this, ok, err, item, eps, chapters] {
      if (!ok) {
        if (!loaded_) list_->set_message(err);
        return;
      }
      item_ = *item;
      episodes_ = *eps;
      chapters_ = *chapters;
      loaded_ = true;
      show();
    };
  });
}

void AbsItemScreen::show() {
  entries_.clear();
  std::vector<Row> rows;
  if (item_.media_type == "podcast") {
    for (const auto& ep : episodes_) {
      Row r;
      r.title = ep.title;
      std::string sub = format_date(ep.published);
      if (ep.progress.finished) {
        r.dim = true;
        r.right = LV_SYMBOL_OK;
        r.right_color = color::kOk;
      } else if (ep.progress.current_time > 5 && ep.duration > 0) {
        r.progress = ep.progress.current_time / ep.duration;
        sub += (sub.empty() ? "" : "  ·  ") + format_length(ep.duration - ep.progress.current_time) + " left";
      } else if (ep.duration > 0) {
        sub += (sub.empty() ? "" : "  ·  ") + format_length(ep.duration);
      }
      r.subtitle = sub.empty() ? " " : sub;
      rows.push_back(r);
      entries_.push_back(Entry{Entry::Kind::Episode, 0, ep.id, ep.title});
    }
    if (rows.empty()) {
      list_->set_message("No episodes on the server yet.");
      return;
    }
  } else {
    const AbsProgress& p = item_.progress;
    auto add = [&](Row r, Entry e) {
      rows.push_back(std::move(r));
      entries_.push_back(std::move(e));
    };
    if (p.current_time > 5 && !p.finished) {
      Row r{"Resume at " + format_clock(p.current_time), format_length(item_.duration - p.current_time) + " left"};
      r.icon = LV_SYMBOL_PLAY;
      if (item_.duration > 0) r.progress = p.current_time / item_.duration;
      add(r, Entry{Entry::Kind::Resume, -1, "", ""});
      Row start{"Play from the start", ""};
      start.icon = LV_SYMBOL_REFRESH;
      add(start, Entry{Entry::Kind::Start, 0, "", ""});
    } else {
      Row r{"Play", item_.duration > 0 ? format_length(item_.duration) : " "};
      r.icon = LV_SYMBOL_PLAY;
      add(r, Entry{p.finished ? Entry::Kind::Start : Entry::Kind::Resume, p.finished ? 0.0 : -1.0, "", ""});
    }
    std::string who = item_.author;
    if (!item_.narrator.empty()) who += (who.empty() ? "" : ", ") + std::string("read by ") + item_.narrator;
    Row about{"About this book", who.empty() ? " " : who};
    about.icon = LV_SYMBOL_FILE;
    add(about, Entry{Entry::Kind::About, 0, "", ""});
    if (!chapters_.empty()) add(section_row("CHAPTERS"), Entry{Entry::Kind::About, 0, "", ""});
    for (const auto& ch : chapters_) {
      add(Row{ch.title.empty() ? "Chapter" : ch.title, "", format_clock(ch.start)},
          Entry{Entry::Kind::Chapter, ch.start, "", ch.title});
    }
  }
  list_->set_rows(rows, std::max(0, list_->selected()));
}

bool AbsItemScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
  if (e.key != ui::Key::Enter) return false;
  const int i = list_->selected();
  if (i < 0 || i >= static_cast<int>(entries_.size())) return true;
  const Entry en = entries_[i];
  switch (en.kind) {
    case Entry::Kind::Resume: app_.play_abs(item_.id, "", item_.title, item_.author); break;
    case Entry::Kind::Start: app_.play_abs(item_.id, "", item_.title, item_.author, 0); break;
    case Entry::Kind::Chapter: app_.play_abs(item_.id, "", item_.title, item_.author, en.start); break;
    case Entry::Kind::Episode: app_.play_abs(item_.id, en.episode_id, en.title, item_.title); break;
    case Entry::Kind::About: {
      std::string text = item_.title;
      if (!item_.author.empty()) text += "\nby " + item_.author;
      if (!item_.narrator.empty()) text += "\nread by " + item_.narrator;
      if (item_.duration > 0) text += "\n" + format_length(item_.duration);
      text += "\n\n" + item_.description;
      app_.push(std::make_unique<InfoScreen>(app_, item_.title, text));
      break;
    }
  }
  return true;
}

}  // namespace podshelf::app
