#include "dragon/frontend/host_input.h"

#include <cstdio>

namespace dragon::frontend {

void HostInput::ensure(const char* console_id, const std::filesystem::path& rom_path,
                       bool headless) {
    if (map_.has_value() || headless) {
        return;
    }
    const input::ConsoleButtons* buttons = input::console_buttons(console_id);
    if (buttons == nullptr) {
        return;
    }
    map_.emplace(*buttons);
    const auto controls_path = input::InputMap::path_for_rom(rom_path);
    // No file is the normal case, not an error: the console defaults stand.
    if (map_->load(controls_path)) {
        std::printf("[DragonRecomp] Controls loaded from %s\n", controls_path.string().c_str());
    }
    overlay_.emplace(*map_, controls_path);
    pads_.open_all();
    if (pads_.connected()) {
        std::printf("[DragonRecomp] %zu gamepad(s) connected\n", pads_.count());
    }
}

bool HostInput::handle_event(const SDL_Event& ev) {
    if (!overlay_.has_value()) {
        pads_.handle_event(ev);  // hot plug still matters before the overlay exists
        return false;
    }
    return overlay_handle_event(*overlay_, ev, pads_);
}

uint32_t HostInput::poll() {
    if (!map_.has_value()) {
        return 0U;
    }
    if (overlay_.has_value()) {
        overlay_poll_pads(*overlay_, pads_);
        if (overlay_->visible()) {
            return 0U;
        }
    }
    PadState pad_state;
    pads_.read(pad_state);
    const bool* keys = SDL_GetKeyboardState(nullptr);
    return map_->poll(make_device_state(keys, pad_state));
}

void HostInput::render(SDL_Renderer* renderer) {
    if (overlay_.has_value()) {
        overlay_render(*overlay_, renderer);
    }
    toast_.render(renderer, SDL_GetTicks());
}

void HostInput::notify(std::string text) {
    toast_.show(std::move(text), SDL_GetTicks());
}

}  // namespace dragon::frontend
