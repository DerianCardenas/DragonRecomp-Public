#pragma once

// SDL side of the in-game control configurator: it turns SDL events into OverlayModel
// commands and draws the model with SDL_RenderDebugText, so no font asset and no
// SDL_ttf or ImGui dependency is needed in the packaged runtimes.

#include <string>

#include <SDL3/SDL.h>

#include "dragon/frontend/gamepad.h"
#include "dragon/input_overlay.h"

namespace dragon::frontend {

// Human-readable names for what a binding points at.
std::string key_name(int scancode);
std::string pad_button_name(int pad_button);
std::string axis_name(int axis_index, int dir);

// Feeds one SDL event to the overlay. Returns true when the overlay consumed it, in
// which case the frontend must not also act on it (otherwise typing a new binding would
// trigger the game's own hotkeys).
bool overlay_handle_event(input::OverlayModel& model, const SDL_Event& ev, GamepadManager& pads);

// Polls the pads while a pad binding is being captured. Call once per frame.
void overlay_poll_pads(input::OverlayModel& model, const GamepadManager& pads);

// Draws the overlay over the current frame. Does nothing when it is closed.
void overlay_render(const input::OverlayModel& model, SDL_Renderer* renderer);

// A short message in the corner of the screen, used for "state saved" and the like.
class Toast {
public:
    void show(std::string text, uint64_t now_ms, uint64_t duration_ms = 1500U);
    void render(SDL_Renderer* renderer, uint64_t now_ms) const;

private:
    std::string text_;
    uint64_t until_ms_ = 0U;
};

}  // namespace dragon::frontend
