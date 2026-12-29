// DIV/TIMA under statically recompiled code.
//
// Recompiled C99 never calls `cpu_step`, so the only places that can advance
// the divider are `gb_runtime_poll` and the register accessors in
// `gb/runtime/src/runtime.cpp`. Reference:
// https://gbdev.io/pandocs/Timer_and_Divider_Registers.html

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "gb/cartridge.h"
#include "gb/interpreter.h"
#include "gb/runtime.h"

namespace {

using dragon::gb::Bus;
using dragon::gb::Cartridge;
using dragon::gb::cpu_init;

// A 32 KiB ROM-only cartridge: enough for the bus to leave flat-RAM mode.
Cartridge blank_cartridge() {
    Cartridge cart;
    cart.mbc = dragon::gb::MbcType::RomOnly;
    cart.rom_size = 32U * 1024U;
    cart.rom.assign(cart.rom_size, 0x00U);
    return cart;
}

struct Machine {
    Bus bus;
    CpuState cpu{};

    Machine() {
        bus.load_cartridge(blank_cartridge());
        cpu_init(cpu, &bus);
    }
};

// Recompiled code burns cycles and then polls; DIV must have moved on.
void test_poll_advances_div() {
    Machine m;
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x00U);

    m.cpu.cycles += 1024ULL;  // 1024 T-cycles = four DIV ticks (256 each)
    gb_runtime_poll(&m.cpu);
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x04U);

    m.cpu.cycles += 256ULL;
    gb_runtime_poll(&m.cpu);
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x05U);

    std::printf("test_poll_advances_div: PASS\n");
}

// Reading DIV must see the cycles burnt since the last poll, without one.
void test_div_read_syncs_without_poll() {
    Machine m;
    m.cpu.cycles += 512ULL;
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x02U);

    // Writing DIV resets it, and the reset must not be undone by a later sync.
    m.cpu.cycles += 256ULL;
    gb_bus_write(&m.cpu, 0xFF04U, 0x00U);
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x00U);
    gb_runtime_poll(&m.cpu);
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x00U);

    std::printf("test_div_read_syncs_without_poll: PASS\n");
}

// TIMA overflow must raise the timer interrupt from recompiled code too.
void test_tima_overflow_requests_interrupt() {
    Machine m;
    gb_bus_write(&m.cpu, 0xFF07U, 0x05U);  // TAC: enabled, 16 T-cycles per tick
    gb_bus_write(&m.cpu, 0xFF06U, 0x42U);  // TMA
    gb_bus_write(&m.cpu, 0xFF05U, 0xFFU);  // TIMA, one tick from overflow
    assert((m.bus.interrupt_flags() & 0x04U) == 0U);

    m.cpu.cycles += 16ULL;  // exactly one tick
    gb_runtime_poll(&m.cpu);

    assert((m.bus.interrupt_flags() & 0x04U) != 0U);
    assert(gb_bus_read(&m.cpu, 0xFF05U) == 0x42U);

    std::printf("test_tima_overflow_requests_interrupt: PASS\n");
}

// The interpreter must keep the same clock, so mixed runs stay consistent.
void test_interpreter_and_poll_share_the_clock() {
    Machine m;
    // NOPs at $0100 (4 T-cycles each) through the cartridge ROM.
    m.cpu.pc = 0x0100U;
    for (int i = 0; i < 64; ++i) {
        dragon::gb::cpu_step(m.cpu);
    }
    assert(m.cpu.cycles == 256ULL);
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x01U);

    m.cpu.cycles += 256ULL;  // as recompiled code would
    gb_runtime_poll(&m.cpu);
    assert(gb_bus_read(&m.cpu, 0xFF04U) == 0x02U);

    std::printf("test_interpreter_and_poll_share_the_clock: PASS\n");
}

}  // namespace

int main() {
    test_poll_advances_div();
    test_div_read_syncs_without_poll();
    test_tima_overflow_requests_interrupt();
    test_interpreter_and_poll_share_the_clock();
    std::printf("All GB timer tests passed!\n");
    return 0;
}
