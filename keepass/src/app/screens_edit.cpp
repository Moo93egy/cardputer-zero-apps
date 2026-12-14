// SPDX-License-Identifier: MIT
// Screens for changing the vault: text input, confirmation, entry editor, password generator,
// group picker, the database menu, web console, copying the vault, new/changed master password.
#include "app.h"
#include "crypto.h"
#include "edit.h"
#include "files.h"
#include "generator.h"
#include "list_view.h"
#include "storage.h"
#include "totp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unistd.h>

namespace app {
namespace {

using platform::Key;
using platform::KeyEvent;
namespace color = ui::color;
namespace fs = std::filesystem;

bool is_char(const KeyEvent& k, char lower) {
    return k.key == Key::Char && (k.ch == lower || k.ch == lower - 'a' + 'A');
}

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

const char* kBullets8 = "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2";

lv_obj_t* wrap_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t c, const std::string& text, int w) {
    lv_obj_t* l = ui::make_label(parent, font, c, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w);
    return l;
}

kdbx::gen::Options generator_options(App& app) {
    kdbx::gen::Options o;
    const std::string& c = app.config().gen_classes;
    o.length = app.config().gen_length;
    o.lower = c.find('a') != std::string::npos;
    o.upper = c.find('A') != std::string::npos;
    o.digits = c.find('1') != std::string::npos;
    o.symbols = c.find('#') != std::string::npos;
    o.avoid_lookalikes = c.find('!') != std::string::npos;
    if (!o.lower && !o.upper && !o.digits && !o.symbols) o.lower = o.upper = o.digits = true;
    return o;
}

// ---------------------------------------------------------------------------------------
class TextInputScreen : public Screen {
public:
    TextInputScreen(App& app, const std::string& title, const std::string& value, bool secret, bool multiline,
                    std::function<void(std::string&)> on_done)
        : Screen(app), secret_(secret), multiline_(multiline), on_done_(std::move(on_done)) {
        frame_ = ui::make_frame(title, multiline ? "Tab done   Enter new line   Esc cancel"
                                       : secret  ? "Enter done   Tab show/hide   Esc cancel"
                                                 : "Enter done   Esc cancel   \xE2\x86\x90\xE2\x86\x92 move");
        ta_ = lv_textarea_create(frame_.body);
        lv_obj_set_pos(ta_, 6, 6);
        lv_obj_set_size(ta_, 308, multiline ? ui::kBodyH - 12 : 32);
        lv_textarea_set_one_line(ta_, !multiline);
        lv_textarea_set_max_length(ta_, multiline ? 8192 : 1024);
        lv_obj_set_style_text_font(ta_, secret ? ui::fonts().mono : ui::fonts().body, 0);
        lv_obj_set_style_bg_color(ta_, color::header(), 0);
        lv_obj_set_style_text_color(ta_, color::text(), 0);
        lv_obj_set_style_border_color(ta_, color::accent(), 0);
        lv_obj_set_style_pad_all(ta_, 6, 0);
        lv_textarea_set_password_mode(ta_, secret);
        lv_textarea_set_password_show_time(ta_, 0);
        lv_textarea_set_text(ta_, value.c_str());
        lv_obj_add_state(ta_, LV_STATE_FOCUSED);
        if (!multiline) {
            info_ = ui::make_label(frame_.body, ui::fonts().small, color::dim());
            lv_obj_set_pos(info_, 8, 44);
            update_info();
        }
    }

    ~TextInputScreen() override { lv_textarea_set_text(ta_, ""); }
    bool takes_text() const override { return true; }

    void on_key(const KeyEvent& k) override {
        switch (k.key) {
            case Key::Char: lv_textarea_add_char(ta_, static_cast<uint32_t>(static_cast<unsigned char>(k.ch))); break;
            case Key::Backspace: lv_textarea_delete_char(ta_); break;
            case Key::Delete: lv_textarea_delete_char_forward(ta_); break;
            case Key::Left: lv_textarea_cursor_left(ta_); break;
            case Key::Right: lv_textarea_cursor_right(ta_); break;
            case Key::Up: lv_textarea_cursor_up(ta_); break;
            case Key::Down: lv_textarea_cursor_down(ta_); break;
            case Key::Home: lv_textarea_set_cursor_pos(ta_, 0); break;
            case Key::End: lv_textarea_set_cursor_pos(ta_, LV_TEXTAREA_CURSOR_LAST); break;
            case Key::Esc: app_.pop(); return;
            case Key::Tab:
                if (multiline_) done();
                else if (secret_) lv_textarea_set_password_mode(ta_, !lv_textarea_get_password_mode(ta_));
                return;
            case Key::Enter:
                if (multiline_) lv_textarea_add_char(ta_, '\n');
                else done();
                return;
            default: break;
        }
        update_info();
    }

private:
    void update_info() {
        if (!info_) return;
        const std::size_t n = std::strlen(lv_textarea_get_text(ta_));
        lv_label_set_text_fmt(info_, "%u characters", static_cast<unsigned>(n));
    }

    void done() {
        std::string value = lv_textarea_get_text(ta_);
        if (on_done_) on_done_(value);
        kdbx::wipe_string(value);
        app_.pop();
    }

    bool secret_;
    bool multiline_;
    std::function<void(std::string&)> on_done_;
    lv_obj_t* ta_;
    lv_obj_t* info_ = nullptr;
};

// ---------------------------------------------------------------------------------------
class ConfirmScreen : public Screen {
public:
    ConfirmScreen(App& app, const std::string& title, const std::string& message, const std::string& yes,
                  std::function<void()> on_yes)
        : Screen(app), on_yes_(std::move(on_yes)) {
        frame_ = ui::make_frame(title, "Enter " + yes + "   Esc cancel");
        lv_obj_t* l = wrap_label(frame_.body, ui::fonts().body, color::text(), message, 296);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -10);
        lv_obj_t* b = ui::make_label(frame_.body, ui::fonts().bold, color::danger(), yes);
        lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -10);
    }

    void on_key(const KeyEvent& k) override {
        if (k.key == Key::Enter) {
            auto cb = on_yes_;
            app_.pop();
            if (cb) cb();
        } else if (k.key == Key::Esc || k.key == Key::Left || is_char(k, 'n')) {
            app_.pop();
        }
    }

private:
    std::function<void()> on_yes_;
};

// ---------------------------------------------------------------------------------------
class EntryEditorScreen : public Screen {
public:
    EntryEditorScreen(App& app, std::string group_uuid, std::string entry_uuid)
        : Screen(app), group_(std::move(group_uuid)), uuid_(std::move(entry_uuid)) {
        const kdbx::Database* db = app.vault().db();
        const kdbx::Entry* e = db && !uuid_.empty() ? db->find_entry(uuid_) : nullptr;
        if (e) {
            f_ = kdbx::fields_of(*e);
            kdbx::totp::Settings t;
            if (kdbx::totp::from_entry(*e, t)) otp_ = kdbx::crypto::base32_encode(t.secret.data(), t.secret.size());
            kdbx::wipe_vector(t.secret);
        }
        const kdbx::Group* g = db ? kdbx::find_group(*db, group_) : nullptr;
        frame_ = ui::make_frame(e ? "Edit entry" : "New entry in " + (g ? g->name : std::string("?")),
                                "Enter edit  G generate  Tab show  S save  Esc back");
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH);
        if (!e) f_.password = kdbx::gen::password(generator_options(app));  // new entries start with a strong password
        build(0);
    }

    ~EntryEditorScreen() override { kdbx::wipe_string(otp_); }
    bool shows_secrets() const override { return true; }

    bool refresh() override {
        const kdbx::Database* db = app_.vault().db();
        if (!db) return false;
        if (!uuid_.empty() && !db->find_entry(uuid_)) return false;  // deleted meanwhile
        return kdbx::find_group(*db, group_) != nullptr;
    }

    void on_key(const KeyEvent& k) override {
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (k.key == Key::Enter || k.key == Key::Right) {
            edit(list_->selected());
        } else if (k.key == Key::Tab || (k.key == Key::Char && k.ch == ' ')) {
            reveal_ = !reveal_;
            build(list_->selected());
        } else if (is_char(k, 'g')) {
            app_.push(make_generator(app_, [this](std::string& p) {
                f_.password = p;
                changed_ = true;
                build(Password);
            }));
        } else if (is_char(k, 's')) {
            save();
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            if (!changed_) {
                app_.pop();
                return;
            }
            app_.push(make_confirm(app_, "Discard changes?", "Your changes to this entry have not been saved.",
                                   "Discard", [this] { app_.pop(); }));
        }
    }

private:
    enum Row { Title, User, Password, Url, Notes, Tags, Otp, Save, Count };

    void build(int selected) {
        const char* labels[] = {"Title", "User", "Password", "URL", "Notes", "Tags", "2FA key"};
        const std::string* values[] = {&f_.title, &f_.username, &f_.password, &f_.url, &f_.notes, &f_.tags, &otp_};
        std::vector<ui::Row> rows;
        for (int i = 0; i < Count; ++i) {
            ui::Row r;
            if (i == Save) {
                r.icon = LV_SYMBOL_OK;
                r.text = uuid_.empty() ? "Save new entry" : "Save changes";
                r.text_color = color::accent();
                r.detail = "S";
                rows.push_back(r);
                continue;
            }
            r.label_icon = true;
            r.icon = labels[i];
            r.icon_color = color::dim();
            const std::string& v = *values[i];
            if ((i == Password || i == Otp) && !v.empty()) {
                r.text = reveal_ ? v : kBullets8;
                r.text_font = ui::fonts().mono;
                if (i == Password) r.detail = std::to_string(v.size());
            } else {
                const auto nl = v.find('\n');
                r.text = nl == std::string::npos ? v : v.substr(0, nl) + " \xE2\x80\xA6";
            }
            if (i == Password && v.empty()) r.detail = "G generate";
            if (r.text.empty()) {
                r.text = "-";
                r.text_color = color::dim();
            }
            rows.push_back(r);
        }
        list_->set_rows(rows, selected);
        for (auto& r : rows) kdbx::wipe_string(r.text);
    }

    void edit(int row) {
        if (row == Save) {
            save();
            return;
        }
        if (row < 0 || row >= Save) return;
        const char* titles[] = {"Title", "User name", "Password", "URL", "Notes", "Tags (comma separated)",
                                "2FA secret (base32 or otpauth:// link)"};
        std::string* targets[] = {&f_.title, &f_.username, &f_.password, &f_.url, &f_.notes, &f_.tags, &otp_};
        std::string* target = targets[row];
        const bool secret = row == Password || row == Otp;
        app_.push(make_text_input(app_, titles[row], *target, secret, row == Notes, [this, row, target](std::string& v) {
            if (row == Otp && !v.empty() && kdbx::otp_uri(v, "x", "").empty()) {
                ui::toast("That is not a valid 2FA secret", color::danger(), 3000);
                return;
            }
            if (*target == v) return;
            *target = v;
            if (row == Otp) otp_changed_ = true;
            changed_ = true;
            build(row);
        }));
    }

    void save() {
        if (f_.title.empty() && f_.username.empty()) {
            ui::toast("Give the entry a title", color::warn());
            list_->select(Title);
            return;
        }
        if (!uuid_.empty() && !changed_) {
            app_.pop();
            return;
        }
        if (otp_changed_ || (uuid_.empty() && !otp_.empty())) {
            f_.custom.erase(std::remove_if(f_.custom.begin(), f_.custom.end(),
                                           [](const kdbx::Field& x) { return kdbx::is_totp_field(x.key); }),
                            f_.custom.end());
            if (!otp_.empty()) f_.custom.push_back({"otp", kdbx::otp_uri(otp_, f_.title, f_.username), true});
        }
        const std::string group = group_, id = uuid_;
        const kdbx::EntryFields& f = f_;
        const bool ok = app_.edit([&](kdbx::Database& d) {
            return id.empty() ? kdbx::add_entry(d, group, f) : kdbx::update_entry(d, id, f);
        }, id.empty() ? "Entry added" : "Saved");
        if (ok) app_.pop();
    }

    std::string group_;
    std::string uuid_;
    kdbx::EntryFields f_;
    std::string otp_;
    bool otp_changed_ = false;
    bool changed_ = false;
    bool reveal_ = false;
    std::unique_ptr<ui::ListView> list_;
};

// ---------------------------------------------------------------------------------------
class GeneratorScreen : public Screen {
public:
    GeneratorScreen(App& app, std::function<void(std::string&)> on_use) : Screen(app), on_use_(std::move(on_use)) {
        frame_ = ui::make_frame("Password generator", on_use_ ? "\xE2\x86\x90\xE2\x86\x92 length  1-5 options  Space new  Enter use"
                                                              : "\xE2\x86\x90\xE2\x86\x92 length  1-5 options  Space new  Esc back");
        const ui::Fonts& f = ui::fonts();
        lv_obj_t* box = lv_obj_create(frame_.body);
        lv_obj_remove_style_all(box);
        lv_obj_set_pos(box, 0, 0);
        lv_obj_set_size(box, 320, 80);
        lv_obj_set_style_pad_all(box, 8, 0);
        spans_ = lv_spangroup_create(box);
        lv_obj_set_width(spans_, 304);
        lv_obj_set_style_text_font(spans_, f.mono_big, 0);
        lv_obj_t* opts = lv_obj_create(frame_.body);
        lv_obj_remove_style_all(opts);
        lv_obj_set_pos(opts, 0, 86);
        lv_obj_set_size(opts, 320, 20);
        lv_obj_set_flex_flow(opts, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(opts, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_left(opts, 8, 0);
        lv_obj_set_style_pad_column(opts, 9, 0);
        length_ = ui::make_label(opts, f.bold, color::text());
        const char* names[] = {"1 a-z", "2 A-Z", "3 0-9", "4 #$%", "5 no Il1O0"};
        for (int i = 0; i < 5; ++i) opt_[i] = ui::make_label(opts, f.small, color::dim(), names[i]);
        strength_ = ui::make_label(frame_.body, f.small, color::dim());
        lv_obj_set_pos(strength_, 8, 112);
        o_ = generator_options(app);
        generate();
    }

    ~GeneratorScreen() override { kdbx::wipe_string(pw_); }

    void on_key(const KeyEvent& k) override {
        bool opts_changed = false;
        if (k.key == Key::Left || k.key == Key::Down) {
            o_.length = std::max(o_.length - 1, 4);
            opts_changed = true;
        } else if (k.key == Key::Right || k.key == Key::Up) {
            o_.length = std::min(o_.length + 1, 64);
            opts_changed = true;
        } else if (k.key == Key::Char && k.ch >= '1' && k.ch <= '5') {
            bool* flags[] = {&o_.lower, &o_.upper, &o_.digits, &o_.symbols, &o_.avoid_lookalikes};
            bool& flag = *flags[k.ch - '1'];
            flag = !flag;
            if (!o_.lower && !o_.upper && !o_.digits && !o_.symbols) flag = true;  // keep one class
            opts_changed = true;
        } else if ((k.key == Key::Char && (k.ch == ' ' || k.ch == 'r' || k.ch == 'R')) ||
                   (!on_use_ && k.key == Key::Enter)) {
            generate();
        } else if (k.key == Key::Enter && on_use_) {
            auto cb = on_use_;
            std::string p = pw_;
            app_.pop();
            cb(p);
            kdbx::wipe_string(p);
        } else if (k.key == Key::Esc) {
            app_.pop();
        }
        if (opts_changed) {
            std::string c;
            if (o_.lower) c += 'a';
            if (o_.upper) c += 'A';
            if (o_.digits) c += '1';
            if (o_.symbols) c += '#';
            if (o_.avoid_lookalikes) c += '!';
            app_.config().gen_classes = c;
            app_.config().gen_length = o_.length;
            app_.config().save();
            generate();
        }
    }

private:
    static int char_class(char c) {
        if (c >= '0' && c <= '9') return 1;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return 0;
        return 2;
    }

    void generate() {
        kdbx::wipe_string(pw_);
        pw_ = kdbx::gen::password(o_);
        while (lv_spangroup_get_span_count(spans_) > 0) lv_spangroup_delete_span(spans_, lv_spangroup_get_child(spans_, 0));
        std::size_t i = 0;
        while (i < pw_.size()) {
            const int cls = char_class(pw_[i]);
            std::size_t j = i;
            while (j < pw_.size() && char_class(pw_[j]) == cls) ++j;
            lv_span_t* s = lv_spangroup_add_span(spans_);
            std::string part = pw_.substr(i, j - i);
            lv_span_set_text(s, part.c_str());
            kdbx::wipe_string(part);
            lv_style_set_text_color(lv_span_get_style(s), cls == 1 ? color::digit() : cls == 2 ? color::symbol() : color::text());
            i = j;
        }
        lv_spangroup_refresh(spans_);
        lv_label_set_text_fmt(length_, "%d chars", o_.length);
        const bool on[] = {o_.lower, o_.upper, o_.digits, o_.symbols, o_.avoid_lookalikes};
        for (int k = 0; k < 5; ++k) lv_obj_set_style_text_color(opt_[k], on[k] ? color::accent() : color::dim(), 0);
        const double bits = kdbx::gen::entropy_bits(o_);
        const char* word = bits < 50 ? "weak" : bits < 80 ? "fair" : bits < 110 ? "strong" : "excellent";
        lv_label_set_text_fmt(strength_, "Strength: about %d bits (%s)", static_cast<int>(bits), word);
        lv_obj_set_style_text_color(strength_, bits < 50 ? color::danger() : bits < 80 ? color::warn() : color::accent(), 0);
    }

    std::function<void(std::string&)> on_use_;
    kdbx::gen::Options o_;
    std::string pw_;
    lv_obj_t* spans_;
    lv_obj_t* length_;
    lv_obj_t* opt_[5];
    lv_obj_t* strength_;
};

// ---------------------------------------------------------------------------------------
class GroupPickerScreen : public Screen {
public:
    GroupPickerScreen(App& app, const std::string& title, std::function<void(const std::string&)> on_pick)
        : Screen(app), on_pick_(std::move(on_pick)) {
        frame_ = ui::make_frame(title, "Enter choose   Esc cancel");
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH);
        build();
    }

    bool refresh() override {
        if (!app_.vault().db()) return false;
        build();
        return true;
    }

    void on_key(const KeyEvent& k) override {
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (k.key == Key::Enter || k.key == Key::Right) {
            const int i = list_->selected();
            if (i < 0 || i >= static_cast<int>(ids_.size())) return;
            auto cb = on_pick_;
            const std::string id = ids_[static_cast<std::size_t>(i)];
            app_.pop();
            cb(id);
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            app_.pop();
        }
    }

private:
    void add(const kdbx::Group& g, int depth, std::vector<ui::Row>& rows) {
        if (g.is_recycle_bin) return;
        ui::Row r;
        r.icon = LV_SYMBOL_DIRECTORY;
        r.icon_color = color::warn();
        r.text = std::string(static_cast<std::size_t>(depth) * 3, ' ') + (depth == 0 ? g.name + " (top)" : g.name);
        rows.push_back(r);
        ids_.push_back(g.uuid);
        for (const auto& sub : g.groups) add(*sub, depth + 1, rows);
    }

    void build() {
        ids_.clear();
        std::vector<ui::Row> rows;
        if (const kdbx::Database* db = app_.vault().db()) add(*db->root, 0, rows);
        list_->set_rows(rows, list_->selected() < 0 ? 0 : list_->selected());
    }

    std::function<void(const std::string&)> on_pick_;
    std::unique_ptr<ui::ListView> list_;
    std::vector<std::string> ids_;
};

// ---------------------------------------------------------------------------------------
class MenuScreen : public Screen {
public:
    explicit MenuScreen(App& app) : Screen(app) {
        frame_ = ui::make_frame("Vault menu", "Enter choose   Esc back   L lock");
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH);
        build(0);
    }

    bool refresh() override {
        if (!app_.vault().db()) return false;
        build(list_->selected());
        return true;
    }
    void on_show() override { build(list_->selected()); }

    void tick() override {
        Screen::tick();
        if (app_.web().running() != web_shown_ || app_.web().sessions() != sessions_shown_) build(list_->selected());
    }

    void on_key(const KeyEvent& k) override {
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (k.key == Key::Enter || k.key == Key::Right) {
            const int i = list_->selected();
            if (i >= 0 && i < static_cast<int>(actions_.size())) {
                auto fn = actions_[static_cast<std::size_t>(i)];
                fn();
            }
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            app_.pop();
        }
    }

private:
    void build(int selected) {
        const kdbx::Database* db = app_.vault().db();
        if (!db) return;
        web_shown_ = app_.web().running();
        sessions_shown_ = app_.web().sessions();
        std::vector<ui::Row> rows;
        actions_.clear();
        auto add = [&](const char* icon, const std::string& text, const std::string& detail, std::function<void()> fn,
                       lv_color_t c) {
            ui::Row r;
            r.icon = icon;
            r.icon_color = c;
            r.text = text;
            r.detail = detail;
            rows.push_back(r);
            actions_.push_back(std::move(fn));
        };
        if (app_.vault().dirty())
            add(LV_SYMBOL_SAVE, "Save now (not saved!)", "", [this] {
                std::string note;
                kdbx::Result r = app_.vault().save_now(&note);
                ui::toast(r.ok() ? (note.empty() ? std::string("Saved") : note) : r.message,
                          r.ok() ? color::accent() : color::danger(), 4000);
                build(0);
            }, color::danger());
        add(LV_SYMBOL_WIFI, "Web console (phone / PC)",
            web_shown_ ? (sessions_shown_ ? "on, " + std::to_string(sessions_shown_) + " signed in" : std::string("on")) : "off",
            [this] { app_.push(make_web_screen(app_)); }, web_shown_ ? color::warn() : color::accent());
        add(LV_SYMBOL_REFRESH, "Password generator", "", [this] { app_.push(make_generator(app_)); }, color::accent());
        add(LV_SYMBOL_USB, "Copy vault to USB / SD card", "", [this] { app_.push(make_export(app_)); }, color::accent());
        add(LV_SYMBOL_EDIT, "Change master password", "", [this] { app_.push(make_new_password(app_, false)); },
            color::accent());
        std::size_t in_bin = 0;
        for (const auto& g : db->root->groups)
            if (g->is_recycle_bin) {
                std::function<void(const kdbx::Group&)> count = [&](const kdbx::Group& x) {
                    in_bin += x.entries.size() + x.groups.size();
                    for (const auto& sub : x.groups) count(*sub);
                };
                count(*g);
            }
        if (in_bin)
            add(LV_SYMBOL_TRASH, "Empty recycle bin", std::to_string(in_bin) + " items", [this, in_bin] {
                app_.push(make_confirm(app_, "Empty recycle bin",
                                       "Delete " + std::to_string(in_bin) + " items in the recycle bin for good?", "Empty",
                                       [this] {
                                           app_.edit([](kdbx::Database& d) { return kdbx::empty_recycle_bin(d); },
                                                     "Recycle bin emptied");
                                       }));
            }, color::dim());
        add(LV_SYMBOL_DRIVE, "Backups", std::to_string(count_backups(app_.vault().path())) + " kept", [] {
            ui::toast("Before the first change of each session the old file is copied to " + shorten_path(backup_dir()) +
                          " (newest 10 kept).",
                      color::accent(), 6000);
        }, color::dim());
        add(LV_SYMBOL_FILE, "Database file", file_name(app_.vault().path()), [this] {
            const kdbx::Database* d = app_.vault().db();
            if (!d) return;
            ui::toast(shorten_path(app_.vault().path()) + "\nKDBX " + std::to_string(d->version_major) + "." +
                          std::to_string(d->version_minor) + ", " + d->cipher + ", " + d->kdf + ", " +
                          std::to_string(d->entry_count()) + " entries",
                      color::accent(), 6000);
        }, color::dim());
        add(LV_SYMBOL_CLOSE, "Lock", "L", [this] { app_.lock_now("Locked"); }, color::dim());
        list_->set_rows(rows, selected);
    }

    std::unique_ptr<ui::ListView> list_;
    std::vector<std::function<void()>> actions_;
    bool web_shown_ = false;
    int sessions_shown_ = 0;
};

// ---------------------------------------------------------------------------------------
class WebScreen : public Screen {
public:
    explicit WebScreen(App& app) : Screen(app) {
        frame_ = ui::make_frame("Web console", "");
        build();
    }

    void tick() override {
        Screen::tick();
        if (app_.web().running() != shown_running_ || app_.web().sessions() != shown_sessions_) build();
    }

    void on_key(const KeyEvent& k) override {
        if (k.key == Key::Enter) {
            if (app_.web().running()) {
                app_.web().stop();
                ui::toast("Web console stopped", color::accent());
            } else {
                const std::string err = app_.web().start(app_.config().web_port);
                if (!err.empty()) ui::toast(err, color::danger(), 5000);
            }
            build();
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            app_.pop();
        }
    }

private:
    void build() {
        lv_obj_clean(frame_.body);
        WebConsole& w = app_.web();
        shown_running_ = w.running();
        shown_sessions_ = w.sessions();
        const ui::Fonts& f = ui::fonts();
        if (!w.running()) {
            lv_label_set_text(frame_.footer, "Enter start   Esc back");
            lv_obj_t* l = wrap_label(frame_.body, f.body, color::text(),
                                     "Open this vault in a browser on your phone or PC (same Wi-Fi). "
                                     "View, add and edit entries, and download the .kdbx file.", 300);
            lv_obj_set_pos(l, 10, 6);
            lv_obj_t* w2 = wrap_label(frame_.body, f.small, color::warn(),
                                      "While it runs, anyone on your network who has the access code shown here can "
                                      "read and change your passwords. It stops when the vault locks.", 300);
            lv_obj_set_pos(w2, 10, 78);
            return;
        }
        lv_label_set_text(frame_.footer, "Enter stop   Esc back (keeps running)");
        const auto urls = w.urls();
        const std::string url = urls.empty() ? "" : urls.front();
        if (!url.empty()) {
            lv_obj_t* qr = lv_qrcode_create(frame_.body);
            lv_qrcode_set_size(qr, 112);
            lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
            lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
            lv_qrcode_update(qr, url.data(), static_cast<uint32_t>(url.size()));
            lv_obj_set_pos(qr, 8, 8);
            lv_obj_set_style_border_color(qr, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_border_width(qr, 4, 0);
        }
        const int x = url.empty() ? 10 : 134;
        const int w_text = 320 - x - 4;
        std::string addr;
        for (const auto& u : urls) addr += (addr.empty() ? "" : "\n") + u.substr(8);  // drop https://
        if (addr.empty()) addr = "No network connection";
        lv_obj_t* a = wrap_label(frame_.body, f.body, url.empty() ? color::danger() : color::text(), addr, w_text);
        lv_obj_set_pos(a, x, 4);
        lv_obj_t* cl = ui::make_label(frame_.body, f.small, color::dim(), "Access code");
        lv_obj_set_pos(cl, x, 46);
        lv_obj_t* code = ui::make_label(frame_.body, f.mono_big, color::warn(), w.access_code());
        lv_obj_set_pos(code, x, 60);
        lv_obj_t* fp = wrap_label(frame_.body, f.small, color::dim(), "Cert " + w.fingerprint(), w_text);
        lv_obj_set_pos(fp, x, 88);
        lv_obj_t* s = ui::make_label(frame_.body, f.small, shown_sessions_ ? color::warn() : color::dim(),
                                     shown_sessions_ ? std::to_string(shown_sessions_) + " browser(s) signed in"
                                                     : "Waiting for a browser...");
        lv_obj_set_pos(s, x, 116);
    }

    bool shown_running_ = false;
    int shown_sessions_ = -1;
};

// ---------------------------------------------------------------------------------------
class ExportScreen : public Screen {
public:
    explicit ExportScreen(App& app) : Screen(app) {
        frame_ = ui::make_frame("Copy vault to...", "Enter copy   R rescan   Esc back");
        lv_obj_t* l = wrap_label(frame_.body, ui::fonts().small, color::dim(),
                                 "The copy stays encrypted. Open it in KeePassXC (PC) or KeePassDX / Strongbox (phone) "
                                 "with your master password.", 308);
        lv_obj_set_pos(l, 6, 1);
        list_ = std::make_unique<ui::ListView>(frame_.body, ui::kBodyH - 30);
        lv_obj_set_pos(list_->obj(), 0, 30);
        scan();
    }

    void on_key(const KeyEvent& k) override {
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (k.key == Key::Enter || k.key == Key::Right) {
            const int i = list_->selected();
            if (i < 0 || i >= static_cast<int>(targets_.size())) return;
            std::string err;
            const std::string dest = app_.vault().export_copy(targets_[static_cast<std::size_t>(i)].dir, err);
            if (dest.empty()) {
                ui::toast("Copy failed: " + err, color::danger(), 5000);
            } else {
                ::sync();
                ui::toast("Copied to " + shorten_path(dest), color::accent(), 5000);
            }
        } else if (is_char(k, 'r')) {
            scan();
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            app_.pop();
        }
    }

private:
    void scan() {
        targets_ = export_targets();
        std::vector<ui::Row> rows;
        for (const auto& t : targets_) {
            ui::Row r;
            r.icon = t.label.rfind("USB", 0) == 0 ? LV_SYMBOL_USB : t.label.rfind("SD", 0) == 0 ? LV_SYMBOL_SD_CARD : LV_SYMBOL_DIRECTORY;
            r.text = t.label;
            rows.push_back(r);
        }
        if (rows.empty()) {
            ui::Row r;
            r.icon = LV_SYMBOL_WARNING;
            r.text = "Plug in a USB stick, then press R";
            r.text_color = color::dim();
            rows.push_back(r);
        }
        list_->set_rows(rows);
    }

    std::unique_ptr<ui::ListView> list_;
    std::vector<ExportTarget> targets_;
};

// ---------------------------------------------------------------------------------------
class NewPasswordScreen : public Screen {
public:
    NewPasswordScreen(App& app, bool new_database) : Screen(app), new_db_(new_database) {
        frame_ = ui::make_frame(new_db_ ? "New database" : "Change master password", "Enter edit   Tab show   Esc cancel");
        list_ = std::make_unique<ui::ListView>(frame_.body, 4 * ui::kRowH);
        status_ = wrap_label(frame_.body, ui::fonts().small, color::dim(), "", 280);
        lv_obj_set_pos(status_, 10, 4 * ui::kRowH + 6);
        spinner_ = lv_spinner_create(frame_.body);
        lv_obj_set_size(spinner_, 16, 16);
        lv_obj_set_style_arc_width(spinner_, 3, 0);
        lv_obj_set_style_arc_width(spinner_, 3, LV_PART_INDICATOR);
        lv_obj_set_pos(spinner_, 296, 4 * ui::kRowH + 6);
        lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
        if (new_db_) name_ = "Passwords";
        set_status(new_db_ ? "Saved as ~/keepass/<name>.kdbx (KDBX 4, AES-256, Argon2id). Opens in KeePassXC and KeePassDX."
                   : app.vault().key_file().empty() ? "From now on the vault opens with the new password, in every app."
                                                    : "Your key file stays the same; only the password changes.",
                   color::dim());
        build(0);
    }

    ~NewPasswordScreen() override {
        kdbx::wipe_string(pw1_);
        kdbx::wipe_string(pw2_);
    }

    bool refresh() override { return new_db_ || app_.vault().db() != nullptr; }

    void on_key(const KeyEvent& k) override {
        if (running_) return;
        if (const int step = list_step(k)) {
            list_->move(step);
        } else if (k.key == Key::Tab) {
            reveal_ = !reveal_;
            build(list_->selected());
        } else if (k.key == Key::Enter || k.key == Key::Right) {
            activate(list_->selected());
        } else if (k.key == Key::Esc || k.key == Key::Left) {
            app_.pop();
        }
    }

    void tick() override {
        Screen::tick();
        if (!running_) return;
        kdbx::Result r;
        Vault::Job job;
        if (!app_.vault().poll_finished(r, &job)) {
            lv_label_set_text_fmt(status_, "%s %us", new_db_ ? "Creating the vault..." : "Changing the key...",
                                  lv_tick_elaps(started_) / 1000);
            return;
        }
        running_ = false;
        lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
        if (!r.ok()) {
            set_status(r.message, color::danger());
            return;
        }
        if (new_db_) {
            app_.config().last_database = app_.vault().path();
            app_.config().last_key_file.clear();
            app_.config().save();
            ui::toast("Vault created: " + shorten_path(app_.vault().path()), color::accent(), 3000);
            app_.reset(make_group(app_, app_.vault().db()->root.get()));
        } else {
            ui::toast("Master password changed", color::accent(), 2500);
            app_.pop();
        }
    }

private:
    int base() const { return new_db_ ? 1 : 0; }

    void build(int selected) {
        std::vector<ui::Row> rows;
        auto field = [&](const char* label, const std::string& v, bool secret) {
            ui::Row r;
            r.label_icon = true;
            r.icon = label;
            r.icon_color = color::dim();
            r.text = v.empty() ? "-" : secret && !reveal_ ? std::string(kBullets8) : v;
            if (v.empty()) r.text_color = color::dim();
            if (secret) r.text_font = ui::fonts().mono;
            rows.push_back(r);
        };
        if (new_db_) field("Name", name_, false);
        field("Password", pw1_, true);
        field("Repeat", pw2_, true);
        ui::Row go;
        go.icon = LV_SYMBOL_OK;
        go.text = new_db_ ? "Create vault" : "Change password";
        go.text_color = color::accent();
        rows.push_back(go);
        list_->set_rows(rows, selected);
        for (auto& r : rows) kdbx::wipe_string(r.text);
    }

    void set_status(const std::string& text, lv_color_t c) {
        lv_label_set_text(status_, text.c_str());
        lv_obj_set_style_text_color(status_, c, 0);
    }

    void activate(int row) {
        if (new_db_ && row == 0) {
            app_.push(make_text_input(app_, "Vault name", name_, false, false, [this](std::string& v) {
                name_ = v;
                build(1);
            }));
        } else if (row == base() || row == base() + 1) {
            std::string* target = row == base() ? &pw1_ : &pw2_;
            app_.push(make_text_input(app_, row == base() ? "New master password" : "Repeat the password", *target, true,
                                      false, [this, target, row](std::string& v) {
                                          kdbx::wipe_string(*target);
                                          *target = v;
                                          build(row + 1);
                                      }));
        } else if (row == base() + 2) {
            go();
        }
    }

    void go() {
        if (pw1_.size() < 8) {
            set_status("Use at least 8 characters. A few random words make a strong password that is easy to type.",
                       color::warn());
            list_->select(base());
            return;
        }
        if (pw1_ != pw2_) {
            set_status("The two passwords are different.", color::danger());
            list_->select(base() + 1);
            return;
        }
        std::string pw = pw1_;
        if (new_db_) {
            std::string clean;
            for (char c : name_)
                if (c != '/' && c != '\\' && static_cast<unsigned char>(c) >= 32) clean.push_back(c);
            while (!clean.empty() && (clean.front() == '.' || clean.front() == ' ')) clean.erase(0, 1);
            if (clean.empty()) {
                kdbx::wipe_string(pw);
                set_status("Give the vault a name.", color::warn());
                list_->select(0);
                return;
            }
            const char* home = std::getenv("HOME");
            const std::string path = (fs::path(home && *home ? home : "/tmp") / "keepass" / (clean + ".kdbx")).string();
            std::error_code ec;
            if (fs::exists(path, ec)) {
                kdbx::wipe_string(pw);
                set_status(shorten_path(path) + " already exists. Choose another name.", color::danger());
                list_->select(0);
                return;
            }
            app_.vault().start_create(path, clean, pw);
        } else {
            app_.vault().start_rekey(pw);
        }
        kdbx::wipe_string(pw);
        running_ = true;
        started_ = lv_tick_get();
        lv_obj_remove_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
        set_status(new_db_ ? "Creating the vault..." : "Changing the key...", color::dim());
    }

    bool new_db_;
    std::string name_;
    std::string pw1_;
    std::string pw2_;
    bool reveal_ = false;
    bool running_ = false;
    uint32_t started_ = 0;
    std::unique_ptr<ui::ListView> list_;
    lv_obj_t* status_;
    lv_obj_t* spinner_;
};

}  // namespace

std::unique_ptr<Screen> make_text_input(App& app, const std::string& title, const std::string& value, bool secret,
                                        bool multiline, std::function<void(std::string&)> on_done) {
    return std::make_unique<TextInputScreen>(app, title, value, secret, multiline, std::move(on_done));
}
std::unique_ptr<Screen> make_confirm(App& app, const std::string& title, const std::string& message,
                                     const std::string& yes, std::function<void()> on_yes) {
    return std::make_unique<ConfirmScreen>(app, title, message, yes, std::move(on_yes));
}
std::unique_ptr<Screen> make_entry_editor(App& app, const std::string& group_uuid, const std::string& entry_uuid) {
    return std::make_unique<EntryEditorScreen>(app, group_uuid, entry_uuid);
}
std::unique_ptr<Screen> make_generator(App& app, std::function<void(std::string&)> on_use) {
    return std::make_unique<GeneratorScreen>(app, std::move(on_use));
}
std::unique_ptr<Screen> make_group_picker(App& app, const std::string& title, std::function<void(const std::string&)> on_pick) {
    return std::make_unique<GroupPickerScreen>(app, title, std::move(on_pick));
}
std::unique_ptr<Screen> make_menu(App& app) { return std::make_unique<MenuScreen>(app); }
std::unique_ptr<Screen> make_web_screen(App& app) { return std::make_unique<WebScreen>(app); }
std::unique_ptr<Screen> make_export(App& app) { return std::make_unique<ExportScreen>(app); }
std::unique_ptr<Screen> make_new_password(App& app, bool new_database) {
    return std::make_unique<NewPasswordScreen>(app, new_database);
}

}  // namespace app
