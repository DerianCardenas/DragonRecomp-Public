#pragma once

// Lock-step verification (`--verify`): the recompiled program and the
// interpreter run the same frames on two machines, then guest memory is
// compared (specs/003-ci-e2e-verificacion/adr-008-contrato-e2e-tres-niveles.md).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

namespace dragon {

// `MemoryRegion::base` for a block with no single guest address (a host-side
// framebuffer, or RAM banked into one window). Such a region is always
// compared whole.
inline constexpr uint32_t kUnmappedRegion = 0xFFFFFFFFU;

// A block of guest state owned by one of the two machines.
struct MemoryRegion {
    const char* name = "";
    const uint8_t* data = nullptr;
    size_t size = 0;
    uint32_t base = kUnmappedRegion;  // guest address of data[0]
};

template <typename T>
MemoryRegion memory_region(const char* name, const T* data, size_t count) noexcept {
    return {name, reinterpret_cast<const uint8_t*>(data), count * sizeof(T), kUnmappedRegion};
}

template <typename Container>
MemoryRegion memory_region(const char* name, const Container& c) noexcept {
    return memory_region(name, std::data(c), std::size(c));
}

template <typename T>
MemoryRegion memory_region_at(uint32_t base, const char* name, const T* data,
                              size_t count) noexcept {
    return {name, reinterpret_cast<const uint8_t*>(data), count * sizeof(T), base};
}

template <typename Container>
MemoryRegion memory_region_at(uint32_t base, const char* name, const Container& c) noexcept {
    return memory_region_at(base, name, std::data(c), std::size(c));
}

inline constexpr uint64_t kDefaultVerifyFrames = 180;

// Guest addresses `[lo, hi)` that the stack has occupied but no longer owns.
//
// A block recompiler services interrupts at block granularity, so the two
// machines reach the end of the run having nested interrupts to slightly
// different depths. What that leaves behind below the live stack top is dead
// scratch: no guest instruction can read it before overwriting it, and
// comparing it reports a divergence where the architectural state agrees.
// `hi` is the *shallower-stacked* machine's stack pointer, i.e. the higher of
// the two: only bytes at or above both stack pointers are live on both sides
// and get compared. What lies between the two pointers belongs to one
// machine's pending frames and is the other's scratch, so it is not comparable
// either way. `lo` is the deepest address either stack reached, so game data
// the stack never covered is still compared.
struct DeadStack {
    uint32_t lo = 0;
    uint32_t hi = 0;  // lo == hi: nothing is skipped
};

// Prints the outcome and returns the process exit code. Interpreter fallbacks
// above `max_fallbacks` fail the run: the recompiled side would then be testing
// the interpreter against itself.
inline int report_verify(const std::vector<MemoryRegion>& recompiled,
                         const std::vector<MemoryRegion>& interpreter, uint64_t frames,
                         uint64_t fallbacks, uint64_t max_fallbacks,
                         const DeadStack& dead_stack = {}) {
    if (fallbacks > max_fallbacks) {
        std::fprintf(stderr,
                     "verify error: %llu interpreter fallbacks (%llu allowed, see "
                     "--max-fallbacks)\n",
                     static_cast<unsigned long long>(fallbacks),
                     static_cast<unsigned long long>(max_fallbacks));
        return 1;
    }
    if (recompiled.empty() || recompiled.size() != interpreter.size()) {
        std::fprintf(stderr, "verify error: nothing to compare\n");
        return 1;
    }
    size_t skipped = 0;
    for (size_t i = 0; i < recompiled.size(); ++i) {
        const MemoryRegion& a = recompiled[i];
        const MemoryRegion& b = interpreter[i];
        if (a.size != b.size) {
            std::fprintf(stderr, "verify error: %s differs in size\n", a.name);
            return 1;
        }
        if (a.size == 0 || std::memcmp(a.data, b.data, a.size) == 0) {
            continue;
        }
        const bool mapped = a.base != kUnmappedRegion && dead_stack.hi > dead_stack.lo;
        for (size_t at = 0; at < a.size; ++at) {
            if (a.data[at] == b.data[at]) {
                continue;
            }
            if (mapped) {
                const uint32_t addr = a.base + static_cast<uint32_t>(at);
                if (addr >= dead_stack.lo && addr < dead_stack.hi) {
                    ++skipped;
                    continue;
                }
            }
            std::fprintf(stderr, "verify error: %s mismatch at +0x%zX (recomp=%02X interp=%02X)\n",
                         a.name, at, a.data[at], b.data[at]);
            return 1;
        }
    }
    std::printf(
        "verify ok: %llu frames matched between recompiled and interpreter (%llu "
        "fallbacks",
        static_cast<unsigned long long>(frames), static_cast<unsigned long long>(fallbacks));
    if (skipped > 0) {
        std::printf(", %zu dead stack bytes at $%04X-$%04X skipped", skipped, dead_stack.lo,
                    dead_stack.hi - 1U);
    }
    std::printf(")\n");
    return 0;
}

}  // namespace dragon
