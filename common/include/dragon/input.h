#pragma once

// Shared input layer: per-console button tables, remappable keyboard/gamepad
// bindings and their per-game TOML file.
//
// This header deliberately knows nothing about SDL so the mapping logic can be
// unit tested in a headless CI build. The integer constants below mirror SDL3's
// scancode, gamepad-button and gamepad-axis values; common/src/input_sdl_abi.cpp
// static_asserts them against the real SDL headers wherever SDL3 is available.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace dragon::input {

inline constexpr int kUnbound = -1;

// SDL_Scancode values.
namespace key {
inline constexpr int kA = 4;
inline constexpr int kB = 5;
inline constexpr int kC = 6;
inline constexpr int kD = 7;
inline constexpr int kE = 8;
inline constexpr int kI = 12;
inline constexpr int kJ = 13;
inline constexpr int kK = 14;
inline constexpr int kL = 15;
inline constexpr int kN = 17;
inline constexpr int kQ = 20;
inline constexpr int kR = 21;
inline constexpr int kS = 22;
inline constexpr int kU = 24;
inline constexpr int kV = 25;
inline constexpr int kW = 26;
inline constexpr int kX = 27;
inline constexpr int kY = 28;
inline constexpr int kZ = 29;
inline constexpr int k1 = 30;
inline constexpr int k3 = 32;
inline constexpr int kReturn = 40;
inline constexpr int kEscape = 41;
inline constexpr int kBackspace = 42;
inline constexpr int kTab = 43;
inline constexpr int kSpace = 44;
inline constexpr int kRight = 79;
inline constexpr int kLeft = 80;
inline constexpr int kDown = 81;
inline constexpr int kUp = 82;
inline constexpr int kKpEnter = 88;
inline constexpr int kLShift = 225;
inline constexpr int kRShift = 229;
}  // namespace key

// SDL_GamepadButton values.
namespace pad {
inline constexpr int kSouth = 0;
inline constexpr int kEast = 1;
inline constexpr int kWest = 2;
inline constexpr int kNorth = 3;
inline constexpr int kBack = 4;
inline constexpr int kGuide = 5;
inline constexpr int kStart = 6;
inline constexpr int kLeftStick = 7;
inline constexpr int kRightStick = 8;
inline constexpr int kLeftShoulder = 9;
inline constexpr int kRightShoulder = 10;
inline constexpr int kDpadUp = 11;
inline constexpr int kDpadDown = 12;
inline constexpr int kDpadLeft = 13;
inline constexpr int kDpadRight = 14;
}  // namespace pad

// SDL_GamepadAxis values.
namespace axis {
inline constexpr int kLeftX = 0;
inline constexpr int kLeftY = 1;
inline constexpr int kRightX = 2;
inline constexpr int kRightY = 3;
inline constexpr int kLeftTrigger = 4;
inline constexpr int kRightTrigger = 5;
}  // namespace axis

inline constexpr int16_t kDefaultDeadZone = 8000;

// One button of one console, with the bindings it ships with.
struct ButtonDesc {
    const char* id;     // stable key in the TOML file, e.g. "start"
    const char* label;  // shown in the overlay, e.g. "Start"
    uint32_t mask;      // the bit this console's runtime expects
    int default_key;
    int default_alt_key;
    int default_pad_button;
    int default_axis;
    int default_axis_dir;
};

struct ConsoleButtons {
    const char* console_id;
    const ButtonDesc* buttons;
    size_t count;
};

// Returns nullptr for an unknown id. Valid ids: nes, snes, gb, gba, sms, pce, md,
// nds, psp, ps1.
const ConsoleButtons* console_buttons(std::string_view console_id) noexcept;

struct Binding {
    int key = kUnbound;
    int alt_key = kUnbound;
    int pad_button = kUnbound;
    int axis = kUnbound;
    int axis_dir = 0;

    bool operator==(const Binding&) const noexcept = default;
};

// True when `value` pushes `dir` past the dead zone.
bool axis_active(int16_t value, int dir, int16_t dead_zone) noexcept;

// What the physical devices read this frame. Any pointer may be null.
struct DeviceState {
    const bool* keys = nullptr;
    size_t key_count = 0;
    const bool* pad_buttons = nullptr;
    size_t pad_button_count = 0;
    const int16_t* axes = nullptr;
    size_t axis_count = 0;
    int16_t dead_zone = kDefaultDeadZone;
};

class InputMap {
public:
    explicit InputMap(const ConsoleButtons& console);

    void reset_to_defaults() noexcept;

    const ConsoleButtons& console() const noexcept { return *console_; }
    size_t count() const noexcept { return bindings_.size(); }
    const ButtonDesc& button(size_t i) const noexcept { return console_->buttons[i]; }
    const Binding& binding(size_t i) const noexcept { return bindings_[i]; }
    Binding& binding(size_t i) noexcept { return bindings_[i]; }

    // Clears `source` wherever it is already bound, so one key or pad button never
    // drives two console buttons at once.
    void bind_key(size_t i, int scancode) noexcept;
    void bind_pad_button(size_t i, int pad_button) noexcept;
    void bind_axis(size_t i, int axis_index, int dir) noexcept;

    uint32_t poll(const DeviceState& dev) const noexcept;

    std::string to_toml() const;
    bool from_toml(std::string_view text);

    bool load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;

    // <rom without extension>.controls.toml
    static std::filesystem::path path_for_rom(const std::filesystem::path& rom_path);

private:
    const ConsoleButtons* console_;
    std::vector<Binding> bindings_;
};

}  // namespace dragon::input
