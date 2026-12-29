#include "nds/runtime.h"

#include <cstdio>

#include "nds/interpreter.h"

extern "C" {

uint8_t nds_bus_read8(NdsCpuState* cpu, uint32_t addr) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    return cpu->is_arm9 ? bus->arm9_read8(addr, cpu) : bus->arm7_read8(addr);
}

uint16_t nds_bus_read16(NdsCpuState* cpu, uint32_t addr) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    return cpu->is_arm9 ? bus->arm9_read16(addr, cpu) : bus->arm7_read16(addr);
}

uint32_t nds_bus_read32(NdsCpuState* cpu, uint32_t addr) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    return cpu->is_arm9 ? bus->arm9_read32(addr, cpu) : bus->arm7_read32(addr);
}

void nds_bus_write8(NdsCpuState* cpu, uint32_t addr, uint8_t value) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    if (cpu->is_arm9)
        bus->arm9_write8(addr, value, cpu);
    else
        bus->arm7_write8(addr, value);
}

void nds_bus_write16(NdsCpuState* cpu, uint32_t addr, uint16_t value) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    if (cpu->is_arm9)
        bus->arm9_write16(addr, value, cpu);
    else
        bus->arm7_write16(addr, value);
}

void nds_bus_write32(NdsCpuState* cpu, uint32_t addr, uint32_t value) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    if (cpu->is_arm9)
        bus->arm9_write32(addr, value, cpu);
    else
        bus->arm7_write32(addr, value);
}

uint32_t nds_cp15_read(NdsCpuState* cpu, uint32_t cn, uint32_t cm, uint32_t cp) {
    if (cn == 0U && cm == 0U && cp == 0U)
        return 0x41059461U;  // ARM946E-S Main ID
    if (cn == 0U && cm == 0U && cp == 1U)
        return 0x0F0D2112U;  // Cache Type
    if (cn == 0U && cm == 0U && cp == 2U)
        return 0x00140180U;  // TCM Size (32 KB ITCM, 16 KB DTCM)
    if (cn == 1U && cm == 0U && cp == 0U)
        return cpu->cp15_ctrl;
    if (cn == 9U && cm == 1U && cp == 0U)
        return cpu->cp15_dtcm_reg;
    if (cn == 9U && cm == 1U && cp == 1U)
        return cpu->cp15_itcm_reg;
    return 0U;
}

void nds_cp15_write(NdsCpuState* cpu, uint32_t cn, uint32_t cm, uint32_t cp, uint32_t value) {
    constexpr uint64_t kMaxDtcmSize = 16ULL * 1024ULL * 1024ULL;
    constexpr uint64_t kMaxItcmSize = 32ULL * 1024ULL * 1024ULL;
    if (cn == 1U && cm == 0U && cp == 0U) {
        cpu->cp15_ctrl = (cpu->cp15_ctrl & ~0x000FF085U) | (value & 0x000FF085U);
    } else if (cn == 7U && cm == 0U && cp == 4U) {
        // Wait For Interrupt
        cpu->halted = 1U;
    } else if (cn == 9U && cm == 1U && cp == 0U) {
        cpu->cp15_dtcm_reg = value;
        cpu->dtcm_base = value & 0xFFFFF000U;
        const uint32_t shift = (value >> 1U) & 0x1FU;
        const uint64_t size = 512ULL << shift;
        if (shift < 3U) {
            cpu->dtcm_size = 0x4000U;
        } else if (size <= kMaxDtcmSize) {
            cpu->dtcm_size = static_cast<uint32_t>(size);
        }
    } else if (cn == 9U && cm == 1U && cp == 1U) {
        cpu->cp15_itcm_reg = value;
        const uint32_t shift = (value >> 1U) & 0x1FU;
        const uint64_t size = 512ULL << shift;
        if (shift < 3U) {
            cpu->itcm_size = 0x8000U;
        } else if (size <= kMaxItcmSize) {
            cpu->itcm_size = static_cast<uint32_t>(size);
        }
    }
}

void nds_swi(NdsCpuState* cpu, uint8_t swi_num) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    dragon::nds::cpu_handle_swi(*cpu, *bus, swi_num);
}

void nds_dispatch_irq(NdsCpuState* cpu) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    dragon::nds::cpu_dispatch_irq(*cpu, *bus);
}

void nds_runtime_poll(NdsCpuState* cpu) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    if (!bus || !cpu->is_arm9)
        return;
    cpu->next_event = cpu->cycles + dragon::nds::Bus::kArm9CyclesPerLine;
    bus->sync_arm9_cycles(cpu->cycles, *cpu);
    if (bus->arm9_irq_pending() && !cpu->i_disable) {
        const uint32_t saved_pc = cpu->r[15];
        const uint8_t saved_thumb = cpu->thumb;
        dragon::nds::cpu_dispatch_irq(*cpu, *bus);
        // Run IRQ handler to completion (until trampoline 0xFFFF0020 restores interrupted PC)
        if (cpu->r[15] != saved_pc || cpu->i_disable != 0U) {
            for (int steps = 0; steps < 262144 && cpu->halted != 2U; ++steps) {
                dragon::nds::cpu_step(*cpu, *bus);
                if (cpu->r[15] == saved_pc && cpu->thumb == saved_thumb &&
                    (cpu->cpsr & NDS_CPSR_MODE_MASK) != NDS_MODE_IRQ) {
                    break;
                }
            }
        }
    }
}

uint32_t nds_runtime_step(NdsCpuState* cpu) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    return dragon::nds::cpu_step(*cpu, *bus);
}

void nds_runtime_dispatch(NdsCpuState* cpu, uint32_t target, uint32_t from_pc) {
    auto* bus = static_cast<dragon::nds::Bus*>(cpu->bus);
    const bool caller_thumb = cpu->thumb != 0U;
    const uint32_t caller_lr = cpu->r[14];
    const uint32_t caller_lr_pc = caller_lr & ~1U;
    const bool caller_lr_thumb = (caller_lr & 1U) != 0U;
    const bool target_thumb = (target & 1U) != 0U;
    cpu->thumb = static_cast<uint8_t>(target_thumb);
    cpu->r[15] = target_thumb ? (target & ~1U) : (target & ~3U);

    if (bus->recomp_mode()) {
        if (NdsRecompFunc fn = bus->lookup_recomp_function(cpu->r[15], cpu->thumb != 0U)) {
            fn(cpu);
            return;
        }
        bus->record_fallback(cpu->r[15], from_pc, cpu->thumb != 0U);
    }

    // Identify calls so dynamic code can be interpreted through its return.
    // BL/BLX immediate, BLX register, and Thumb BL/BLX use LR as the return token.
    bool is_call = false;
    if (caller_thumb) {
        const uint16_t first = bus->arm9_read16(from_pc, cpu);
        const uint16_t second = bus->arm9_read16(from_pc + 2U, cpu);
        is_call = (first & 0xF800U) == 0xF000U &&
                  ((second & 0xF800U) == 0xF800U || (second & 0xF800U) == 0xE800U);
    } else {
        const uint32_t insn = bus->arm9_read32(from_pc, cpu);
        const uint32_t cond = insn >> 28U;
        is_call = ((cond != 0xFU) && ((insn & 0x0E000000U) == 0x0A000000U) &&
                   ((insn & 0x01000000U) != 0U)) ||
                  ((cond == 0xFU) && ((insn & 0xFE000000U) == 0xFA000000U)) ||
                  ((insn & 0x0FFFFFF0U) == 0x012FFF30U);
    }
    // Target not compiled (overlay, ITCM, BLZ-decompressed code): interpret it
    // until the call's LR token is reached, the CPU halts, or execution hands
    // back to another compiled entry point.
    constexpr int kMaxSteps = 2000000;
    for (int i = 0; i < kMaxSteps && cpu->halted != 2U && !cpu->halted; ++i) {
        if (is_call && cpu->r[15] == caller_lr_pc && (cpu->thumb != 0U) == caller_lr_thumb)
            return;
        // Poll event queue periodically
        if ((i & 0x3FF) == 0U)
            bus->sync_arm9_cycles(cpu->cycles, *cpu);
        dragon::nds::cpu_step(*cpu, *bus);
        // If we have arrived at a compiled function, hand off to it
        if (bus->recomp_mode()) {
            if (NdsRecompFunc fn = bus->lookup_recomp_function(cpu->r[15], cpu->thumb != 0U)) {
                fn(cpu);
                if (is_call && cpu->r[15] == caller_lr_pc && (cpu->thumb != 0U) == caller_lr_thumb)
                    return;
                if (!is_call)
                    return;
            }
        }
    }
}

}  // extern "C"

namespace dragon::nds {

namespace {

// One iteration of the ARM9 run loop, shared by run_frame (stops at a frame
// boundary) and run_until_cycle (stops at an absolute cycle count) so the two
// stopping criteria can never execute a different step per iteration.
void run_frame_step(NdsCpuState& arm9, Bus& bus) noexcept {
    if (arm9.halted == 1U) {
        arm9.cycles += Bus::kArm9CyclesPerLine;
        bus.sync_arm9_cycles(arm9.cycles, arm9);
        if (bus.arm9_irq_pending() && !arm9.i_disable) {
            cpu_dispatch_irq(arm9, bus);
        }
        return;
    }

    if (bus.recomp_mode()) {
        if (NdsRecompFunc fn = bus.lookup_recomp_function(arm9.r[15], arm9.thumb != 0U)) {
            fn(&arm9);
            bus.sync_arm9_cycles(arm9.cycles, arm9);
            return;
        }
    }

    if (bus.arm9_irq_pending() && !arm9.i_disable) {
        cpu_dispatch_irq(arm9, bus);
    }

    // Run a burst of ARM9 instructions then sync ARM7 + scanline
    constexpr int kBurst = 64;
    for (int i = 0; i < kBurst && arm9.halted == 0U; ++i) {
        cpu_step(arm9, bus);
    }
    bus.sync_arm9_cycles(arm9.cycles, arm9);
}

}  // namespace

void run_frame(NdsCpuState& arm9, NdsCpuState& arm7, Bus& bus) noexcept {
    const uint64_t start_frame = bus.frame_count();
    while (bus.frame_count() == start_frame && arm9.halted != 2U) {
        run_frame_step(arm9, bus);
    }
    (void)arm7;
}

void run_until_cycle(NdsCpuState& arm9, NdsCpuState& arm7, Bus& bus,
                     uint64_t target_cycle) noexcept {
    // Used by --verify to align the interpreter to the exact cycle the
    // recompiled machine stopped at, instead of letting each machine stop at
    // its own, independently-timed frame boundary (bus.frame_count()). Two
    // machines executing identical code can still reach "frame N complete" a
    // few cycles apart; comparing them at that point can make an in-flight
    // per-frame counter/RNG (sampled mid-update) look like a divergence when
    // it is really just the same value sequence read one iteration earlier or
    // later (specs/003, Pokemon Mystery Dungeon: Blue Rescue Team +0xDF704).
    while (arm9.cycles < target_cycle && arm9.halted != 2U) {
        run_frame_step(arm9, bus);
    }
    (void)arm7;
}

}  // namespace dragon::nds
