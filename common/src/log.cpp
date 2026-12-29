#include "dragon/log.h"

#include <atomic>
#include <cstdio>

namespace dragon {

namespace {
// Atomic: Studio sets it from the UI thread while its workers log.
std::atomic<LogLevel> g_min_level{LogLevel::Info};
}  // namespace

void set_log_level(LogLevel min_level) {
    g_min_level.store(min_level, std::memory_order_relaxed);
}

LogLevel get_log_level() {
    return g_min_level.load(std::memory_order_relaxed);
}

void log(LogLevel level, std::string_view message) {
    if (static_cast<int>(level) < static_cast<int>(get_log_level())) {
        return;
    }
    static constexpr const char* kNames[] = {"DEBUG", "INFO", "WARN", "ERROR"};
    std::fprintf(stderr, "[%s] %.*s\n", kNames[static_cast<int>(level)],
                 static_cast<int>(message.size()), message.data());
}

}  // namespace dragon
