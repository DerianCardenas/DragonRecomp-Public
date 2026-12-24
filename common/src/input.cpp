#include "dragon/input.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <toml++/toml.hpp>

namespace dragon::input {
namespace {

namespace k = key;
namespace p = pad;
namespace ax = axis;

// Every console binds the d-pad and the left stick to its direction buttons, so only
// the face buttons differ. The keyboard defaults are the ones each frontend had wired
// in; where a console accepted more than two aliases for one button only the first two
// are kept, since the player can now rebind anyway.

#define DIR_UP(mask) {"up", "Up", (mask), k::kUp, k::kW, p::kDpadUp, ax::kLeftY, -1}
#define DIR_DOWN(mask) {"down", "Down", (mask), k::kDown, k::kS, p::kDpadDown, ax::kLeftY, 1}
#define DIR_LEFT(mask) {"left", "Left", (mask), k::kLeft, k::kA, p::kDpadLeft, ax::kLeftX, -1}
#define DIR_RIGHT(mask) {"right", "Right", (mask), k::kRight, k::kD, p::kDpadRight, ax::kLeftX, 1}

constexpr ButtonDesc kNesButtons[] = {
    DIR_UP(1U << 4U),
    DIR_DOWN(1U << 5U),
    DIR_LEFT(1U << 6U),
    DIR_RIGHT(1U << 7U),
    {"a", "A", 1U << 0U, k::kX, k::kJ, p::kSouth, kUnbound, 0},
    {"b", "B", 1U << 1U, k::kZ, k::kK, p::kWest, kUnbound, 0},
    {"select", "Select", 1U << 2U, k::kRShift, k::kTab, p::kBack, kUnbound, 0},
    {"start", "Start", 1U << 3U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kSnesButtons[] = {
    DIR_UP(0x0800U),
    DIR_DOWN(0x0400U),
    DIR_LEFT(0x0200U),
    DIR_RIGHT(0x0100U),
    {"a", "A", 0x0080U, k::kX, k::kK, p::kEast, kUnbound, 0},
    {"b", "B", 0x8000U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"x", "X", 0x0040U, k::kC, k::kL, p::kNorth, kUnbound, 0},
    {"y", "Y", 0x4000U, k::kV, k::kI, p::kWest, kUnbound, 0},
    {"l", "L", 0x0020U, k::kQ, k::kU, p::kLeftShoulder, kUnbound, 0},
    {"r", "R", 0x0010U, k::kE, k::kR, p::kRightShoulder, kUnbound, 0},
    {"select", "Select", 0x2000U, k::kRShift, k::kTab, p::kBack, kUnbound, 0},
    {"start", "Start", 0x1000U, k::kReturn, k::kKpEnter, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kGbButtons[] = {
    DIR_UP(1U << 6U),
    DIR_DOWN(1U << 7U),
    DIR_LEFT(1U << 5U),
    DIR_RIGHT(1U << 4U),
    {"a", "A", 1U << 0U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"b", "B", 1U << 1U, k::kX, k::kK, p::kWest, kUnbound, 0},
    {"select", "Select", 1U << 2U, k::kBackspace, k::kRShift, p::kBack, kUnbound, 0},
    {"start", "Start", 1U << 3U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kGbaButtons[] = {
    DIR_UP(1U << 6U),
    DIR_DOWN(1U << 7U),
    DIR_LEFT(1U << 5U),
    DIR_RIGHT(1U << 4U),
    {"a", "A", 1U << 0U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"b", "B", 1U << 1U, k::kX, k::kK, p::kWest, kUnbound, 0},
    {"l", "L", 1U << 9U, k::kQ, k::kU, p::kLeftShoulder, kUnbound, 0},
    {"r", "R", 1U << 8U, k::kE, k::kI, p::kRightShoulder, kUnbound, 0},
    {"select", "Select", 1U << 2U, k::kBackspace, k::kRShift, p::kBack, kUnbound, 0},
    {"start", "Start", 1U << 3U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

// SMS and PCE drive a struct of bools rather than a hardware mask; these bits are this
// layer's own and each frontend fans them back out into its own struct.
constexpr ButtonDesc kSmsButtons[] = {
    DIR_UP(1U << 0U),
    DIR_DOWN(1U << 1U),
    DIR_LEFT(1U << 2U),
    DIR_RIGHT(1U << 3U),
    {"button1", "1", 1U << 4U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"button2", "2", 1U << 5U, k::kX, k::kK, p::kEast, kUnbound, 0},
    {"start", "Start / Pause", 1U << 6U, k::kReturn, k::kSpace, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kPceButtons[] = {
    DIR_UP(1U << 0U),
    DIR_DOWN(1U << 1U),
    DIR_LEFT(1U << 2U),
    DIR_RIGHT(1U << 3U),
    {"button1", "I", 1U << 4U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"button2", "II", 1U << 5U, k::kX, k::kK, p::kEast, kUnbound, 0},
    {"select", "Select", 1U << 6U, k::kRShift, k::kTab, p::kBack, kUnbound, 0},
    {"run", "Run", 1U << 7U, k::kReturn, k::kSpace, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kMdButtons[] = {
    DIR_UP(1U << 0U),
    DIR_DOWN(1U << 1U),
    DIR_LEFT(1U << 2U),
    DIR_RIGHT(1U << 3U),
    {"a", "A", 1U << 6U, k::kZ, k::kJ, p::kWest, kUnbound, 0},
    {"b", "B", 1U << 4U, k::kX, k::kK, p::kSouth, kUnbound, 0},
    {"c", "C", 1U << 5U, k::kC, k::kL, p::kEast, kUnbound, 0},
    {"x", "X", 1U << 10U, k::kQ, k::kU, p::kLeftShoulder, kUnbound, 0},
    {"y", "Y", 1U << 9U, k::kE, k::kI, p::kNorth, kUnbound, 0},
    {"z", "Z", 1U << 8U, k::kR, kUnbound, p::kRightShoulder, kUnbound, 0},
    {"mode", "Mode", 1U << 11U, k::kRShift, k::kBackspace, p::kBack, kUnbound, 0},
    {"start", "Start", 1U << 7U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kNdsButtons[] = {
    DIR_UP(1U << 6U),
    DIR_DOWN(1U << 7U),
    DIR_LEFT(1U << 5U),
    DIR_RIGHT(1U << 4U),
    {"a", "A", 1U << 0U, k::kX, k::kJ, p::kEast, kUnbound, 0},
    {"b", "B", 1U << 1U, k::kZ, k::kK, p::kSouth, kUnbound, 0},
    {"x", "X", 1U << 10U, k::kV, k::kI, p::kNorth, kUnbound, 0},
    {"y", "Y", 1U << 11U, k::kC, k::kL, p::kWest, kUnbound, 0},
    {"l", "L", 1U << 9U, k::kQ, k::kU, p::kLeftShoulder, kUnbound, 0},
    {"r", "R", 1U << 8U, k::kE, kUnbound, p::kRightShoulder, kUnbound, 0},
    {"select", "Select", 1U << 2U, k::kRShift, k::kBackspace, p::kBack, kUnbound, 0},
    {"start", "Start", 1U << 3U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

// PSP bits are the hardware's own (psp/hle.h). Its frontend bound the d-pad to the
// arrows only, because WASD drove the analog stick; that stays the frontend's job.
constexpr ButtonDesc kPspButtons[] = {
    {"up", "Up", 0x0010U, k::kUp, kUnbound, p::kDpadUp, kUnbound, 0},
    {"down", "Down", 0x0040U, k::kDown, kUnbound, p::kDpadDown, kUnbound, 0},
    {"left", "Left", 0x0080U, k::kLeft, kUnbound, p::kDpadLeft, kUnbound, 0},
    {"right", "Right", 0x0020U, k::kRight, kUnbound, p::kDpadRight, kUnbound, 0},
    {"cross", "Cross", 0x4000U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"circle", "Circle", 0x2000U, k::kX, k::kK, p::kEast, kUnbound, 0},
    {"square", "Square", 0x8000U, k::kA, k::kU, p::kWest, kUnbound, 0},
    {"triangle", "Triangle", 0x1000U, k::kS, k::kI, p::kNorth, kUnbound, 0},
    {"l", "L", 0x0100U, k::kQ, kUnbound, p::kLeftShoulder, kUnbound, 0},
    {"r", "R", 0x0200U, k::kE, kUnbound, p::kRightShoulder, kUnbound, 0},
    {"select", "Select", 0x0001U, k::kRShift, k::kBackspace, p::kBack, kUnbound, 0},
    {"start", "Start", 0x0008U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

constexpr ButtonDesc kPs1Buttons[] = {
    DIR_UP(1U << 4U),
    DIR_DOWN(1U << 6U),
    DIR_LEFT(1U << 7U),
    DIR_RIGHT(1U << 5U),
    {"cross", "Cross", 1U << 14U, k::kZ, k::kJ, p::kSouth, kUnbound, 0},
    {"circle", "Circle", 1U << 13U, k::kX, k::kK, p::kEast, kUnbound, 0},
    {"square", "Square", 1U << 15U, k::kC, k::kU, p::kWest, kUnbound, 0},
    {"triangle", "Triangle", 1U << 12U, k::kV, k::kI, p::kNorth, kUnbound, 0},
    {"l1", "L1", 1U << 10U, k::kQ, kUnbound, p::kLeftShoulder, kUnbound, 0},
    {"r1", "R1", 1U << 11U, k::kE, kUnbound, p::kRightShoulder, kUnbound, 0},
    {"l2", "L2", 1U << 8U, k::k1, kUnbound, kUnbound, ax::kLeftTrigger, 1},
    {"r2", "R2", 1U << 9U, k::k3, kUnbound, kUnbound, ax::kRightTrigger, 1},
    {"select", "Select", 1U << 0U, k::kRShift, k::kBackspace, p::kBack, kUnbound, 0},
    {"start", "Start", 1U << 3U, k::kReturn, kUnbound, p::kStart, kUnbound, 0},
};

#undef DIR_UP
#undef DIR_DOWN
#undef DIR_LEFT
#undef DIR_RIGHT

template <size_t N>
constexpr ConsoleButtons make(const char* id, const ButtonDesc (&tbl)[N]) {
    return ConsoleButtons{id, tbl, N};
}

constexpr ConsoleButtons kConsoles[] = {
    make("nes", kNesButtons), make("snes", kSnesButtons), make("gb", kGbButtons),
    make("gba", kGbaButtons), make("sms", kSmsButtons),   make("pce", kPceButtons),
    make("md", kMdButtons),   make("nds", kNdsButtons),   make("psp", kPspButtons),
    make("ps1", kPs1Buttons),
};

}  // namespace

const ConsoleButtons* console_buttons(std::string_view console_id) noexcept {
    for (const auto& c : kConsoles) {
        if (console_id == c.console_id) {
            return &c;
        }
    }
    return nullptr;
}

bool axis_active(int16_t value, int dir, int16_t dead_zone) noexcept {
    if (dir == 0) {
        return false;
    }
    const int32_t zone = dead_zone < 0 ? static_cast<int32_t>(-dead_zone) : dead_zone;
    return dir > 0 ? static_cast<int32_t>(value) >= zone : static_cast<int32_t>(value) <= -zone;
}

InputMap::InputMap(const ConsoleButtons& console) : console_(&console), bindings_(console.count) {
    reset_to_defaults();
}

void InputMap::reset_to_defaults() noexcept {
    for (size_t i = 0; i < bindings_.size(); ++i) {
        const ButtonDesc& d = console_->buttons[i];
        bindings_[i] = Binding{d.default_key, d.default_alt_key, d.default_pad_button,
                               d.default_axis, d.default_axis_dir};
    }
}

void InputMap::bind_key(size_t i, int scancode) noexcept {
    if (i >= bindings_.size() || scancode == kUnbound) {
        return;
    }
    for (auto& b : bindings_) {
        if (b.key == scancode) {
            b.key = kUnbound;
        }
        if (b.alt_key == scancode) {
            b.alt_key = kUnbound;
        }
    }
    bindings_[i].key = scancode;
}

void InputMap::bind_pad_button(size_t i, int pad_button) noexcept {
    if (i >= bindings_.size() || pad_button == kUnbound) {
        return;
    }
    for (auto& b : bindings_) {
        if (b.pad_button == pad_button) {
            b.pad_button = kUnbound;
        }
    }
    bindings_[i].pad_button = pad_button;
}

void InputMap::bind_axis(size_t i, int axis_index, int dir) noexcept {
    if (i >= bindings_.size() || axis_index == kUnbound || dir == 0) {
        return;
    }
    for (auto& b : bindings_) {
        if (b.axis == axis_index && b.axis_dir == dir) {
            b.axis = kUnbound;
            b.axis_dir = 0;
        }
    }
    bindings_[i].axis = axis_index;
    bindings_[i].axis_dir = dir;
}

uint32_t InputMap::poll(const DeviceState& dev) const noexcept {
    uint32_t mask = 0U;
    for (size_t i = 0; i < bindings_.size(); ++i) {
        const Binding& b = bindings_[i];
        bool down = false;
        if (dev.keys) {
            if (b.key >= 0 && static_cast<size_t>(b.key) < dev.key_count && dev.keys[b.key]) {
                down = true;
            }
            if (!down && b.alt_key >= 0 && static_cast<size_t>(b.alt_key) < dev.key_count &&
                dev.keys[b.alt_key]) {
                down = true;
            }
        }
        if (!down && dev.pad_buttons && b.pad_button >= 0 &&
            static_cast<size_t>(b.pad_button) < dev.pad_button_count &&
            dev.pad_buttons[b.pad_button]) {
            down = true;
        }
        if (!down && dev.axes && b.axis >= 0 && static_cast<size_t>(b.axis) < dev.axis_count &&
            axis_active(dev.axes[b.axis], b.axis_dir, dev.dead_zone)) {
            down = true;
        }
        if (down) {
            mask |= console_->buttons[i].mask;
        }
    }
    return mask;
}

std::string InputMap::to_toml() const {
    std::ostringstream out;
    out << "# DragonRecomp per-game control bindings.\n";
    out << "# key / alt_key are SDL scancodes, pad is an SDL gamepad button, axis is an SDL\n";
    out << "# gamepad axis and axis_dir its direction (-1 or 1). -1 means unbound.\n";
    out << "console = \"" << console_->console_id << "\"\n";
    for (size_t i = 0; i < bindings_.size(); ++i) {
        const Binding& b = bindings_[i];
        out << "\n[" << console_->buttons[i].id << "]\n";
        out << "key = " << b.key << "\n";
        out << "alt_key = " << b.alt_key << "\n";
        out << "pad = " << b.pad_button << "\n";
        out << "axis = " << b.axis << "\n";
        out << "axis_dir = " << b.axis_dir << "\n";
    }
    return out.str();
}

bool InputMap::from_toml(std::string_view text) {
    toml::table tbl;
    try {
        tbl = toml::parse(text);
    } catch (const toml::parse_error&) {
        return false;
    }
    if (const auto* id = tbl["console"].as_string();
        id != nullptr && id->get() != console_->console_id) {
        return false;  // bindings for another console
    }
    for (size_t i = 0; i < bindings_.size(); ++i) {
        const auto* sub = tbl[console_->buttons[i].id].as_table();
        if (sub == nullptr) {
            continue;
        }
        Binding& b = bindings_[i];
        const auto read = [sub](const char* name, int fallback) {
            const auto v = (*sub)[name].value<int64_t>();
            return v ? static_cast<int>(*v) : fallback;
        };
        b.key = read("key", b.key);
        b.alt_key = read("alt_key", b.alt_key);
        b.pad_button = read("pad", b.pad_button);
        b.axis = read("axis", b.axis);
        b.axis_dir = std::clamp(read("axis_dir", b.axis_dir), -1, 1);
    }
    return true;
}

bool InputMap::load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    return from_toml(buf.str());
}

bool InputMap::save(const std::filesystem::path& path) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << to_toml();
    return out.good();
}

std::filesystem::path InputMap::path_for_rom(const std::filesystem::path& rom_path) {
    auto p = rom_path;
    p.replace_extension(".controls.toml");
    return p;
}

}  // namespace dragon::input
