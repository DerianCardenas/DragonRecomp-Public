#pragma once

// The window and display flags every runtime takes (Spec 008, task 5.5). Free of
// SDL, so headless builds parse the same command line.

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace dragon {

// Consumes argv[i] (advancing `i` past its value) when it is one of the shared
// flags and `Options` has the matching field: --fullscreen, --crt/--scanlines,
// --no-aspect/--stretch, --state-slot/--slot N and --scale N.
template <typename Options>
bool parse_display_flag(int argc, char** argv, int& i, Options& opts) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if constexpr (requires { opts.fullscreen; }) {
        if (arg == "--fullscreen") {
            opts.fullscreen = true;
            return true;
        }
    }
    if constexpr (requires { opts.crt_filter; }) {
        if (arg == "--crt" || arg == "--scanlines") {
            opts.crt_filter = true;
            return true;
        }
    }
    if constexpr (requires { opts.aspect_ratio; }) {
        if (arg == "--no-aspect" || arg == "--stretch") {
            opts.aspect_ratio = false;
            return true;
        }
    }
    if constexpr (requires { opts.state_slot; }) {
        if ((arg == "--state-slot" || arg == "--slot") && has_value) {
            opts.state_slot = std::clamp(std::atoi(argv[++i]), 0, 9);
            return true;
        }
    }
    if constexpr (requires { opts.window_scale; }) {
        if (arg == "--scale" && has_value) {
            opts.window_scale = std::clamp(std::atoi(argv[++i]), 1, 8);
            return true;
        }
    } else if constexpr (requires { opts.scale; }) {
        if (arg == "--scale" && has_value) {
            opts.scale = std::clamp(std::atoi(argv[++i]), 1, 8);
            return true;
        }
    }
    return false;
}

}  // namespace dragon
