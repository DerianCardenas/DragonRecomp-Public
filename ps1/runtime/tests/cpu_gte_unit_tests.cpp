#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include "ps1/frontend.h"
#include "ps1/gte.h"
#include "ps1/interpreter.h"
#include "ps1/runtime.h"

namespace {

using namespace dragon::ps1;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

uint32_t enc_r(uint8_t op, uint8_t rs, uint8_t rt, uint8_t rd, uint8_t sa, uint8_t funct) {
    return (static_cast<uint32_t>(op) << 26U) | (static_cast<uint32_t>(rs) << 21U) |
           (static_cast<uint32_t>(rt) << 16U) | (static_cast<uint32_t>(rd) << 11U) |
           (static_cast<uint32_t>(sa) << 6U) | static_cast<uint32_t>(funct);
}

uint32_t enc_i(uint8_t op, uint8_t rs, uint8_t rt, uint16_t imm) {
    return (static_cast<uint32_t>(op) << 26U) | (static_cast<uint32_t>(rs) << 21U) |
           (static_cast<uint32_t>(rt) << 16U) | static_cast<uint32_t>(imm);
}

void test_r3000a_and_dma_otc() {
    Ps1Runtime rt;
    const uint32_t base = 0x80010000U;
    const std::vector<uint32_t> code = {
        enc_i(0x09, 0, 4, 15),           // addiu $a0, $zero, 15
        enc_i(0x09, 0, 5, 27),           // addiu $a1, $zero, 27
        enc_r(0x00, 4, 5, 2, 0, 0x21),   // addu $v0, $a0, $a1 -> 42
        enc_r(0x00, 4, 5, 0, 0, 0x18),   // mult $a0, $a1 -> 405
        enc_r(0x00, 0, 0, 8, 0, 0x12),   // mflo $t0 -> 405
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // jr $ra -> halt at 0xBFC00000
        0U,                              // nop
    };
    for (size_t i = 0; i < code.size(); ++i) {
        rt.bus().write32(base + static_cast<uint32_t>(i) * 4U, code[i]);
    }
    rt.cpu().pc = base;
    rt.cpu().npc = base + 4U;
    rt.cpu().gpr[31] = 0xBFC00000U;

    Ps1Interpreter::run_slice(rt, rt.cpu(), 64);
    CHECK(rt.cpu().gpr[2] == 42U);
    CHECK(rt.cpu().gpr[8] == 405U);
    CHECK(rt.cpu().halted == 1U);

    // DMA Channel 6 OTC reverse linked list (4 entries starting at 0x8002000C)
    rt.bus().write32(0x1F8010E0U, 0x0002000CU);  // MADR
    rt.bus().write32(0x1F8010E4U, 4U);           // BCR = 4 words
    rt.bus().write32(0x1F8010E8U, 0x11000002U);  // CHCR trigger OTC
    CHECK(rt.bus().read32(0x8002000CU) == 0x00020008U);
    CHECK(rt.bus().read32(0x80020008U) == 0x00020004U);
    CHECK(rt.bus().read32(0x80020004U) == 0x00020000U);
    CHECK(rt.bus().read32(0x80020000U) == 0x00FFFFFFU);
}

void test_gte_rtps_nclip_avsz3() {
    Ps1Runtime rt;
    auto& cpu = rt.cpu();

    // Identity rotation matrix (4096 = 1.0 in 1.3.12 fixed point)
    Ps1Gte::write_ctrl(cpu, 0, 0x00001000U);  // R11=4096, R12=0
    Ps1Gte::write_ctrl(cpu, 1, 0x00000000U);  // R13=0, R21=0
    Ps1Gte::write_ctrl(cpu, 2, 0x00001000U);  // R22=4096, R23=0
    Ps1Gte::write_ctrl(cpu, 3, 0x00000000U);  // R31=0, R32=0
    Ps1Gte::write_ctrl(cpu, 4, 0x00001000U);  // R33=4096
    // Translation: TRX=0, TRY=0, TRZ=200
    Ps1Gte::write_ctrl(cpu, 5, 0U);
    Ps1Gte::write_ctrl(cpu, 6, 0U);
    Ps1Gte::write_ctrl(cpu, 7, 200U);
    // Screen center (160, 120) in 16.16 fixed point, H=200
    Ps1Gte::write_ctrl(cpu, 24, 160U << 16U);  // OFX
    Ps1Gte::write_ctrl(cpu, 25, 120U << 16U);  // OFY
    Ps1Gte::write_ctrl(cpu, 26, 200U);         // H
    Ps1Gte::write_ctrl(cpu, 29, 0x0555U);      // ZSF3 = 1/3 * 4096

    // Vertex V0 = (40, -20, 0) -> camera Z=200 -> SX = 160 + 40*(200/200) = 200, SY = 120 - 20 =
    // 100
    Ps1Gte::write_data(
        cpu, 0,
        static_cast<uint32_t>(40) | (static_cast<uint32_t>(static_cast<uint16_t>(-20)) << 16U));
    Ps1Gte::write_data(cpu, 1, 0U);
    Ps1Gte::execute_command(cpu, 0x4A180001U);  // RTPS (sf=1, lm=0)

    const uint32_t sxy2 = Ps1Gte::read_data(cpu, 14);
    const int16_t sx = static_cast<int16_t>(sxy2 & 0xFFFFU);
    const int16_t sy = static_cast<int16_t>(sxy2 >> 16U);
    CHECK(sx >= 199 && sx <= 201);
    CHECK(sy >= 99 && sy <= 101);
    CHECK(Ps1Gte::read_data(cpu, 19) == 200U);

    // NCLIP test: CW triangle (0,0), (10,0), (0,10) -> area = +100
    Ps1Gte::write_data(cpu, 12, 0x00000000U);   // SXY0 = (0,0)
    Ps1Gte::write_data(cpu, 13, 0x0000000AU);   // SXY1 = (10,0)
    Ps1Gte::write_data(cpu, 14, 0x000A0000U);   // SXY2 = (0,10)
    Ps1Gte::execute_command(cpu, 0x4A000006U);  // NCLIP
    CHECK(static_cast<int32_t>(Ps1Gte::read_data(cpu, 24)) == 100);

    // AVSZ3 test
    Ps1Gte::write_data(cpu, 17, 300U);
    Ps1Gte::write_data(cpu, 18, 300U);
    Ps1Gte::write_data(cpu, 19, 300U);
    Ps1Gte::execute_command(cpu, 0x4A00002DU);  // AVSZ3
    CHECK(Ps1Gte::read_data(cpu, 7) >= 299U && Ps1Gte::read_data(cpu, 7) <= 300U);

    // LZCS/LZCR test
    Ps1Gte::write_data(cpu, 30, 0x000000FFU);
    CHECK(Ps1Gte::read_data(cpu, 31) == 24U);
}

void test_save_state_roundtrip() {
    Ps1Runtime rt;
    rt.cpu().gpr[5] = 0x13572468U;
    rt.bus().write32(0x80030000U, 0xDEADBEEFU);
    const auto path = std::filesystem::temp_directory_path() / "dragon_ps1_state.drst";
    CHECK(rt.save_state(path));

    Ps1Runtime rt2;
    CHECK(rt2.load_state(path));
    CHECK(rt2.cpu().gpr[5] == 0x13572468U);
    CHECK(rt2.bus().read32(0x80030000U) == 0xDEADBEEFU);
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void test_save_state_truncated_and_corrupt_load_is_non_destructive() {
    Ps1Runtime rt;
    rt.cpu().gpr[5] = 0x13572468U;
    rt.bus().write32(0x80030000U, 0xDEADBEEFU);
    const auto path = std::filesystem::temp_directory_path() / "dragon_ps1_state_trunc.drst";
    CHECK(rt.save_state(path));

    // Truncated file: load must fail and must not touch live state.
    {
        std::vector<uint8_t> bytes;
        {
            std::ifstream in(path, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const auto trunc_path = std::filesystem::temp_directory_path() / "dragon_ps1_state_trunc_half.drst";
        {
            std::ofstream out(trunc_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size() / 2U));
        }
        Ps1Runtime victim;
        victim.cpu().gpr[5] = 0x11111111U;
        CHECK(!victim.load_state(trunc_path));
        CHECK(victim.cpu().gpr[5] == 0x11111111U);
        std::error_code ec;
        std::filesystem::remove(trunc_path, ec);
    }

    // Corrupted payload (checksum mismatch): load must fail and must not touch live state.
    {
        std::vector<uint8_t> bytes;
        {
            std::ifstream in(path, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        CHECK(bytes.size() > 24U);
        bytes[24] ^= 0xFFU;  // flip a byte inside the CPU state payload, after the header
        const auto corrupt_path = std::filesystem::temp_directory_path() / "dragon_ps1_state_corrupt.drst";
        {
            std::ofstream out(corrupt_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
        }
        Ps1Runtime victim;
        victim.cpu().gpr[5] = 0x22222222U;
        CHECK(!victim.load_state(corrupt_path));
        CHECK(victim.cpu().gpr[5] == 0x22222222U);
        std::error_code ec;
        std::filesystem::remove(corrupt_path, ec);
    }

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void test_save_state_v2_peripherals_roundtrip() {
    Ps1Runtime rt;
    rt.cpu().gpr[5] = 0x13572468U;

    // Interrupt controller + a timer register (Ps1Bus peripheral section).
    rt.bus().request_irq(kPs1IrqVBlank);
    rt.bus().write16(0x1F801104U, 0x0001U);  // Timer 0 mode
    rt.bus().write16(0x1F801108U, 0x00FFU);  // Timer 0 target

    // CD-ROM: select index 1, set IRQ enable, then index 0 and queue a
    // parameter byte (exercises irq_enable_ and param_fifo_).
    rt.bus().write8(0x1F801800U, 1U);
    rt.bus().write8(0x1F801802U, 0x1FU);
    rt.bus().write8(0x1F801800U, 0U);
    rt.bus().write8(0x1F801802U, 0xABU);

    // BIOS HLE: exercise calls_handled_ via a trivial syscall.
    rt.bios().handle_syscall(rt, rt.cpu(), 0U);
    const uint64_t calls_before = rt.bios().calls_handled();
    CHECK(calls_before > 0U);

    const auto path = std::filesystem::temp_directory_path() / "dragon_ps1_state_v2.drst";
    CHECK(rt.save_state(path));

    Ps1Runtime rt2;
    CHECK(rt2.load_state(path));
    CHECK(rt2.cpu().gpr[5] == 0x13572468U);
    CHECK(rt2.bus().i_stat() == rt.bus().i_stat());
    CHECK((rt2.bus().i_stat() & kPs1IrqVBlank) != 0U);
    CHECK(rt2.bus().read16(0x1F801108U) == 0x00FFU);
    CHECK(rt2.bios().calls_handled() == calls_before);

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

// Spec 007 item 3: the CD-ROM's continuous-read (ReadN) sector cadence must
// be paced by elapsed CPU cycles (Ps1Bus::step_cdrom(), called per run_frame()
// chunk) at roughly the real drive's sector rate, not fired the instant the
// game acknowledges the previous sector's IRQ.
void test_cdrom_streaming_cadence_paced_per_chunk() {
    Ps1Runtime rt;
    auto& bus = rt.bus();

    // Allow all CD-ROM IRQ causes through so has_pending_irq() reflects
    // irq_flags_ directly.
    bus.write8(0x1F801800U, 1U);
    bus.write8(0x1F801802U, 0x1FU);
    bus.write8(0x1F801800U, 0U);

    // Issue ReadN (0x06): INT3 acknowledges the command at once, sectors follow.
    bus.write8(0x1F801801U, 0x06U);
    CHECK(bus.cdrom().has_pending_irq());

    // Acknowledge it (index 1, port 3, clear bits 0-2).
    bus.write8(0x1F801800U, 1U);
    bus.write8(0x1F801803U, 0x07U);
    CHECK(!bus.cdrom().has_pending_irq());

    // Without any elapsed cycles, the next sector must not appear.
    CHECK(!bus.cdrom().has_pending_irq());

    // Just under one sector period (33.8688 MHz / 75 sectors/sec): still no
    // new sector/IRQ.
    bus.step_cdrom(451584U - 1U);
    CHECK(!bus.cdrom().has_pending_irq());

    // Crossing the remaining cycle delivers the next sector's INT1.
    bus.step_cdrom(2U);
    CHECK(bus.cdrom().has_pending_irq());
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
void verify_stand_in(Ps1CpuState* cpu) {
    auto* rt = static_cast<Ps1Runtime*>(cpu->runtime);
    Ps1Interpreter::step(*rt, *cpu);
    if (cpu->pc != 0x80010000U) {
        Ps1Interpreter::step(*rt, *cpu);  // back to the entry
    }
    if (g_verify_corruption != 0U) {
        rt->bus().write8(0x80100000U, g_verify_corruption);
    }
}

void test_verify_mode() {
    std::vector<uint8_t> rom(4096, 0x00);
    const auto word = [&rom](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i)
            rom[at + i] = static_cast<uint8_t>(value >> (i * 8));
    };
    const char magic[] = "PS-X EXE";
    for (int i = 0; i < 8; ++i)
        rom[i] = static_cast<uint8_t>(magic[i]);
    word(0x10, 0x80010000);  // entry
    word(0x18, 0x80010000);  // load address
    word(0x1C, 2048);
    word(2048, 0x08004000);  // j entry; nop
    RunnerOptions opts;
    opts.rom_path = write_verify_rom("dragon_ps1_verify.psexe", rom);
    opts.headless_frames = 3;
    opts.verify = true;
    verify_require(run_ps1_app(opts) == 1, "no recompiled code");

    static const Ps1RecompFuncEntry table[] = {{0x80010000U, verify_stand_in}};
    verify_require(run_ps1_app(opts, table, 1) == 0, "identical runs");
    g_verify_corruption = 1;
    verify_require(run_ps1_app(opts, table, 1) == 1, "diverging RAM");
    std::filesystem::remove(opts.rom_path);
}

}  // namespace

int main() {
    test_verify_mode();
    test_r3000a_and_dma_otc();
    test_gte_rtps_nclip_avsz3();
    test_save_state_roundtrip();
    test_save_state_truncated_and_corrupt_load_is_non_destructive();
    test_save_state_v2_peripherals_roundtrip();
    test_cdrom_streaming_cadence_paced_per_chunk();
    if (g_failures == 0) {
        std::printf("ps1_cpu_gte_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
