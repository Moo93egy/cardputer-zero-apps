#ifndef CP0_GAMEPADS_H
#define CP0_GAMEPADS_H

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "pad.h"

// USB and Bluetooth controllers, also when connected later. The first one is player 1, the next one player 2.
class Gamepads {
public:
    static constexpr int kPlayers = 2;

    ~Gamepads() { close_all(); }
    void close_all();

    // Reads what the controllers sent and looks for new ones now and then.
    void poll(uint64_t now_ms);

    // These event codes are bound by hand in the settings, which replaces what they do by themselves.
    void set_bound_codes(std::vector<int> codes) { bound_ = std::move(codes); }

    int count() const;

    // RetroPad buttons as a bit mask. `stick`: the left stick also counts as the direction pad.
    uint32_t buttons(int player, bool stick) const;
    int16_t analog(int player, unsigned index, unsigned id) const;

    // Select and Start held together on one controller for a second: true once.
    bool leave(uint64_t now_ms);

    // For the menus: the keyboard key that a newly pressed or held button stands for, 0 if none.
    unsigned menu_key(uint64_t now_ms);

private:
    struct Device {
        int fd = -1;
        std::string path;
        pads::Pad pad;
        uint64_t both_since = 0;
        bool left = false;
    };

    void scan();
    const Device *player(int index) const;

    std::array<std::unique_ptr<Device>, kPlayers> devices_;
    std::vector<int> bound_;
    uint64_t scan_at_ = 0;
    uint32_t menu_held_ = 0;
    uint64_t repeat_at_ = 0;
};

#endif // CP0_GAMEPADS_H
