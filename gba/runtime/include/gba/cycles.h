#pragma once

#include <cstdint>

// Instruction cycle costs shared by the interpreter (gba/runtime/src/interpreter.cpp)
// and the static recompiler's emitter (gba/recompiler/src/emitter.cpp). Both
// approximate the real ARM7TDMI's data-dependent timing (e.g. MUL/MLA take
// 1S+mI cycles, m depending on the multiplier's value) with flat constants;
// --verify lock-steps the two paths byte for byte, so what matters here is
// that they agree with each other, not just with real hardware. A constant
// defined once and used by both rules out the kind of drift that let the two
// paths silently disagree (see specs/003-ci-e2e-verificacion/tasks.md).

namespace dragon::gba {

// ARM MUL / MLA (format 4 in the ARM ISA table).
inline constexpr uint64_t kMulCycles = 3U;
// ARM UMULL / UMLAL / SMULL / SMLAL (multiply long).
inline constexpr uint64_t kMulLongCycles = 4U;

}  // namespace dragon::gba
