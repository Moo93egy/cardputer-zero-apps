// SPDX-License-Identifier: MIT
#include "app.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <thread>

#if defined(__linux__)
#include <sys/prctl.h>
#include <sys/resource.h>
#endif

namespace app {
namespace {
uint32_t tick_ms() {
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
}  // namespace

Screen::~Screen() {
    if (frame_.screen) lv_obj_delete(frame_.screen);
}

void Screen::tick() { ui::update_clock(frame_.clock); }

void App::push(std::unique_ptr<Screen> s) {
    auto* raw = s.release();
    pending_.push_back([this, raw] {
        stack_.emplace_back(raw);
        show_top();
    });
}

void App::pop() {
    pending_.push_back([this] {
        if (stack_.size() <= 1) return;
        auto old = std::move(stack_.back());
        stack_.pop_back();
        show_top();
        stack_.back()->on_show();
    });
}

void App::replace(std::unique_ptr<Screen> s) {
    auto* raw = s.release();
    pending_.push_back([this, raw] {
        std::unique_ptr<Screen> old;
        if (!stack_.empty()) {
            old = std::move(stack_.back());
            stack_.pop_back();
        }
        stack_.emplace_back(raw);
        show_top();
    });
}

void App::reset(std::unique_ptr<Screen> s) {
    auto* raw = s.release();
    pending_.push_back([this, raw] {
        std::vector<std::unique_ptr<Screen>> old;
        old.swap(stack_);
        stack_.emplace_back(raw);
        show_top();
        // Old screens are deleted after the new one is loaded.
    });
}

void App::show_top() {
    if (!stack_.empty()) lv_screen_load(stack_.back()->root());
}

void App::apply_pending() {
    while (!pending_.empty()) {
        auto ops = std::move(pending_);
        pending_.clear();
        for (auto& op : ops) op();
    }
}

void App::lock_now(const std::string& reason) {
    if (vault_.state() != Vault::State::Unlocked) return;
    const std::string path = vault_.path();
    vault_.lock();
    reset(make_unlock(*this, path, config_.last_key_file));
    if (!reason.empty()) ui::toast(reason, ui::color::warn());
}

void App::open_database_screen(const std::string& path, const std::string& key_file) {
    reset(make_unlock(*this, path, key_file));
}

void App::open_picker() { reset(make_picker(*this, false)); }

int App::run() {
#if defined(__linux__)
    // Keep secrets out of core dumps and away from ptrace by other users.
    prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
    rlimit no_core{0, 0};
    setrlimit(RLIMIT_CORE, &no_core);
#endif
    lv_init();
    lv_tick_set_cb(tick_ms);
    platform_ = platform::create_platform();
    if (!platform_ || !platform_->display()) {
        std::fprintf(stderr, "keezero: no display\n");
        return 1;
    }
    ui::init(platform_->display());
    config_ = Config::load();

    std::error_code ec;
    const char* start_db = std::getenv("KEEZERO_DB");
    if (start_db && *start_db) open_database_screen(start_db, "");
    else if (!config_.last_database.empty() && std::filesystem::exists(config_.last_database, ec))
        open_database_screen(config_.last_database, config_.last_key_file);
    else open_picker();
    apply_pending();

    last_input_ = lv_tick_get();
    uint32_t last_tick = 0;
    std::vector<platform::KeyEvent> keys;
    while (running_) {
        keys.clear();
        if (!platform_->poll(keys)) break;
        for (const auto& k : keys) {
            last_input_ = lv_tick_get();
            if (stack_.empty()) break;
            Screen* top = stack_.back().get();
            platform::KeyEvent key = top->takes_text() ? k : platform::navigation_key(k);
            // L locks from any screen that does not take text.
            if (!top->takes_text() && key.key == platform::Key::Char && (key.ch == 'l' || key.ch == 'L') &&
                vault_.state() == Vault::State::Unlocked) {
                lock_now("Locked");
            } else {
                top->on_key(key);
            }
            apply_pending();
        }
        if (lv_tick_elaps(last_tick) >= 250) {
            last_tick = lv_tick_get();
            if (!stack_.empty()) stack_.back()->tick();
            apply_pending();
            if (config_.lock_after_seconds > 0 && vault_.state() == Vault::State::Unlocked &&
                lv_tick_elaps(last_input_) >= static_cast<uint32_t>(config_.lock_after_seconds) * 1000u) {
                lock_now("Locked after " + std::to_string(config_.lock_after_seconds) + " s idle");
                apply_pending();
            }
        }
        const uint32_t wait = lv_timer_handler();
        std::this_thread::sleep_for(std::chrono::milliseconds(wait < 10 ? wait : 10));
    }
    lv_screen_load(lv_obj_create(nullptr));
    stack_.clear();
    vault_.lock();
    return 0;
}

}  // namespace app
