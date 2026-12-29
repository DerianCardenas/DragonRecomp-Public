#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include "nds/bus.h"
#include "nds/frontend.h"
#include "nds/interpreter.h"
#include "nds/runtime.h"

using namespace dragon::nds;

namespace {

void test_armv5te_clz_qadd_dsp_and_cp15() {
    std::printf("Running test_armv5te_clz_qadd_dsp_and_cp15...\n");
    Bus bus;
    NdsCpuState arm9{}, arm7{};
    bus.reset(arm9, arm7);

    // Place ARM9 code at 0x02000000:
    // 0: MOV R0, #0x00100000  (E3A00601)
    // 4: CLZ R1, R0           (E16F1F10) -> R1 = 11
    // 8: MOV R2, #0x7F000000  (E3A0247F)
    // C: QADD R3, R2, R2      (E1023052) -> R3 = 0x7FFFFFFF, Q=1
    // 10: SMULBB R4, R5, R6   (E1640685) -> R4 = (int16)R5 * (int16)R6
    // 14: MRC p15, 0, R7, c0, c0, 0 (EE107F10) -> R7 = 0x41059461
    const uint32_t code[] = {
        0xE3A00601U,  // MOV R0, #0x00100000
        0xE16F1F10U,  // CLZ R1, R0
        0xE3A0247FU,  // MOV R2, #0x7F000000
        0xE1023052U,  // QADD R3, R2, R2
        0xE1640685U,  // SMULBB R4, R5, R6
        0xEE107F10U,  // MRC p15, 0, R7, c0, c0, 0
    };
    for (size_t i = 0; i < sizeof(code) / 4U; ++i) {
        bus.arm9_write32(0x02000000U + static_cast<uint32_t>(i * 4U), code[i], &arm9);
    }
    arm9.r[5] = 0x0000FFF6U;  // -10 in low halfword
    arm9.r[6] = 0x00000007U;  // +7 in low halfword
    arm9.r[15] = 0x02000000U;

    for (int i = 0; i < 6; ++i) {
        cpu_step(arm9, bus);
    }

    assert(arm9.r[0] == 0x00100000U);
    assert(arm9.r[1] == 11U);
    assert(arm9.r[3] == 0x7FFFFFFFU);
    assert(arm9.q == 1U);
    assert(static_cast<int32_t>(arm9.r[4]) == -70);
    assert(arm9.r[7] == 0x41059461U);

    // An oversized CP15 TCM exponent must be rejected without a 32-bit shift
    // wrapping the configured size to zero.
    const uint32_t dtcm_before = arm9.dtcm_size;
    const uint32_t itcm_before = arm9.itcm_size;
    nds_cp15_write(&arm9, 9U, 1U, 0U, 0x027C0000U | (23U << 1U));
    nds_cp15_write(&arm9, 9U, 1U, 1U, (23U << 1U));
    assert(arm9.dtcm_size == dtcm_before && arm9.dtcm_size != 0U);
    assert(arm9.itcm_size == itcm_before && arm9.itcm_size != 0U);
    std::printf("  passed!\n");
}

void test_ipc_fifo_and_math_hw() {
    std::printf("Running test_ipc_fifo_and_math_hw...\n");
    Bus bus;
    NdsCpuState arm9{}, arm7{};
    bus.reset(arm9, arm7);

    // Enable IPC FIFO on both ARM9 and ARM7
    bus.arm9_write16(0x04000184U, 0x8400U, &arm9);
    bus.arm7_write16(0x04000184U, 0x8400U);

    // ARM9 -> ARM7
    bus.arm9_write32(0x04000188U, 0xDEADBEEFU, &arm9);
    assert((bus.arm7_if() & kIrqIpcRecvNotEmpty) != 0U);
    assert(bus.arm7_read32(0x04100000U) == 0xDEADBEEFU);

    // ARM7 -> ARM9
    bus.arm7_write32(0x04000188U, 0xCAFEBABEU);
    assert((bus.arm9_if() & kIrqIpcRecvNotEmpty) != 0U);
    assert(bus.arm9_read32(0x04100000U, &arm9) == 0xCAFEBABEU);

    // Hardware Divider (32/32): -100 / 7 = -14 rem -2
    bus.arm9_write32(0x04000280U, 0U, &arm9);
    bus.arm9_write32(0x04000290U, static_cast<uint32_t>(-100), &arm9);
    bus.arm9_write32(0x04000298U, 7U, &arm9);
    assert(static_cast<int32_t>(bus.arm9_read32(0x040002A0U, &arm9)) == -14);
    assert(static_cast<int32_t>(bus.arm9_read32(0x040002A8U, &arm9)) == -2);

    // Hardware Sqrt (32-bit): sqrt(144) == 12
    bus.arm9_write32(0x040002B0U, 0U, &arm9);
    bus.arm9_write32(0x040002B8U, 144U, &arm9);
    assert(bus.arm9_read32(0x040002B4U, &arm9) == 12U);
    std::printf("  passed!\n");
}

void test_touchscreen_spi_and_swi_hle() {
    std::printf("Running test_touchscreen_spi_and_swi_hle...\n");
    Bus bus;
    NdsCpuState arm9{}, arm7{};
    bus.reset(arm9, arm7);

    // Touch at (128, 96)
    bus.set_touch(true, 128U, 96U);
    const uint16_t extkey = static_cast<uint16_t>(bus.arm7_read32(0x04000134U) >> 16U);
    assert((extkey & 0x0040U) == 0U);  // Pen down active-low

    // Select TSC2046 (dev = 2, enable = bit 15, hold = bit 11)
    bus.arm7_write16(0x040001C0U, 0x8A00U);
    bus.arm7_write8(0x040001C2U, 0xD0U);  // Channel 5 = X
    bus.arm7_write8(0x040001C2U, 0x00U);
    const uint8_t hi = static_cast<uint8_t>(bus.arm7_read16(0x040001C2U));
    bus.arm7_write8(0x040001C2U, 0x00U);
    const uint8_t lo = static_cast<uint8_t>(bus.arm7_read16(0x040001C2U));
    const uint16_t adc_x = static_cast<uint16_t>(((hi << 8U) | lo) >> 3U);
    assert(adc_x == (128U << 4U));

    // SWI Div & Sqrt
    arm9.r[0] = 1000U;
    arm9.r[1] = 30U;
    cpu_handle_swi(arm9, bus, 0x09U);
    assert(arm9.r[0] == 33U && arm9.r[1] == 10U);
    arm9.r[0] = 625U;
    cpu_handle_swi(arm9, bus, 0x0DU);
    assert(arm9.r[0] == 25U);
    std::printf("  passed!\n");
}

void test_dynamic_arm9_call_runs_until_lr() {
    std::printf("Running test_dynamic_arm9_call_runs_until_lr...\n");
    Bus bus;
    NdsCpuState arm9{}, arm7{};
    bus.reset(arm9, arm7);

    constexpr uint32_t caller = 0x02000000U;
    constexpr uint32_t return_pc = caller + 4U;
    constexpr uint32_t callee = 0x02000010U;
    bus.arm9_write32(caller, 0xEB000002U, &arm9);  // BL callee
    bus.arm9_write32(callee, 0xE3A0002AU, &arm9);  // MOV R0, #42
    bus.arm9_write32(callee + 4U, 0xE12FFF1EU, &arm9);  // BX LR

    arm9.r[14] = return_pc;
    nds_runtime_dispatch(&arm9, callee, caller);
    assert(arm9.r[0] == 42U);
    assert(arm9.r[15] == return_pc);
    assert(arm9.thumb == 0U);
    std::printf("  passed!\n");
}

void test_optional_real_nds_rom_one_frame() {
    const char* rom = std::getenv("DRAGON_TEST_NDS_ROM");
    if (!rom || !*rom)
        return;
    std::printf("Running test_optional_real_nds_rom_one_frame...\n");
    Bus bus;
    std::string err;
    assert(bus.load_rom(rom, &err));
    NdsCpuState arm9{}, arm7{};
    bus.reset(arm9, arm7);
    const uint64_t before = bus.frame_count();
    run_frame(arm9, arm7, bus);
    assert(bus.frame_count() > before);
    std::printf("  passed!\n");
}

}  // namespace

namespace {

// Fails the test binary; unlike assert() it also fires in release builds.
void verify_require(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "verify test failed: %s\n", what);
        std::abort();
    }
}

std::filesystem::path write_verify_rom(const char* name, const std::vector<uint8_t>& rom) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    verify_require(out.good(), "write ROM");
    return path;
}

uint8_t g_verify_corruption = 0;

// Plays the part of the recompiled code; a non-zero corruption makes it diverge.
void verify_stand_in(NdsCpuState* cpu) {
    auto* bus = static_cast<Bus*>(cpu->bus);
    cpu_step(*cpu, *bus);
    if (g_verify_corruption != 0U) {
        bus->arm9_write8(0x02100000U, g_verify_corruption);
    }
}

void test_verify_mode() {
    std::vector<uint8_t> rom(0x400, 0x00);
    const auto word = [&rom](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i)
            rom[at + i] = static_cast<uint8_t>(value >> (i * 8));
    };
    // ARM9 and ARM7 binaries: one "B ." each.
    word(0x20, 0x200);
    word(0x24, 0x02000000);
    word(0x28, 0x02000000);
    word(0x2C, 4);
    word(0x30, 0x204);
    word(0x34, 0x02380000);
    word(0x38, 0x02380000);
    word(0x3C, 4);
    word(0x200, 0xEAFFFFFE);
    word(0x204, 0xEAFFFFFE);
    RunnerOptions opts;
    opts.rom_path = write_verify_rom("dragon_nds_verify.nds", rom);
    opts.headless_frames = 3;
    opts.verify = true;
    verify_require(run_nds_app(opts) == 1, "no recompiled code");

    static const NdsRecompFuncEntry table[] = {{0x02000000U, 0, verify_stand_in}};
    verify_require(run_nds_app(opts, table, 1) == 0, "identical runs");
    g_verify_corruption = 1;
    verify_require(run_nds_app(opts, table, 1) == 1, "diverging RAM");
    std::filesystem::remove(opts.rom_path);
}

}  // namespace

int main() {
    test_verify_mode();
    test_armv5te_clz_qadd_dsp_and_cp15();
    test_ipc_fifo_and_math_hw();
    test_touchscreen_spi_and_swi_hle();
    test_dynamic_arm9_call_runs_until_lr();
    test_optional_real_nds_rom_one_frame();
    std::printf("All NDS CPU/Bus/IPC unit tests passed!\n");
    return 0;
}
