#pragma once

#include "nds/bus.h"
#include "nds/cpu_state.h"

namespace dragon::nds {

void run_frame(NdsCpuState& arm9, NdsCpuState& arm7, Bus& bus) noexcept;

// Runs the ARM9 loop until arm9.cycles reaches target_cycle, ignoring frame
// boundaries. Used by --verify to catch the interpreter up to the exact cycle
// the recompiled machine stopped at (see run_until_cycle's definition).
void run_until_cycle(NdsCpuState& arm9, NdsCpuState& arm7, Bus& bus,
                     uint64_t target_cycle) noexcept;

}  // namespace dragon::nds
