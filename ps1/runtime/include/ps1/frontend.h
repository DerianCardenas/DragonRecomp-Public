#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

#include "ps1/cpu_state.h"

namespace dragon::ps1 {

struct RunnerOptions {
    std::string window_title;
    std::string expected_sha1;
    std::filesystem::path rom_path;
    std::filesystem::path save_state_path;
    std::filesystem::path load_state_path;
    std::filesystem::path dump_ppm_path;
    int headless_frames = 0;
    int scale = 3;  // Default 960x720 (4:3)
    int state_slot = 0;
    bool fullscreen = false;
    bool aspect_ratio = true;
    bool crt_filter = false;
    bool recomp_mode = false;
    bool verify = false;         // lock-step recompiled vs interpreter
    uint64_t max_fallbacks = 0;  // tolerated by verify
    bool mute = false;
};

void parse_runner_args(int argc, char** argv, RunnerOptions& opts);

int run_ps1_app(const RunnerOptions& opts, const Ps1RecompFuncEntry* recomp_table = nullptr,
                size_t recomp_count = 0);

}  // namespace dragon::ps1
