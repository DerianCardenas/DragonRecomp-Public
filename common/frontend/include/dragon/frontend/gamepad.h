#pragma once

// SDL3 gamepad handling, shared by every console's frontend.
//
// Before this existed only PSP and PS1 read a gamepad at all; GB, GBA and NDS passed
// SDL_INIT_GAMEPAD and never opened one, and NES, SNES, SMS, PCE and Genesis had nothing.

#include <cstddef>
#include <cstdint>
#include <vector>

#include <SDL3/SDL.h>

#include "dragon/input.h"

namespace dragon::frontend {

// One frame of every connected pad, merged: any pad can drive any button.
struct PadState {
    bool buttons[16]{};
    int16_t axes[6]{};
};

class GamepadManager {
public:
    GamepadManager() = default;
    ~GamepadManager() { close_all(); }
    GamepadManager(const GamepadManager&) = delete;
    GamepadManager& operator=(const GamepadManager&) = delete;

    // Opens every pad already attached. Call after SDL_Init(SDL_INIT_GAMEPAD).
    void open_all();
    void close_all() noexcept;

    // Handles SDL_EVENT_GAMEPAD_ADDED / _REMOVED so pads can be plugged in mid-game.
    // Returns true when the event was one of those.
    bool handle_event(const SDL_Event& ev);

    size_t count() const noexcept { return pads_.size(); }
    bool connected() const noexcept { return !pads_.empty(); }

    void read(PadState& out) const noexcept;

    // For the overlay's "press a button" capture: the first pressed button, or
    // dragon::input::kUnbound.
    int first_pressed_button() const noexcept;
    // The first axis pushed past the dead zone, with its direction in `dir`, or
    // dragon::input::kUnbound. Triggers only count in their positive direction.
    int first_active_axis(int16_t dead_zone, int& dir) const noexcept;

private:
    std::vector<SDL_Gamepad*> pads_;
};

// Fills a DeviceState pointing at the keyboard SDL owns and at `pad`.
input::DeviceState make_device_state(const bool* keys, const PadState& pad,
                                     int16_t dead_zone = input::kDefaultDeadZone) noexcept;

}  // namespace dragon::frontend
