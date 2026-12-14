// SPDX-License-Identifier: MIT
// Application shell: screen stack, key dispatch, auto-lock.
#pragma once

#include "config.h"
#include "keys.h"
#include "platform.h"
#include "theme.h"
#include "vault.h"
#include "web.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace app {

class App;

class Screen {
public:
    explicit Screen(App& app) : app_(app) {}
    virtual ~Screen();
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    lv_obj_t* root() const { return frame_.screen; }
    // Keys arrive already translated (F/X/Z/C become arrows) unless takes_text() is true.
    virtual void on_key(const platform::KeyEvent& key) = 0;
    virtual void tick();          // ~4 times per second
    virtual void on_show() {}     // when it becomes the top screen again
    virtual bool takes_text() const { return false; }
    // True for screens that show database contents (they are closed when locking).
    virtual bool shows_secrets() const { return false; }
    // Called after the database changed (here or from the web console). Entry and Group pointers
    // from before are invalid: look them up again by UUID. Return false to close the screen
    // (e.g. its entry was deleted).
    virtual bool refresh() { return true; }

protected:
    App& app_;
    ui::Frame frame_;
};

class App {
public:
    int run();

    // Navigation is applied after the current key has been handled.
    void push(std::unique_ptr<Screen> screen);
    void pop();
    void replace(std::unique_ptr<Screen> screen);   // replaces the top screen
    void reset(std::unique_ptr<Screen> screen);     // replaces the whole stack
    void quit() { running_ = false; }

    void lock_now(const std::string& reason = {});
    // Applies a change to the database and saves it. Shows errors (and `done` on success) as a
    // toast. Returns true when the change was applied. Screens are refreshed before the next key,
    // so after calling this a screen must not use Entry/Group pointers it took earlier.
    bool edit(const std::function<kdbx::Result(kdbx::Database&)>& change, const std::string& done = {});
    WebConsole& web() { return *web_; }
    void open_database_screen(const std::string& path, const std::string& key_file);
    void open_picker();

    Vault& vault() { return vault_; }
    Config& config() { return config_; }
    platform::Platform& platform() { return *platform_; }

private:
    void apply_pending();
    void show_top();
    void refresh_screens();

    std::unique_ptr<platform::Platform> platform_;
    Vault vault_;
    std::unique_ptr<WebConsole> web_;
    uint64_t seen_generation_ = 0;
    Config config_;
    std::vector<std::unique_ptr<Screen>> stack_;
    std::vector<std::function<void()>> pending_;
    uint32_t last_input_ = 0;
    bool running_ = true;
};

// Screen factories (screens.cpp).
std::unique_ptr<Screen> make_picker(App& app, bool key_files, std::function<void(const std::string&)> on_pick = {});
std::unique_ptr<Screen> make_unlock(App& app, const std::string& db_path, const std::string& key_file);
std::unique_ptr<Screen> make_group(App& app, const kdbx::Group* group);
std::unique_ptr<Screen> make_search(App& app);
std::unique_ptr<Screen> make_entry(App& app, const kdbx::Entry* entry);

// Editing screens (screens_edit.cpp).
// Text field editor. `on_done` gets the new text when the user presses Enter.
std::unique_ptr<Screen> make_text_input(App& app, const std::string& title, const std::string& value, bool secret,
                                        bool multiline, std::function<void(std::string&)> on_done);
std::unique_ptr<Screen> make_confirm(App& app, const std::string& title, const std::string& message,
                                     const std::string& yes, std::function<void()> on_yes);
// New entry in `group_uuid` (entry_uuid empty) or edit an existing entry.
std::unique_ptr<Screen> make_entry_editor(App& app, const std::string& group_uuid, const std::string& entry_uuid);
// Password generator. With `on_use`, Enter hands the password back.
std::unique_ptr<Screen> make_generator(App& app, std::function<void(std::string&)> on_use = {});
std::unique_ptr<Screen> make_group_picker(App& app, const std::string& title, std::function<void(const std::string&)> on_pick);
std::unique_ptr<Screen> make_menu(App& app);
std::unique_ptr<Screen> make_web_screen(App& app);
std::unique_ptr<Screen> make_export(App& app);
// New database (picker) or new master password (menu).
std::unique_ptr<Screen> make_new_password(App& app, bool new_database);

}  // namespace app
