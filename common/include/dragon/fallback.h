#pragma once

// The one `FALLBACK` diagnostic line shared by the 10 runtimes and by Studio's
// auto-learner (Spec 008, task 2.1):
//
//   FALLBACK bank=BB addr=$XXXX from=$XXXX [mode=MM]       banked address space
//   FALLBACK addr=$XXXXXXXX from=$XXXXXXXX [mode=MM]       linear address space
//
// `from` widens past four digits when the CPU needs it (SNES 24-bit callers).

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace dragon {

struct FallbackRecord {
    uint32_t addr = 0;
    uint32_t from = 0;
    int32_t bank = -1;  // -1: linear address space
    int32_t mode = -1;  // -1: the CPU has a single decode mode
};

inline constexpr size_t kFallbackLineMax = 64U;

// Writes the canonical line (no trailing newline) and returns its length.
size_t format_fallback(char* out, size_t size, const FallbackRecord& rec) noexcept;

// Emits the canonical line on stderr and flushes, so a game that hangs right
// afterwards still leaves the address behind for Studio.
void print_fallback(const FallbackRecord& rec) noexcept;

// Parses a line holding a `FALLBACK` record. Also accepts the pre-Spec-008
// spellings (`addr=$BB:XXXX`, `bank=$BB`) so game binaries built before the
// format was unified keep teaching Studio.
bool parse_fallback(std::string_view line, FallbackRecord& out) noexcept;

// Fixed-capacity set of the targets already reported by one runtime. The table
// is allocated once on construction; insert() never allocates.
class FallbackLog {
public:
    FallbackLog();

    // Returns true the first time a (bank, addr, mode) target is seen. Once the
    // table is full every new target reports false.
    bool insert(uint32_t addr, int32_t bank = -1, int32_t mode = -1) noexcept;

    // Number of distinct targets recorded.
    uint32_t count() const noexcept { return count_; }

    void reset() noexcept;

private:
    static constexpr uint32_t kSlots = 8192U;  // power of two
    static constexpr uint32_t kMaxEntries = kSlots / 2U;

    std::vector<uint64_t> slots_;
    uint32_t count_ = 0;
};

}  // namespace dragon
