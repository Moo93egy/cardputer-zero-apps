#include "gamepads.h"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>

#include "libretro.h"

using pads::Pad;

namespace {

bool has(const unsigned long *bits, int n)
{
    constexpr int kBits = 8 * sizeof(unsigned long);
    return bits[n / kBits] >> (n % kBits) & 1;
}

// Opens a device if it is a game controller. The PS3 and PS4 pads also have motion sensors and touchpads of their own.
int open_pad(const std::string &path, Pad &pad)
{
    const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    constexpr int kBits = 8 * sizeof(unsigned long);
    unsigned long keys[KEY_MAX / kBits + 1] = {}, axes[ABS_MAX / kBits + 1] = {};
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes);
    const bool modern = has(keys, BTN_SOUTH) && !has(keys, BTN_TOUCH);
    const bool simple = has(keys, BTN_TRIGGER) && has(axes, ABS_X);
    input_id id {};
    if ((!modern && !simple) || ioctl(fd, EVIOCGID, &id) < 0) {
        close(fd);
        return -1;
    }
    pads::Axis start[Pad::kAxes];
    for (int i = 0; i < Pad::kAxes; ++i) {
        input_absinfo info {};
        if (has(axes, i) && ioctl(fd, EVIOCGABS(i), &info) >= 0) start[i] = {info.value, info.minimum, info.maximum};
    }
    pad.start(id.vendor, id.product, start);
    return fd;
}

} // namespace

void Gamepads::close_all()
{
    for (auto &d : devices_) {
        if (d) close(d->fd);
        d.reset();
    }
    scan_at_ = 0;
    menu_held_ = 0;
}

void Gamepads::scan()
{
    for (auto &slot : devices_) {
        if (slot) continue;
        for (int i = 0; i < 64 && !slot; ++i) {
            const std::string path = "/dev/input/event" + std::to_string(i);
            if (access(path.c_str(), F_OK) != 0) continue;
            if (std::any_of(devices_.begin(), devices_.end(), [&](const auto &d) { return d && d->path == path; })) continue;
            auto d = std::make_unique<Device>();
            if ((d->fd = open_pad(path, d->pad)) < 0) continue;
            d->path = path;
            slot = std::move(d);
            fprintf(stderr, "input: controller %d at %s\n", static_cast<int>(&slot - devices_.data()) + 1, path.c_str());
        }
    }
}

void Gamepads::poll(uint64_t now_ms)
{
    if (now_ms >= scan_at_) {
        scan();
        scan_at_ = now_ms + 1500;
    }
    for (auto &d : devices_) {
        if (!d) continue;
        input_event ev {};
        ssize_t n;
        while ((n = read(d->fd, &ev, sizeof ev)) == sizeof ev) {
            if (ev.type == EV_KEY && std::find(bound_.begin(), bound_.end(), ev.code) != bound_.end()) continue;
            d->pad.event(ev.type, ev.code, ev.value);
        }
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
            close(d->fd);
            d.reset(); // the other one keeps its player
        }
    }
}

int Gamepads::count() const
{
    return static_cast<int>(std::count_if(devices_.begin(), devices_.end(), [](const auto &d) { return d != nullptr; }));
}

const Gamepads::Device *Gamepads::player(int index) const
{
    return index >= 0 && index < kPlayers ? devices_[static_cast<size_t>(index)].get() : nullptr;
}

uint32_t Gamepads::buttons(int index, bool stick) const
{
    const Device *d = player(index);
    if (!d) return 0;
    const uint32_t held = d->pad.held(stick);
    static const struct {
        uint32_t button;
        unsigned id;
    } kMap[] = {
        {Pad::Up, RETRO_DEVICE_ID_JOYPAD_UP},       {Pad::Down, RETRO_DEVICE_ID_JOYPAD_DOWN},
        {Pad::Left, RETRO_DEVICE_ID_JOYPAD_LEFT},   {Pad::Right, RETRO_DEVICE_ID_JOYPAD_RIGHT},
        {Pad::South, RETRO_DEVICE_ID_JOYPAD_B},     {Pad::East, RETRO_DEVICE_ID_JOYPAD_A},
        {Pad::West, RETRO_DEVICE_ID_JOYPAD_Y},      {Pad::North, RETRO_DEVICE_ID_JOYPAD_X},
        {Pad::L1, RETRO_DEVICE_ID_JOYPAD_L},        {Pad::R1, RETRO_DEVICE_ID_JOYPAD_R},
        {Pad::L2, RETRO_DEVICE_ID_JOYPAD_L2},       {Pad::R2, RETRO_DEVICE_ID_JOYPAD_R2},
        {Pad::Select, RETRO_DEVICE_ID_JOYPAD_SELECT}, {Pad::Start, RETRO_DEVICE_ID_JOYPAD_START},
    };
    uint32_t out = 0;
    for (const auto &m : kMap) {
        if (held & m.button) out |= 1u << m.id;
    }
    return out;
}

int16_t Gamepads::analog(int index, unsigned stick, unsigned id) const
{
    const Device *d = player(index);
    if (!d || stick > RETRO_DEVICE_INDEX_ANALOG_RIGHT || id > RETRO_DEVICE_ID_ANALOG_Y) return 0;
    float x = 0, y = 0;
    if (stick == RETRO_DEVICE_INDEX_ANALOG_LEFT) d->pad.stick(x, y);
    else d->pad.right_stick(x, y);
    const float v = id == RETRO_DEVICE_ID_ANALOG_X ? x : -y; // libretro counts down as positive
    return static_cast<int16_t>(std::lround(std::clamp(v, -1.f, 1.f) * 32767));
}

bool Gamepads::leave(uint64_t now_ms)
{
    bool out = false;
    for (auto &d : devices_) {
        if (!d) continue;
        constexpr uint32_t kBoth = Pad::Select | Pad::Start;
        if ((d->pad.held(false) & kBoth) != kBoth) {
            d->both_since = 0;
            d->left = false;
        } else if (!d->both_since) {
            d->both_since = now_ms;
        } else if (!d->left && now_ms - d->both_since >= 1000) {
            d->left = out = true;
        }
    }
    return out;
}

unsigned Gamepads::menu_key(uint64_t now_ms)
{
    uint32_t held = 0;
    for (const auto &d : devices_) {
        if (!d) continue;
        uint32_t now = d->pad.held(true);
        // The right button (A) confirms on Nintendo's controllers, the lower one (cross, A) on all others.
        const bool nintendo = d->pad.style() == Pad::Style::Nintendo || d->pad.style() == Pad::Style::Retro;
        if (!nintendo) now = (now & ~(Pad::South | Pad::East)) | (now & Pad::South ? Pad::East : 0) | (now & Pad::East ? Pad::South : 0);
        held |= now;
    }
    const uint32_t fresh = held & ~menu_held_;
    constexpr uint32_t kWays = Pad::Up | Pad::Down | Pad::Left | Pad::Right;
    uint32_t act = fresh;
    if (fresh & kWays) {
        repeat_at_ = now_ms + 350;
    } else if ((held & kWays) && now_ms >= repeat_at_) {
        act |= held & kWays;
        repeat_at_ = now_ms + 90;
    }
    menu_held_ = held;
    // The letters also move while a file search is open, where the arrow keys are letters.
    if (act & Pad::Up) return KEY_F;
    if (act & Pad::Down) return KEY_X;
    if (act & Pad::Left) return KEY_Z;
    if (act & Pad::Right) return KEY_C;
    if (act & (Pad::East | Pad::Start)) return KEY_ENTER;
    if (act & Pad::South) return KEY_ESC;
    return 0;
}
