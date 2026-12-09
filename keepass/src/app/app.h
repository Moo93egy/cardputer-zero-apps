// SPDX-License-Identifier: MIT
// Application shell: screen stack, key dispatch, auto-lock.
#pragma once

#include "config.h"
#include "keys.h"
#include "platform.h"
#include "theme.h"
#include "vault.h"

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
    void open_database_screen(const std::string& path, const std::string& key_file);
    void open_picker();

    Vault& vault() { return vault_; }
    Config& config() { return config_; }
    platform::Platform& platform() { return *platform_; }

private:
    void apply_pending();
    void show_top();

    std::unique_ptr<platform::Platform> platform_;
    Vault vault_;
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

}  // namespace app
