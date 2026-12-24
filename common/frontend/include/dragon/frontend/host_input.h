#pragma once

// Everything a frontend needs for input in one member: per-game bindings, the F1 control
// overlay, gamepads and the on-screen notice.
//
// It builds itself on the first frame, so migrating a frontend to it means holding one
// member and calling ensure() — no plumbing through main().

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include <SDL3/SDL.h>

#include "dragon/frontend/gamepad.h"
#include "dragon/frontend/overlay.h"
#include "dragon/input.h"
#include "dragon/input_overlay.h"

namespace dragon::frontend {

class HostInput {
public:
    // Safe to call every frame; only the first call does anything. `console_id` is one of
    // dragon::input::console_buttons()'s ids. Does nothing when headless.
    void ensure(const char* console_id, const std::filesystem::path& rom_path, bool headless);

    bool ready() const noexcept { return map_.has_value(); }
    const input::InputMap* map() const noexcept { return map_ ? &*map_ : nullptr; }
    bool overlay_visible() const noexcept { return overlay_ && overlay_->visible(); }

    // Returns true when the overlay consumed the event, in which case the frontend must
    // not also act on it.
    bool handle_event(const SDL_Event& ev);

    // The console's button mask for this frame. Zero while the overlay holds the
    // keyboard, so navigating the list never moves the player.
    uint32_t poll();

    // Draws the overlay and any pending notice over the finished frame.
    void render(SDL_Renderer* renderer);

    // A short message in the corner, for things stdout would otherwise swallow.
    void notify(std::string text);

    // The merged pad state, for the analog sticks PSP and PS1 read as a value rather
    // than as buttons. Zeroed when no pad is connected.
    void read_pads(PadState& out) const { pads_.read(out); }
    bool pads_connected() const noexcept { return pads_.connected(); }

private:
    std::optional<input::InputMap> map_;
    std::optional<input::OverlayModel> overlay_;
    GamepadManager pads_;
    Toast toast_;
};

}  // namespace dragon::frontend
