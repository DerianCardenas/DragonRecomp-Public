#pragma once

#include <stdint.h>

// Shared Motorola 68000 cycle costs for the control-flow instructions that the
// recompiler emits inline instead of delegating to md_runtime_step().  Keeping
// them here is what makes the recompiled code and the interpreter agree under
// --verify: a single table, used by the emitter, the interpreter and the tests.
//
// JMP and JSR only *calculate* an effective address, they never fetch the
// operand, so they use the 68000's "jump effective address calculation times"
// table, not the data-fetch one.
// Source: M68000 Family Programmer's Reference Manual, tables 8-4/8-5
// (also https://problemkaputt.de/portar.htm#cpuinstructioncycletimes).

#ifdef __cplusplus
extern "C" {
#endif

// Extra cycles for a JMP/JSR effective-address calculation.
// mode/reg are the 3-bit fields of the opcode's lower six bits.
static inline uint32_t md_jump_ea_cycles(uint8_t mode, uint8_t reg) {
    switch (mode & 0x07U) {
        case 2U:
            return 0U;  // (An)
        case 5U:
            return 2U;  // (d16,An)
        case 6U:
            return 6U;  // (d8,An,Xn)
        case 7U:
            switch (reg & 0x07U) {
                case 0U:
                    return 2U;  // (xxx).W
                case 1U:
                    return 4U;  // (xxx).L
                case 2U:
                    return 2U;  // (d16,PC)
                case 3U:
                    return 6U;  // (d8,PC,Xn)
                default:
                    return 0U;
            }
        default:
            return 0U;
    }
}

// Total cycles for JMP <ea> (8 + jump EA calculation).
static inline uint32_t md_jmp_cycles(uint8_t mode, uint8_t reg) {
    return 8U + md_jump_ea_cycles(mode, reg);
}

// Total cycles for JSR <ea> (16 + jump EA calculation).
static inline uint32_t md_jsr_cycles(uint8_t mode, uint8_t reg) {
    return 16U + md_jump_ea_cycles(mode, reg);
}

// Advance the hardware-poll deadline on a fixed grid.
//
// Resetting it to `cycles + period` instead anchors the grid on the moment the
// poll actually ran, so any lateness compounds.  Recompiled code only polls at
// call sites and backward branches, so it is routinely later than the
// interpreter, which checks after every instruction: with a sliding deadline
// the two machines' whole VDP/interrupt schedules drift apart and --verify
// reports divergences that are really a slipped clock.
// A deadline that is not yet due is left alone: advancing it for a poll that
// came early would skip a grid slot and make the next real poll late. Same
// rule as advance_event() in sms/runtime/src/runtime.cpp.
static inline uint64_t md_advance_event(uint64_t next_event, uint64_t cycles, uint32_t period) {
    uint64_t next = next_event;
    while (next <= cycles) {
        next += period;
    }
    return next;
}

#define MD_CYCLES_BRA 10U  // BRA.B and BRA.W
#define MD_CYCLES_BSR 18U  // BSR.B and BSR.W
#define MD_CYCLES_RTS 16U
#define MD_CYCLES_RTE 20U

#ifdef __cplusplus
}  // extern "C"
#endif
