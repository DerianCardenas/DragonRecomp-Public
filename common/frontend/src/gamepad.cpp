#include "dragon/frontend/gamepad.h"

#include <algorithm>

namespace dragon::frontend {
namespace {
constexpr int kButtonCount = 16;
constexpr int kAxisCount = 6;
}  // namespace

void GamepadManager::open_all() {
    close_all();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids == nullptr) {
        return;
    }
    for (int i = 0; i < count; ++i) {
        if (SDL_Gamepad* pad = SDL_OpenGamepad(ids[i]); pad != nullptr) {
            pads_.push_back(pad);
        }
    }
    SDL_free(ids);
}

void GamepadManager::close_all() noexcept {
    for (SDL_Gamepad* pad : pads_) {
        SDL_CloseGamepad(pad);
    }
    pads_.clear();
}

bool GamepadManager::handle_event(const SDL_Event& ev) {
    if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
        if (SDL_Gamepad* pad = SDL_OpenGamepad(ev.gdevice.which); pad != nullptr) {
            pads_.push_back(pad);
        }
        return true;
    }
    if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
        const auto it = std::find_if(pads_.begin(), pads_.end(), [&](SDL_Gamepad* pad) {
            return SDL_GetGamepadID(pad) == ev.gdevice.which;
        });
        if (it != pads_.end()) {
            SDL_CloseGamepad(*it);
            pads_.erase(it);
        }
        return true;
    }
    return false;
}

void GamepadManager::read(PadState& out) const noexcept {
    out = PadState{};
    for (SDL_Gamepad* pad : pads_) {
        for (int b = 0; b < kButtonCount; ++b) {
            if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(b))) {
                out.buttons[b] = true;
            }
        }
        for (int a = 0; a < kAxisCount; ++a) {
            const int16_t v = SDL_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(a));
            // Merge by magnitude so a pad resting at 0 never cancels another's push.
            if (std::abs(static_cast<int32_t>(v)) > std::abs(static_cast<int32_t>(out.axes[a]))) {
                out.axes[a] = v;
            }
        }
    }
}

int GamepadManager::first_pressed_button() const noexcept {
    for (SDL_Gamepad* pad : pads_) {
        for (int b = 0; b < kButtonCount; ++b) {
            if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(b))) {
                return b;
            }
        }
    }
    return input::kUnbound;
}

int GamepadManager::first_active_axis(int16_t dead_zone, int& dir) const noexcept {
    dir = 0;
    for (SDL_Gamepad* pad : pads_) {
        for (int a = 0; a < kAxisCount; ++a) {
            const int16_t v = SDL_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(a));
            const bool trigger = a == input::axis::kLeftTrigger || a == input::axis::kRightTrigger;
            if (input::axis_active(v, 1, dead_zone)) {
                dir = 1;
                return a;
            }
            if (!trigger && input::axis_active(v, -1, dead_zone)) {
                dir = -1;
                return a;
            }
        }
    }
    return input::kUnbound;
}

input::DeviceState make_device_state(const bool* keys, const PadState& pad,
                                     int16_t dead_zone) noexcept {
    input::DeviceState dev;
    dev.keys = keys;
    dev.key_count = keys != nullptr ? static_cast<size_t>(SDL_SCANCODE_COUNT) : 0U;
    dev.pad_buttons = pad.buttons;
    dev.pad_button_count = kButtonCount;
    dev.axes = pad.axes;
    dev.axis_count = kAxisCount;
    dev.dead_zone = dead_zone;
    return dev;
}

}  // namespace dragon::frontend
