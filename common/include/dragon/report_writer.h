#pragma once

// Single writer for `generated/report.toml`, the per-game summary of the last
// recompilation (Spec 003 §3.5, Spec 008 task 2.2).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace dragon {

struct RecompReport {
    std::string generator;  // "smsrecomp", "psxrecomp", ...
    std::string platform;   // the [game].platform key
    std::string name;
    std::string sha1;
    bool interpreter_only = false;
    size_t functions = 0;
    size_t instructions = 0;
    // Platform-specific counters appended to [recompiler], in order.
    std::vector<std::pair<std::string, uint64_t>> counters;
};

std::string format_report(const RecompReport& report);

// Writes <out_dir>/report.toml, creating the directory. Throws on I/O failure.
void write_report(const std::filesystem::path& out_dir, const RecompReport& report);

}  // namespace dragon
