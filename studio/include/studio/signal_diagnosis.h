#pragma once

// Signal-based diagnosis (ADR-001, option 2). Runs the compiled game headless, once as
// built and once with --interp, and compares what each run actually did. Off unless
// DRAGON_SIGNAL_DIAGNOSIS=1 or Pipeline::set_signal_diagnosis(true).
// Audio is not a signal: the runners render no audio in headless mode.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace dragon::studio {

struct FrameSignals {
    bool valid = false;
    bool blank = false;  // (almost) a single colour
    uint64_t hash = 0;
};

// One headless configuration (recompiled or interpreter), sampled at two instants.
struct RunSignals {
    bool started = false;
    bool timed_out = false;
    int exit_code = -1;
    FrameSignals early;
    FrameSignals late;
    size_t fallbacks = 0;
};

enum class RunHealth {
    Ok,
    Crashed,  // did not start, failed or wrote no frame
    Hung,     // killed after the timeout
    Blank,    // both samples are a single colour
    Frozen,   // same picture at both instants
};

enum class SignalVerdict {
    NotReproduced,    // the recompiled build looks fine
    RecompiledFault,  // fails recompiled, fine interpreted
    SharedFault,      // fails the same way in both: not the recompiler
    Inconclusive,     // a frozen picture in both runs may just be a still screen
};

inline constexpr uint32_t kProbeEarlyFrames = 600U;
inline constexpr uint32_t kProbeLateFrames = 900U;

FrameSignals read_ppm_signals(const std::filesystem::path& ppm);
RunHealth classify_run(const RunSignals& run) noexcept;
SignalVerdict compare_runs(const RunSignals& recompiled, const RunSignals& interpreted) noexcept;
const char* run_health_name(RunHealth health) noexcept;  // Spanish, for the user

// Runs `binary --rom <rom> --headlessframes N --dump-ppm ...` at both instants inside
// `work_dir`, on a copy of the ROM so battery saves never land next to the original.
RunSignals probe_game(const std::filesystem::path& binary, const std::filesystem::path& rom,
                      const std::filesystem::path& work_dir, bool interpreter,
                      std::chrono::seconds timeout = std::chrono::seconds(30));

using GameProbe =
    std::function<RunSignals(const std::filesystem::path& binary, const std::filesystem::path& rom,
                             const std::filesystem::path& work_dir, bool interpreter)>;

}  // namespace dragon::studio
