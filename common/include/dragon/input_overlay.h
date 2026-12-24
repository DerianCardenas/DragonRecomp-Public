#pragma once

// State machine of the in-game control configurator.
//
// It is deliberately free of SDL so it can be unit tested headless; naming a scancode or
// a pad button is left to the renderer, which has SDL to hand.

#include <cstddef>
#include <filesystem>
#include <string>

#include "dragon/input.h"

namespace dragon::input {

class OverlayModel {
public:
    enum class Mode {
        kClosed,
        kBrowsing,
        kCaptureKey,  // waiting for a key to assign
        kCapturePad,  // waiting for a pad button or stick push
    };

    // `map` must outlive the model. `save_path` is where save() writes.
    OverlayModel(InputMap& map, std::filesystem::path save_path);

    bool visible() const noexcept { return mode_ != Mode::kClosed; }
    Mode mode() const noexcept { return mode_; }
    size_t selection() const noexcept { return selection_; }
    const std::string& status() const noexcept { return status_; }
    const InputMap& map() const noexcept { return *map_; }
    const std::filesystem::path& save_path() const noexcept { return save_path_; }
    bool dirty() const noexcept { return dirty_; }

    void open();
    void close();
    void toggle();

    void move(int delta);
    void begin_capture_key();
    void begin_capture_pad();
    // Leaves capture; from browsing it closes the overlay.
    void cancel();
    void clear_selected();
    void reset_defaults();
    bool save();

    // Capture sinks. Each returns true when it consumed the input.
    bool capture_key(int scancode);
    bool capture_pad_button(int pad_button);
    bool capture_axis(int axis_index, int dir);

private:
    void set_status(std::string text) { status_ = std::move(text); }

    InputMap* map_;
    std::filesystem::path save_path_;
    Mode mode_ = Mode::kClosed;
    size_t selection_ = 0;
    std::string status_;
    bool dirty_ = false;
};

}  // namespace dragon::input
