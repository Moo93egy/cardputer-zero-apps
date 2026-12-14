// SPDX-License-Identifier: MIT
// All screens: database picker, unlock, group browser, search, entry and field views.
#include "app.h"
#include "edit.h"
#include "files.h"
#include "list_view.h"
#include "totp.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace app {
namespace {

using platform::Key;
using platform::KeyEvent;
namespace color = ui::color;

bool is_char(const KeyEvent& k, char lower) {
    return k.key == Key::Char && (k.ch == lower || k.ch == lower - 'a' + 'A');
}
bool is_back(const KeyEvent& k) { return k.key == Key::Esc || k.key == Key::Left; }
bool is_open(const KeyEvent& k) { return k.key == Key::Enter || k.key == Key::Right; }

int list_step(const KeyEvent& k) {
    switch (k.key) {
        case Key::Up: return -1;
        case Key::Down: return 1;
        case Key::PageUp: return -5;
        case Key::PageDown: return 5;
        case Key::Home: return -100000;
        case Key::End: return 100000;
        default: return 0;
    }
}

std::string format_date(std::time_t t) {
    if (t <= 0) return "-";
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

std::string first_line(const std::string& s) {
    const auto nl = s.find_first_of("\r\n");
    return nl == std::string::npos ? s : s.substr(0, nl) + " …";
}

long long mem_available_kib() {
    std::ifstream in("/proc/meminfo");
    std::string key;
    long long value = 0;
    std::string unit;
    while (in >> key >> value >> unit)
        if (key == "MemAvailable:") return value;
    return -1;
}

void empty_note(lv_obj_t* parent, const std::string& text) {
    lv_obj_t* l = ui::make_label(parent, ui::fonts().body, color::dim(), text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, 296);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
}

// ---------------------------------------------------------------------------------------
class PickerScreen : public Screen {
public:
    PickerScreen(App& app, bool key_files, std::function<void(const std::string&)> on_pick)
        : Screen(app), key_files_(key_files), on_pick_(std::move(on_pick)) {
        frame_ = ui::make_frame(key_files ? "Choose key file" : "Open database",
                                key_files ? "Enter choose   R rescan   Esc back"
                                          : "Enter open   N new database   R rescan   Esc exit");
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH);
        scan();
    }

    void on_key(const KeyEvent& k) override {
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (is_open(k)) {
            choose();
        } else if (!key_files_ && is_char(k, 'n')) {
            app_.push(make_new_password(app_, true));
        } else if (is_char(k, 'r')) {
            scan();
            ui::toast("Found " + std::to_string(files_.size()) + (key_files_ ? " key files" : " databases"),
                      color::accent(), 1200);
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            if (key_files_) {
                app_.pop();
            } else if (lv_tick_elaps(esc_at_) < 2000) {
                app_.quit();
            } else {
                esc_at_ = lv_tick_get();
                ui::toast("Press Esc again to exit", color::warn(), 2000);
            }
        }
    }

private:
    void scan() {
        std::vector<std::string> roots;
        if (key_files_ && !app_.vault().path().empty())
            roots.push_back(std::filesystem::path(app_.vault().path()).parent_path().string());
        if (key_files_ && !app_.config().last_database.empty())
            roots.push_back(std::filesystem::path(app_.config().last_database).parent_path().string());
        for (const auto& r : search_roots(app_.config().extra_dirs)) roots.push_back(r);
        files_ = find_files(roots, key_files_ ? std::vector<std::string>{".key", ".keyx"}
                                              : std::vector<std::string>{".kdbx"});
        if (note_) {
            lv_obj_delete(note_);
            note_ = nullptr;
        }
        std::vector<ui::Row> rows;
        if (key_files_) rows.push_back({LV_SYMBOL_CLOSE, "No key file", "", color::dim()});
        for (const auto& f : files_) {
            ui::Row r;
            r.icon = key_files_ ? LV_SYMBOL_SETTINGS : LV_SYMBOL_FILE;
            r.text = file_name(f.path);
            r.detail = std::filesystem::path(f.display).parent_path().string();
            rows.push_back(r);
        }
        list_->set_rows(rows);
        if (rows.empty()) {
            note_ = lv_obj_create(frame_.body);
            lv_obj_remove_style_all(note_);
            lv_obj_set_size(note_, 320, ui::kBodyH);
            empty_note(note_, "No .kdbx database found.\nPress N to create a new one, or copy yours to "
                              "~/keepass, a USB stick or the SD card's boot partition and press R.");
        }
    }

    void choose() {
        if (key_files_) {
            const int i = list_->selected();
            const std::string path = i <= 0 ? "" : files_[static_cast<std::size_t>(i - 1)].path;
            if (on_pick_) on_pick_(path);
            app_.pop();
            return;
        }
        if (files_.empty()) return;
        const std::string& path = files_[static_cast<std::size_t>(list_->selected())].path;
        const std::string key = path == app_.config().last_database ? app_.config().last_key_file : "";
        app_.open_database_screen(path, key);
    }

    bool key_files_;
    std::function<void(const std::string&)> on_pick_;
    std::unique_ptr<ui::ListView> list_;
    std::vector<FoundFile> files_;
    lv_obj_t* note_ = nullptr;
    uint32_t esc_at_ = 0;
};

// ---------------------------------------------------------------------------------------
class UnlockScreen : public Screen {
public:
    UnlockScreen(App& app, std::string db_path, std::string key_file)
        : Screen(app), path_(std::move(db_path)), key_file_(std::move(key_file)) {
        password_.reserve(1024);  // no reallocation, so no stray copies of the password
        frame_ = ui::make_frame("KeeZero", "Enter unlock   Tab show   \xE2\x86\x93 key file   Esc databases");
        const ui::Fonts& f = ui::fonts();
        lv_obj_t* b = frame_.body;

        lv_obj_t* name = ui::make_label(b, f.bold, color::text(), file_name(path_));
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(name, 300);
        lv_obj_set_pos(name, 10, 5);
        info_ = ui::make_label(b, f.small, color::dim(), describe_file());
        lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(info_, 300);
        lv_obj_set_pos(info_, 10, 23);

        pw_box_ = box(b, 10, 42, 300, 28);
        pw_label_ = ui::make_label(pw_box_, f.mono, color::text());
        lv_label_set_long_mode(pw_label_, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_width(pw_label_, 288);
        lv_obj_align(pw_label_, LV_ALIGN_LEFT_MID, 6, 0);

        key_box_ = box(b, 10, 76, 300, 22);
        key_label_ = ui::make_label(key_box_, f.small, color::dim());
        lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(key_label_, 288);
        lv_obj_align(key_label_, LV_ALIGN_LEFT_MID, 6, 0);

        spinner_ = lv_spinner_create(b);
        lv_obj_set_size(spinner_, 16, 16);
        lv_obj_set_style_arc_width(spinner_, 3, 0);
        lv_obj_set_style_arc_width(spinner_, 3, LV_PART_INDICATOR);
        lv_obj_set_pos(spinner_, 10, 108);
        lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
        status_ = ui::make_label(b, f.small, color::dim());
        lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(status_, 276);
        lv_obj_set_pos(status_, 10, 108);

        if (key_file_.empty()) guess_key_file();
        redraw();
    }

    ~UnlockScreen() override { kdbx::wipe_string(password_); }

    bool takes_text() const override { return focus_ == 0 && !busy(); }

    void on_key(const KeyEvent& k) override {
        if (busy()) return;
        if (focus_ == 0) {
            if (k.key == Key::Char) {
                if (password_.size() < password_.capacity() - 1) password_.push_back(k.ch);
            } else if (k.key == Key::Backspace) {
                if (!password_.empty()) {
                    password_.back() = 0;
                    password_.pop_back();
                }
            } else if (k.key == Key::Delete) {
                kdbx::wipe_string(password_);
            } else if (k.key == Key::Tab) {
                show_ = !show_;
            } else if (k.key == Key::Enter) {
                submit();
            } else if (k.key == Key::Down) {
                focus_ = 1;
            } else if (k.key == Key::Esc) {
                app_.open_picker();
                return;
            }
        } else {
            if (k.key == Key::Up || k.key == Key::Esc || k.key == Key::Left) {
                focus_ = 0;
            } else if (k.key == Key::Enter || k.key == Key::Right) {
                app_.push(make_picker(app_, true, [this](const std::string& p) {
                    key_file_ = p;
                    focus_ = 0;
                    redraw();
                }));
            } else if (k.key == Key::Backspace || k.key == Key::Delete) {
                key_file_.clear();
            }
        }
        redraw();
    }

    void tick() override {
        Screen::tick();
        if (!busy()) return;
        kdbx::Result r;
        if (app_.vault().poll_finished(r)) {
            lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(status_, 10);
            if (r.ok()) {
                app_.config().last_database = path_;
                app_.config().last_key_file = key_file_;
                app_.config().save();
                const kdbx::Database* db = app_.vault().db();
                ui::toast("Unlocked: " + std::to_string(db->entry_count()) + " entries", color::accent(), 1500);
                app_.reset(make_group(app_, db->root.get()));
            } else {
                std::string msg = r.message;
                if (!msg.empty()) msg[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(msg[0])));
                lv_obj_set_style_text_color(status_, color::danger(), 0);
                lv_label_set_text(status_, msg.c_str());
                focus_ = 0;
                redraw();
            }
            return;
        }
        const unsigned secs = lv_tick_elaps(started_) / 1000;
        lv_label_set_text_fmt(status_, "Unlocking... %us", secs);
    }

private:
    static lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h) {
        lv_obj_t* o = lv_obj_create(parent);
        lv_obj_remove_style_all(o);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(o, x, y);
        lv_obj_set_size(o, w, h);
        lv_obj_set_style_radius(o, 4, 0);
        lv_obj_set_style_border_width(o, 1, 0);
        lv_obj_set_style_bg_color(o, color::header(), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        return o;
    }

    bool busy() const { return app_.vault().state() == Vault::State::Unlocking; }

    std::string describe_file() {
        kdbx::Bytes head;
        std::string out = std::filesystem::path(shorten_path(path_)).parent_path().string();
        if (!read_file(path_, head)) return out + "  (cannot read file)";
        kdbx::HeaderInfo info;
        kdbx::Result r = kdbx::read_header_info(head, info);
        kdbx::wipe_vector(head);
        if (!r.ok() && r.status != kdbx::Status::UnsupportedKdf) {
            header_error_ = r.message;
            return out + "  (" + r.message + ")";
        }
        char buf[96];
        if (info.kdf == "AES-KDF")
            std::snprintf(buf, sizeof(buf), "  KDBX %u.%u  AES-KDF", info.version_major, info.version_minor);
        else
            std::snprintf(buf, sizeof(buf), "  KDBX %u.%u  %s %llu MiB", info.version_major, info.version_minor,
                          info.kdf.c_str(), static_cast<unsigned long long>(info.kdf_memory_kib / 1024));
        const long long avail = mem_available_kib();
        if (avail > 0 && info.kdf_memory_kib > 0 && static_cast<long long>(info.kdf_memory_kib) > avail - 32 * 1024)
            header_error_ = "This database needs " + std::to_string(info.kdf_memory_kib / 1024) +
                            " MiB for its key derivation; only " + std::to_string(avail / 1024) + " MiB is free.";
        return out + buf;
    }

    void guess_key_file() {
        namespace fs = std::filesystem;
        std::error_code ec;
        for (const char* ext : {".key", ".keyx"}) {
            fs::path p = fs::path(path_).replace_extension(ext);
            if (fs::exists(p, ec)) {
                key_file_ = p.string();
                return;
            }
        }
    }

    void submit() {
        if (!header_error_.empty() && header_error_.find("MiB") == std::string::npos) {
            lv_obj_set_style_text_color(status_, color::danger(), 0);
            lv_label_set_text(status_, header_error_.c_str());
            return;
        }
        started_ = lv_tick_get();
        lv_obj_set_style_text_color(status_, color::dim(), 0);
        lv_label_set_text(status_, "Unlocking...");
        lv_obj_set_x(status_, 32);
        lv_obj_remove_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
        // start_unlock takes the password and wipes our copy.
        app_.vault().start_unlock(path_, password_, key_file_);
        show_ = false;
    }

    void redraw() {
        // Only bullets reach LVGL unless the user asks to see the password.
        std::string shown;
        if (show_) shown = password_;
        else for (std::size_t i = 0; i < password_.size(); ++i) shown += "\xE2\x80\xA2";
        if (focus_ == 0 && !busy()) shown += "_";
        if (password_.empty() && focus_ != 0) shown = "Password";
        lv_label_set_text(pw_label_, shown.c_str());
        kdbx::wipe_string(shown);
        lv_obj_set_style_border_color(pw_box_, focus_ == 0 ? color::accent() : color::selected(), 0);
        lv_obj_set_style_border_color(key_box_, focus_ == 1 ? color::accent() : color::selected(), 0);
        const std::string key = key_file_.empty() ? "Key file: none (\xE2\x86\x93 Enter to choose)"
                                                  : "Key file: " + shorten_path(key_file_);
        lv_label_set_text(key_label_, key.c_str());
        lv_obj_set_style_text_color(key_label_, key_file_.empty() ? color::dim() : color::text(), 0);
        if (!busy() && !header_error_.empty() && std::string(lv_label_get_text(status_)).empty()) {
            lv_obj_set_style_text_color(status_, color::warn(), 0);
            lv_label_set_text(status_, header_error_.c_str());
        }
    }

    std::string path_;
    std::string key_file_;
    std::string password_;
    std::string header_error_;
    bool show_ = false;
    int focus_ = 0;
    uint32_t started_ = 0;
    lv_obj_t *info_, *pw_box_, *pw_label_, *key_box_, *key_label_, *spinner_, *status_;
};

// ---------------------------------------------------------------------------------------
class GroupScreen : public Screen {
public:
    GroupScreen(App& app, const kdbx::Group* group) : Screen(app), uuid_(group->uuid), is_root_(group->parent == nullptr) {
        frame_ = ui::make_frame("", "");
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH);
        build(group, 0);
    }

    bool shows_secrets() const override { return true; }

    bool refresh() override {
        const kdbx::Database* db = app_.vault().db();
        const kdbx::Group* g = db ? kdbx::find_group(*db, uuid_) : nullptr;
        if (!g) return false;
        build(g, list_->selected());
        return true;
    }

    void on_key(const KeyEvent& k) override {
        const kdbx::Database* db = app_.vault().db();
        const kdbx::Group* group = db ? kdbx::find_group(*db, uuid_) : nullptr;
        if (!group) return;
        const int i = list_->selected();
        const bool on_group = i >= 0 && i < static_cast<int>(groups_.size());
        const bool on_entry = i >= static_cast<int>(groups_.size()) && i < list_->size();
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (is_open(k)) {
            if (on_group) {
                if (const kdbx::Group* g = kdbx::find_group(*db, groups_[static_cast<std::size_t>(i)])) app_.push(make_group(app_, g));
            } else if (on_entry) {
                if (const kdbx::Entry* e = db->find_entry(entries_[static_cast<std::size_t>(i) - groups_.size()]))
                    app_.push(make_entry(app_, e));
            }
        } else if (is_back(k)) {
            if (!is_root_) app_.pop();
            else app_.lock_now("Locked");
        } else if (is_char(k, 's') || (k.key == Key::Char && (k.ch == '/' || k.ch == ' '))) {
            app_.push(make_search(app_));
        } else if (is_char(k, 'n')) {
            if (in_bin_) ui::toast("Entries can't be added to the recycle bin", color::warn());
            else app_.push(make_entry_editor(app_, uuid_, ""));
        } else if (is_char(k, 'g')) {
            if (in_bin_) {
                ui::toast("Groups can't be added to the recycle bin", color::warn());
                return;
            }
            const std::string parent = uuid_;
            std::string empty;
            app_.push(make_text_input(app_, "New group in " + group->name, empty, false, false, [this, parent](std::string& name) {
                if (name.empty()) return;
                app_.edit([&](kdbx::Database& d) { return kdbx::add_group(d, parent, name); }, "Group added");
            }));
        } else if (is_char(k, 'e')) {
            if (on_entry) {
                app_.push(make_entry_editor(app_, uuid_, entries_[static_cast<std::size_t>(i) - groups_.size()]));
            } else {
                const std::string target = on_group ? groups_[static_cast<std::size_t>(i)] : uuid_;
                const kdbx::Group* g = kdbx::find_group(*db, target);
                if (!g) return;
                std::string name = g->name;
                app_.push(make_text_input(app_, "Rename group", name, false, false, [this, target](std::string& n) {
                    if (n.empty()) return;
                    app_.edit([&](kdbx::Database& d) { return kdbx::rename_group(d, target, n); }, "Renamed");
                }));
            }
        } else if ((is_char(k, 'd') || k.key == Key::Delete) && (on_group || on_entry)) {
            ask_delete(*db, on_group, on_group ? groups_[static_cast<std::size_t>(i)]
                                               : entries_[static_cast<std::size_t>(i) - groups_.size()]);
        } else if (is_char(k, 'm')) {
            app_.push(make_menu(app_));
        }
    }

private:
    void ask_delete(const kdbx::Database& db, bool is_group, const std::string& id) {
        std::string name;
        bool forever = in_bin_;
        if (is_group) {
            const kdbx::Group* g = kdbx::find_group(db, id);
            if (!g) return;
            name = g->name;
            forever = forever || g->is_recycle_bin;
            if (forever) {
                std::size_t n = 0;
                std::function<void(const kdbx::Group&)> count = [&](const kdbx::Group& x) {
                    n += x.entries.size();
                    for (const auto& sub : x.groups) count(*sub);
                };
                count(*g);
                name += " and its " + std::to_string(n) + " entries";
            }
        } else {
            const kdbx::Entry* e = db.find_entry(id);
            if (!e) return;
            name = e->title.empty() ? "(no title)" : e->title;
        }
        const std::string msg = forever ? "Delete " + name + " for good? This cannot be undone."
                                        : "Move " + name + " to the recycle bin?";
        app_.push(make_confirm(app_, forever ? "Delete for good" : "Delete", msg, forever ? "Delete" : "Move to bin",
                               [this, is_group, id] {
                                   app_.edit([&](kdbx::Database& d) {
                                       return is_group ? kdbx::delete_group(d, id) : kdbx::delete_entry(d, id);
                                   }, "Deleted");
                               }));
    }

    void build(const kdbx::Group* group, int selected) {
        const kdbx::Database* db = app_.vault().db();
        in_bin_ = kdbx::in_recycle_bin(group);
        lv_label_set_text(frame_.title, (is_root_ && db && !db->name.empty() ? db->name : group->name).c_str());
        lv_label_set_text(frame_.footer, in_bin_ ? "Enter open   D delete for good   E edit   Esc back"
                                                 : "N new  G group  E edit  D del  S find  M menu");
        groups_.clear();
        entries_.clear();
        std::vector<ui::Row> rows;
        const kdbx::Group* bin = nullptr;
        std::vector<const kdbx::Group*> gs;
        for (const auto& g : group->groups) {
            if (g->is_recycle_bin) {
                bin = g.get();
                continue;
            }
            gs.push_back(g.get());
        }
        if (bin) gs.push_back(bin);
        for (const kdbx::Group* g : gs) {
            ui::Row r;
            r.icon = g->is_recycle_bin ? LV_SYMBOL_TRASH : LV_SYMBOL_DIRECTORY;
            r.icon_color = g->is_recycle_bin ? color::dim() : color::warn();
            r.text = g->name;
            r.detail = std::to_string(g->entries.size() + g->groups.size());
            rows.push_back(r);
            groups_.push_back(g->uuid);
        }
        const std::time_t now = std::time(nullptr);
        for (const auto& e : group->entries) {
            ui::Row r;
            r.icon = LV_SYMBOL_EYE_CLOSE;
            r.text = e->title.empty() ? "(no title)" : e->title;
            r.detail = db ? db->resolve(e->username) : e->username;
            if (e->expired(now)) {
                r.text_color = color::dim();
                r.icon_color = color::danger();
            }
            rows.push_back(r);
            entries_.push_back(e->uuid);
        }
        list_->set_rows(rows, selected);
        if (note_) {
            lv_obj_delete(note_);
            note_ = nullptr;
        }
        if (rows.empty()) {
            note_ = lv_obj_create(frame_.body);
            lv_obj_remove_style_all(note_);
            lv_obj_set_size(note_, 320, ui::kBodyH);
            empty_note(note_, in_bin_ ? "The recycle bin is empty." : "This group is empty.\nPress N to add an entry, G for a group.");
        }
    }

    std::string uuid_;
    bool is_root_;
    bool in_bin_ = false;
    std::unique_ptr<ui::ListView> list_;
    std::vector<std::string> groups_;
    std::vector<std::string> entries_;
    lv_obj_t* note_ = nullptr;
};

// ---------------------------------------------------------------------------------------
class SearchScreen : public Screen {
public:
    explicit SearchScreen(App& app) : Screen(app) {
        frame_ = ui::make_frame("Search", "Type to filter   \xE2\x86\x91\xE2\x86\x93 select   Enter open   Esc back");
        lv_obj_t* box = lv_obj_create(frame_.body);
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, 320, 22);
        lv_obj_set_style_bg_color(box, color::header(), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_side(box, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, color::accent(), 0);
        lv_obj_t* icon = ui::make_label(box, ui::fonts().icons, color::accent(), LV_SYMBOL_RIGHT);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 6, 0);
        query_label_ = ui::make_label(box, ui::fonts().body, color::text(), "_");
        lv_obj_align(query_label_, LV_ALIGN_LEFT_MID, 24, 0);
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH - 23);
        lv_obj_set_pos(list_->obj(), 0, 23);
        note_ = ui::make_label(frame_.body, ui::fonts().body, color::dim(), "");
        lv_label_set_long_mode(note_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(note_, 296);
        lv_obj_set_style_text_align(note_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(note_, LV_ALIGN_CENTER, 0, 12);
        update();
    }

    ~SearchScreen() override { kdbx::wipe_string(query_); }
    bool takes_text() const override { return true; }
    bool shows_secrets() const override { return true; }
    bool refresh() override {
        const int sel = list_->selected();
        update();
        list_->select(sel);
        return true;
    }

    void on_key(const KeyEvent& k) override {
        if (k.key == Key::Char) {
            if (query_.size() < 64) query_.push_back(k.ch);
            update();
        } else if (k.key == Key::Backspace) {
            if (!query_.empty()) query_.pop_back();
            update();
        } else if (k.key == Key::Delete) {
            query_.clear();
            update();
        } else if (const int step = list_step(k)) {
            list_->move(step);
        } else if (k.key == Key::Enter || k.key == Key::Right) {
            if (list_->selected() >= 0) app_.push(make_entry(app_, results_[static_cast<std::size_t>(list_->selected())]));
        } else if (k.key == Key::Esc) {
            app_.pop();
        }
    }

private:
    void update() {
        lv_label_set_text(query_label_, (query_ + "_").c_str());
        results_ = app_.vault().search(query_);
        const kdbx::Database* db = app_.vault().db();
        std::vector<ui::Row> rows;
        for (const kdbx::Entry* e : results_) {
            ui::Row r;
            r.icon = LV_SYMBOL_EYE_CLOSE;
            r.text = e->title.empty() ? "(no title)" : e->title;
            r.detail = e->parent && e->parent->parent ? e->parent->name : (db ? db->resolve(e->username) : e->username);
            rows.push_back(r);
        }
        list_->set_rows(rows);
        if (query_.empty()) lv_label_set_text(note_, "Search titles, user names, URLs, notes and tags.");
        else if (results_.empty()) lv_label_set_text(note_, "No matches.");
        else lv_label_set_text(note_, "");
    }

    std::string query_;
    lv_obj_t* query_label_;
    lv_obj_t* note_;
    std::unique_ptr<ui::ListView> list_;
    std::vector<const kdbx::Entry*> results_;
};

// ---------------------------------------------------------------------------------------
std::string format_code(const std::string& code) {
    if (code.size() == 6) return code.substr(0, 3) + " " + code.substr(3);
    if (code.size() == 8) return code.substr(0, 4) + " " + code.substr(4);
    return code;
}

bool is_internal_field(const std::string& key) {
    return key == "otp" || key == "TOTP Seed" || key == "TOTP Settings" || key.rfind("TimeOtp-", 0) == 0 ||
           key.rfind("KPEX_", 0) == 0 || key.rfind("KP2A_", 0) == 0;
}

struct Field {
    enum class Kind { Text, Secret, Totp } kind = Kind::Text;
    std::string label;
    std::string value;
};

class FieldScreen : public Screen {
public:
    FieldScreen(App& app, const kdbx::Entry* entry, Field field)
        : Screen(app), uuid_(entry->uuid), field_(std::move(field)) {
        const ui::Fonts& f = ui::fonts();
        std::string hints = "\xE2\x86\x91\xE2\x86\x93 scroll   Esc back";
        if (field_.kind == Field::Kind::Secret)
            hints = std::to_string(field_.value.size()) + " characters   " + hints;
        frame_ = ui::make_frame(entry->title + " \xC2\xB7 " + field_.label, hints);
        if (field_.kind == Field::Kind::Totp) {
            kdbx::totp::from_entry(*entry, totp_);
            code_ = ui::make_label(frame_.body, f.huge, color::text());
            lv_obj_align(code_, LV_ALIGN_CENTER, 0, -18);
            bar_ = lv_bar_create(frame_.body);
            lv_obj_set_size(bar_, 220, 6);
            lv_obj_align(bar_, LV_ALIGN_CENTER, 0, 18);
            lv_bar_set_range(bar_, 0, static_cast<int32_t>(totp_.period));
            lv_obj_set_style_bg_color(bar_, color::header(), 0);
            secs_ = ui::make_label(frame_.body, f.small, color::dim());
            lv_obj_align(secs_, LV_ALIGN_CENTER, 0, 34);
            std::string who = totp_.issuer;
            if (!totp_.account.empty()) who += (who.empty() ? "" : " \xC2\xB7 ") + totp_.account;
            lv_obj_t* l = ui::make_label(frame_.body, f.small, color::dim(), who);
            lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 6);
            update_totp();
            return;
        }
        scroll_ = lv_obj_create(frame_.body);
        lv_obj_remove_style_all(scroll_);
        lv_obj_set_size(scroll_, 320, ui::kBodyH);
        lv_obj_set_style_pad_all(scroll_, 8, 0);
        if (field_.kind == Field::Kind::Secret) {
            // Digits and symbols in their own colours, like KeePassXC, to make typing easier.
            lv_obj_t* spans = lv_spangroup_create(scroll_);
            lv_obj_set_width(spans, 304);
            lv_obj_set_style_text_font(spans, f.mono_big, 0);
            std::size_t i = 0;
            while (i < field_.value.size()) {
                const int cls = char_class(field_.value[i]);
                std::size_t j = i;
                while (j < field_.value.size() && char_class(field_.value[j]) == cls) ++j;
                lv_span_t* s = lv_spangroup_add_span(spans);
                std::string part = field_.value.substr(i, j - i);
                lv_span_set_text(s, part.c_str());
                kdbx::wipe_string(part);
                lv_style_set_text_color(lv_span_get_style(s),
                                        cls == 1 ? color::digit() : cls == 2 ? color::symbol() : color::text());
                i = j;
            }
            lv_spangroup_refresh(spans);
        } else {
            lv_obj_t* l = ui::make_label(scroll_, f.body, color::text(), field_.value.empty() ? "(empty)" : field_.value);
            lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_width(l, 304);
        }
    }

    ~FieldScreen() override {
        kdbx::wipe_string(field_.value);
        kdbx::wipe_vector(totp_.secret);
    }
    bool shows_secrets() const override { return true; }
    bool refresh() override {
        const kdbx::Database* db = app_.vault().db();
        return db && db->find_entry(uuid_);  // the shown value may be old; close only if the entry is gone
    }

    void on_key(const KeyEvent& k) override {
        if (is_back(k)) {
            app_.pop();
        } else if (scroll_ && (k.key == Key::Up || k.key == Key::Down || k.key == Key::PageUp || k.key == Key::PageDown)) {
            const int step = (k.key == Key::Up ? -24 : k.key == Key::Down ? 24 : k.key == Key::PageUp ? -100 : 100);
            lv_obj_scroll_by_bounded(scroll_, 0, -step, LV_ANIM_OFF);
        }
    }

    void tick() override {
        Screen::tick();
        if (code_) update_totp();
    }

private:
    static int char_class(char c) {
        if (c >= '0' && c <= '9') return 1;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return 0;
        return 2;
    }

    void update_totp() {
        const std::time_t now = std::time(nullptr);
        std::string code = format_code(kdbx::totp::code(totp_, now));
        const unsigned left = kdbx::totp::remaining(totp_, now);
        lv_label_set_text(code_, code.empty() ? "invalid" : code.c_str());
        kdbx::wipe_string(code);
        lv_obj_set_style_text_color(code_, left <= 5 ? color::warn() : color::text(), 0);
        lv_bar_set_value(bar_, static_cast<int32_t>(left), LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar_, left <= 5 ? color::warn() : color::accent(), LV_PART_INDICATOR);
        lv_label_set_text_fmt(secs_, "%us left", left);
    }

    std::string uuid_;
    Field field_;
    kdbx::totp::Settings totp_;
    lv_obj_t* scroll_ = nullptr;
    lv_obj_t* code_ = nullptr;
    lv_obj_t* bar_ = nullptr;
    lv_obj_t* secs_ = nullptr;
};

class EntryScreen : public Screen {
public:
    EntryScreen(App& app, const kdbx::Entry* e) : Screen(app), uuid_(e->uuid) {
        frame_ = ui::make_frame("", "Enter show  Space reveal  E edit  M move  D del");
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH);
        load(e);
        build();
    }

    bool refresh() override {
        const kdbx::Database* db = app_.vault().db();
        const kdbx::Entry* e = db ? db->find_entry(uuid_) : nullptr;
        if (!e) return false;
        const int sel = list_->selected();
        load(e);
        build();
        list_->select(sel);
        return true;
    }

private:
    void load(const kdbx::Entry* e) {
        for (auto& f : fields_) kdbx::wipe_string(f.value);
        fields_.clear();
        kdbx::wipe_vector(totp_.secret);
        totp_ = {};
        totp_row_ = -1;
        lv_label_set_text(frame_.title, (e->title.empty() ? "(no title)" : e->title).c_str());
        expired_ = e->expired(std::time(nullptr));
        in_bin_ = kdbx::in_recycle_bin(e->parent);
        const kdbx::Database* db = app_.vault().db();
        auto res = [&](const std::string& v) { return db ? db->resolve(v) : v; };
        add(Field::Kind::Text, "User", res(e->username));
        add(Field::Kind::Secret, "Password", res(e->password));
        if (kdbx::totp::from_entry(*e, totp_)) {
            totp_row_ = static_cast<int>(fields_.size());
            add(Field::Kind::Totp, "TOTP", "");
        }
        if (!e->url.empty()) add(Field::Kind::Text, "URL", res(e->url));
        if (!e->notes.empty()) add(Field::Kind::Text, "Notes", e->notes);
        for (const auto& f : e->custom)
            if (!is_internal_field(f.key)) add(f.is_protected ? Field::Kind::Secret : Field::Kind::Text, f.key, res(f.value));
        if (!e->tags.empty()) {
            std::string t;
            for (const auto& tag : e->tags) t += (t.empty() ? "" : ", ") + tag;
            add(Field::Kind::Text, "Tags", t);
        }
        if (!e->attachments.empty()) {
            std::string a;
            for (const auto& n : e->attachments) a += (a.empty() ? "" : ", ") + n;
            add(Field::Kind::Text, "Files", a);
        }
        if (e->expires) add(Field::Kind::Text, "Expires", format_date(e->expiry));
        add(Field::Kind::Text, "Modified", format_date(e->modified));
    }

public:
    ~EntryScreen() override {
        for (auto& f : fields_) kdbx::wipe_string(f.value);
        kdbx::wipe_vector(totp_.secret);
    }
    bool shows_secrets() const override { return true; }

    void on_key(const KeyEvent& k) override {
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (is_open(k)) {
            open(list_->selected());
        } else if (is_back(k)) {
            app_.pop();
        } else if (k.key == Key::Char && k.ch == ' ') {
            reveal_ = !reveal_;
            const int sel = list_->selected();
            build();
            list_->select(sel);
        } else if (is_char(k, 'p')) {
            open(1);
        } else if (is_char(k, 'u')) {
            open(0);
        } else if (is_char(k, 't') && totp_row_ >= 0) {
            open(totp_row_);
        } else if (is_char(k, 'e')) {
            const kdbx::Database* db = app_.vault().db();
            const kdbx::Entry* e = db ? db->find_entry(uuid_) : nullptr;
            if (e && e->parent) app_.push(make_entry_editor(app_, e->parent->uuid, uuid_));
        } else if (is_char(k, 'm')) {
            const std::string id = uuid_;
            app_.push(make_group_picker(app_, "Move to group", [this, id](const std::string& group) {
                app_.edit([&](kdbx::Database& d) { return kdbx::move_entry(d, id, group); }, "Moved");
            }));
        } else if (is_char(k, 'd') || k.key == Key::Delete) {
            const std::string id = uuid_;
            const std::string title = lv_label_get_text(frame_.title);
            app_.push(make_confirm(app_, in_bin_ ? "Delete for good" : "Delete",
                                   in_bin_ ? "Delete " + title + " for good? This cannot be undone."
                                           : "Move " + title + " to the recycle bin?",
                                   in_bin_ ? "Delete" : "Move to bin", [this, id] {
                                       app_.edit([&](kdbx::Database& d) { return kdbx::delete_entry(d, id); }, "Deleted");
                                   }));
        }
    }

    void tick() override {
        Screen::tick();
        if (totp_row_ >= 0) update_totp();
    }

private:
    void add(Field::Kind kind, std::string label, std::string value) {
        fields_.push_back(Field{kind, std::move(label), std::move(value)});
    }

    void build() {
        std::vector<ui::Row> rows;
        for (const auto& f : fields_) {
            ui::Row r;
            r.label_icon = true;
            r.icon = f.label.size() > 9 ? f.label.substr(0, 8) + "\xE2\x80\xA6" : f.label;
            r.icon_color = color::dim();
            if (f.kind == Field::Kind::Secret) {
                r.text = f.value.empty() ? "" : reveal_ ? f.value : "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2";
                r.text_font = ui::fonts().mono;
            } else if (f.kind == Field::Kind::Totp) {
                r.text = " ";
                r.detail = "30s";
                r.text_font = ui::fonts().mono;
            } else {
                r.text = first_line(f.value);
                if (f.label == "Expires" && expired_) {
                    r.text += "  (expired)";
                    r.text_color = color::danger();
                }
            }
            if (r.text.empty()) {
                r.text = "-";
                r.text_color = color::dim();
            }
            rows.push_back(r);
        }
        list_->set_rows(rows);
        if (totp_row_ >= 0) update_totp();
    }

    void update_totp() {
        const std::time_t now = std::time(nullptr);
        std::string code = format_code(kdbx::totp::code(totp_, now));
        const unsigned left = kdbx::totp::remaining(totp_, now);
        list_->set_text(totp_row_, code.empty() ? "invalid" : code, left <= 5 ? color::warn() : color::text());
        kdbx::wipe_string(code);
        list_->set_detail(totp_row_, std::to_string(left) + "s", left <= 5 ? color::warn() : color::dim());
    }

    void open(int index) {
        if (index < 0 || index >= static_cast<int>(fields_.size())) return;
        const kdbx::Database* db = app_.vault().db();
        const kdbx::Entry* e = db ? db->find_entry(uuid_) : nullptr;
        if (e) app_.push(std::make_unique<FieldScreen>(app_, e, fields_[static_cast<std::size_t>(index)]));
    }

    std::string uuid_;
    bool expired_ = false;
    bool in_bin_ = false;
    std::vector<Field> fields_;
    kdbx::totp::Settings totp_;
    int totp_row_ = -1;
    bool reveal_ = false;
    std::unique_ptr<ui::ListView> list_;
};

}  // namespace

std::unique_ptr<Screen> make_picker(App& app, bool key_files, std::function<void(const std::string&)> on_pick) {
    return std::make_unique<PickerScreen>(app, key_files, std::move(on_pick));
}
std::unique_ptr<Screen> make_unlock(App& app, const std::string& db_path, const std::string& key_file) {
    return std::make_unique<UnlockScreen>(app, db_path, key_file);
}
std::unique_ptr<Screen> make_group(App& app, const kdbx::Group* group) {
    return std::make_unique<GroupScreen>(app, group);
}
std::unique_ptr<Screen> make_search(App& app) { return std::make_unique<SearchScreen>(app); }
std::unique_ptr<Screen> make_entry(App& app, const kdbx::Entry* entry) {
    return std::make_unique<EntryScreen>(app, entry);
}

}  // namespace app
