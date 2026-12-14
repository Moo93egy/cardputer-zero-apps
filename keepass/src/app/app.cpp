// SPDX-License-Identifier: MIT
#include "app.h"

#include <cctype>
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
    if (web_->running()) web_->stop("vault locked");
    const std::string path = vault_.path();
    const std::string note = vault_.lock();
    reset(make_unlock(*this, path, config_.last_key_file));
    if (!note.empty()) ui::toast(note, ui::color::warn(), 6000);
    else if (!reason.empty()) ui::toast(reason, ui::color::warn());
}

bool App::edit(const std::function<kdbx::Result(kdbx::Database&)>& change, const std::string& done) {
    const uint64_t before = vault_.generation();
    std::string note;
    kdbx::Result r = vault_.change(change, &note);
    const bool applied = vault_.generation() != before && (r.ok() || vault_.dirty());
    if (!r.ok()) {
        std::string msg = r.message;
        if (!msg.empty()) msg[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(msg[0])));
        ui::toast(msg, ui::color::danger(), 5000);
    } else if (!note.empty()) {
        ui::toast(note, ui::color::warn(), 7000);
    } else if (!done.empty()) {
        ui::toast(done, ui::color::accent(), 1500);
    }
    return applied;
}

void App::refresh_screens() {
    seen_generation_ = vault_.generation();
    if (vault_.state() != Vault::State::Unlocked) return;
    std::vector<std::unique_ptr<Screen>> keep;
    Screen* old_top = stack_.empty() ? nullptr : stack_.back().get();
    std::vector<std::unique_ptr<Screen>> dead;
    for (auto& s : stack_) {
        if (s->refresh()) keep.push_back(std::move(s));
        else dead.push_back(std::move(s));
    }
    if (keep.empty()) {  // nothing left to show: back to the top group
        stack_.clear();
        if (const kdbx::Database* db = vault_.db()) stack_.push_back(make_group(*this, db->root.get()));
    } else {
        stack_ = std::move(keep);
    }
    if (!stack_.empty() && stack_.back().get() != old_top) {
        show_top();
        stack_.back()->on_show();
    }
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
    web_ = std::make_unique<WebConsole>();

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
            if (vault_.generation() != seen_generation_) refresh_screens();
        }
        if (web_->process(*this)) {
            last_input_ = lv_tick_get();  // using the web console counts as activity
            apply_pending();
        }
        if (vault_.generation() != seen_generation_) refresh_screens();
        if (lv_tick_elaps(last_tick) >= 250) {
            last_tick = lv_tick_get();
            if (web_->running()) {
                const std::string ev = web_->take_event();
                if (!ev.empty()) ui::toast(ev, ui::color::warn(), 3000);
                ui::set_badge(web_->sessions() > 0 ? "WEB " + std::to_string(web_->sessions()) : std::string("WEB"), ui::color::warn());
            } else {
                const std::string why = web_->take_stop_reason();
                if (!why.empty()) ui::toast("Web console stopped: " + why, ui::color::warn(), 4000);
                ui::set_badge("", ui::color::warn());
            }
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
    web_->stop();
    lv_screen_load(lv_obj_create(nullptr));
    stack_.clear();
    vault_.lock();
    return 0;
}

}  // namespace app
