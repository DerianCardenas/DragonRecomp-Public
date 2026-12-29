#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <vector>

#include "psp/frontend.h"
#include "psp/interpreter.h"
#include "psp/runtime.h"

namespace {

using namespace dragon::psp;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

// Save-state fixtures live in a directory unique to this process. With fixed names in
// the system temp directory, two concurrent runs of this suite (a second `ctest`, a CI
// shard) removed each other's files mid-read: the corrupt-payload case then re-read a
// zero-length file and indexed past the end of `bytes`.
const std::filesystem::path& temp_dir() {
    static const std::filesystem::path dir = [] {
        std::error_code ec;
        std::random_device rd;
        char name[64];
        std::snprintf(name, sizeof(name), "dragon_psp_test_%08x%08x", rd(), rd());
        auto path = std::filesystem::temp_directory_path(ec) / name;
        std::filesystem::create_directories(path, ec);
        return path;
    }();
    return dir;
}

uint32_t enc_r(uint8_t op, uint8_t rs, uint8_t rt, uint8_t rd, uint8_t sa, uint8_t funct) {
    return (static_cast<uint32_t>(op) << 26U) | (static_cast<uint32_t>(rs) << 21U) |
           (static_cast<uint32_t>(rt) << 16U) | (static_cast<uint32_t>(rd) << 11U) |
           (static_cast<uint32_t>(sa) << 6U) | static_cast<uint32_t>(funct);
}

uint32_t enc_i(uint8_t op, uint8_t rs, uint8_t rt, uint16_t imm) {
    return (static_cast<uint32_t>(op) << 26U) | (static_cast<uint32_t>(rs) << 21U) |
           (static_cast<uint32_t>(rt) << 16U) | static_cast<uint32_t>(imm);
}

void write_prog(PspRuntime& rt, uint32_t base, const std::vector<uint32_t>& words) {
    for (size_t i = 0; i < words.size(); ++i) {
        rt.bus().write32(base + static_cast<uint32_t>(i) * 4U, words[i]);
    }
    rt.cpu().pc = base;
    rt.cpu().npc = base + 4U;
    rt.cpu().halted = 0;
}

void test_allegrex_alu_and_ext() {
    PspRuntime rt;
    rt.cpu().gpr[4] = 0x00123456U;
    rt.cpu().gpr[5] = static_cast<uint32_t>(-10);
    rt.cpu().gpr[6] = 25U;

    const uint32_t base = 0x08804000U;
    write_prog(rt, base,
               {
                   enc_r(0x00, 4, 0, 8, 0, 0x16),    // clz $t0, $a0 -> 11
                   enc_r(0x00, 5, 6, 9, 0, 0x2C),    // max $t1, $a1(-10), $a2(25) -> 25
                   enc_r(0x00, 5, 6, 10, 0, 0x2D),   // min $t2, $a1(-10), $a2(25) -> -10
                   enc_r(0x1F, 4, 11, 7, 8, 0x00),   // ext $t3, $a0, 8, 8 -> 0x34
                   enc_r(0x1F, 0, 4, 12, 2, 0x20),   // wsbh $t4, $a0 -> 0x12005634
                   enc_r(0x1F, 0, 4, 13, 3, 0x20),   // wsbw $t5, $a0 -> 0x56341200
                   enc_r(0x1F, 0, 5, 14, 16, 0x20),  // seb $t6, $a1 -> -10
                   enc_r(0x00, 1, 4, 15, 4, 0x02),   // rotr $t7, $a0, 4 -> 0x60012345
                   enc_r(0x1C, 0, 0, 0, 0, 0x00),    // halt
               });

    PspInterpreter::run_slice(rt, rt.cpu(), 64);
    CHECK(rt.cpu().gpr[8] == 11U);
    CHECK(rt.cpu().gpr[9] == 25U);
    CHECK(static_cast<int32_t>(rt.cpu().gpr[10]) == -10);
    CHECK(rt.cpu().gpr[11] == 0x34U);
    CHECK(rt.cpu().gpr[12] == 0x12005634U);
    CHECK(rt.cpu().gpr[13] == 0x56341200U);
    CHECK(static_cast<int32_t>(rt.cpu().gpr[14]) == -10);
    CHECK(rt.cpu().gpr[15] == 0x60012345U);
}

void test_delay_slot_and_branch_likely() {
    PspRuntime rt;
    const uint32_t base = 0x08804100U;
    write_prog(rt, base,
               {
                   enc_i(0x09, 0, 8, 5),   // addiu $t0, $zero, 5
                   enc_i(0x14, 8, 0, 2),   // beql $t0, $zero, +2 (NOT taken -> nullify delay slot!)
                   enc_i(0x09, 0, 9, 99),  // (nullified) addiu $t1, $zero, 99
                   enc_i(0x05, 8, 0, 2),   // bne $t0, $zero, +2 (TAKEN -> execute delay slot!)
                   enc_i(0x09, 0, 10, 42),         // (executed) addiu $t2, $zero, 42
                   enc_i(0x09, 0, 11, 77),         // skipped
                   enc_r(0x1C, 0, 0, 0, 0, 0x00),  // halt
               });

    PspInterpreter::run_slice(rt, rt.cpu(), 32);
    CHECK(rt.cpu().gpr[9] == 0U);    // delay slot was nullified
    CHECK(rt.cpu().gpr[10] == 42U);  // delay slot executed
    CHECK(rt.cpu().gpr[11] == 0U);   // target skipped +1
}

void test_unaligned_and_fpu() {
    PspRuntime rt;
    const uint32_t data_addr = 0x08900001U;
    rt.bus().write32(0x08900000U, 0x44332211U);
    rt.bus().write32(0x08900004U, 0x88776655U);

    // Load unaligned 32-bit word at 0x08900001 using lwl +3 / lwr +0 -> 0x55443322
    uint32_t v = 0;
    v = psp_lwl(&rt.cpu(), data_addr + 3U, v);
    v = psp_lwr(&rt.cpu(), data_addr, v);
    CHECK(v == 0x55443322U);

    // FPU add.s + c.lt.s + bc1t
    rt.cpu().f[1] = 1.5f;
    rt.cpu().f[2] = 2.25f;
    const uint32_t base = 0x08804200U;
    write_prog(rt, base,
               {
                   enc_r(0x11, 0x10, 2, 1, 3, 0x00),  // add.s $f3, $f1, $f2 -> 3.75
                   enc_r(0x11, 0x10, 3, 1, 0, 0x3C),  // c.lt.s $f1, $f3 -> FCC=1
                   enc_i(0x11, 0x08, 0x01, 2),        // bc1t +2
                   enc_i(0x09, 0, 8, 1),              // delay slot: $t0 = 1
                   enc_i(0x09, 0, 9, 2),              // skipped
                   enc_r(0x1C, 0, 0, 0, 0, 0x00),     // halt
               });
    PspInterpreter::run_slice(rt, rt.cpu(), 32);
    CHECK(std::fabs(rt.cpu().f[3] - 3.75f) < 1e-5f);
    CHECK(rt.cpu().gpr[8] == 1U);
    CHECK(rt.cpu().gpr[9] == 0U);
}

void test_save_state_roundtrip() {
    PspRuntime rt;
    rt.cpu().gpr[4] = 0xCAFEBABEU;
    rt.bus().write32(0x08810000U, 0x12345678U);
    const auto path = temp_dir() / "roundtrip.drst";
    CHECK(rt.save_state(path));

    PspRuntime rt2;
    CHECK(rt2.load_state(path));
    CHECK(rt2.cpu().gpr[4] == 0xCAFEBABEU);
    CHECK(rt2.bus().read32(0x08810000U) == 0x12345678U);
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void test_save_state_truncated_and_corrupt_load_is_non_destructive() {
    PspRuntime rt;
    rt.cpu().gpr[4] = 0xCAFEBABEU;
    rt.bus().write32(0x08810000U, 0x12345678U);
    const auto path = temp_dir() / "trunc.drst";
    CHECK(rt.save_state(path));

    // Truncated file: load must fail and must not touch live state.
    {
        std::vector<uint8_t> bytes;
        {
            std::ifstream in(path, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const auto trunc_path = temp_dir() / "trunc_half.drst";
        {
            std::ofstream out(trunc_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size() / 2U));
        }
        PspRuntime victim;
        victim.cpu().gpr[4] = 0x11111111U;
        CHECK(!victim.load_state(trunc_path));
        CHECK(victim.cpu().gpr[4] == 0x11111111U);  // unchanged: load was rejected before commit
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
        CHECK(bytes.size() > 20U);
        bytes[20] ^= 0xFFU;  // flip a byte inside the CPU state payload, after the header
        const auto corrupt_path = temp_dir() / "corrupt.drst";
        {
            std::ofstream out(corrupt_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
        }
        PspRuntime victim;
        victim.cpu().gpr[4] = 0x22222222U;
        CHECK(!victim.load_state(corrupt_path));
        CHECK(victim.cpu().gpr[4] == 0x22222222U);  // unchanged: checksum mismatch rejected
        std::error_code ec;
        std::filesystem::remove(corrupt_path, ec);
    }

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void test_save_state_v2_peripherals_roundtrip() {
    PspRuntime rt;
    rt.hle().init_main_thread(rt.cpu(), 0x08804000U, 0x09FFF000U, 0U);
    rt.hle().on_vblank(rt.cpu());
    rt.hle().on_vblank(rt.cpu());
    rt.hle().on_vblank(rt.cpu());
    PspInputState input{};
    input.buttons = kPspCtrlCross | kPspCtrlStart;
    input.lx = 200;
    input.ly = 10;
    rt.hle().set_input(input);

    rt.ge().set_display_framebuf(0x04044000U, 512U, 3U);

    const int16_t pcm[4] = {100, -100, 200, -200};
    CHECK(rt.audio().reserve_channel(3, 1024, 0) == 3);
    CHECK(rt.audio().output_samples(3, 0x7000, 0x7000, pcm, 2) == 2);

    const auto path = temp_dir() / "v2.drst";
    CHECK(rt.save_state(path));

    PspRuntime rt2;
    CHECK(rt2.load_state(path));

    // HLE: vblank counter and the current thread's scheduler bookkeeping.
    CHECK(rt2.hle().vblank_count() == rt.hle().vblank_count());
    CHECK(rt2.hle().module_started() == rt.hle().module_started());
    CHECK(rt2.hle().input().buttons == (kPspCtrlCross | kPspCtrlStart));
    CHECK(rt2.hle().input().lx == 200);
    CHECK(rt2.hle().input().ly == 10);

    // GE: display registers survive the round trip.
    CHECK(rt2.ge().display_top_addr() == 0x04044000U);
    CHECK(rt2.ge().display_buf_width() == 512U);
    CHECK(rt2.ge().display_pixel_format() == 3U);

    // Audio: reserved channel configuration survives the round trip (the
    // mixed-output ring buffer itself is intentionally not restored).
    CHECK(rt2.audio().get_channel_rest_len(3) >= 0);

    std::error_code ec;
    std::filesystem::remove(path, ec);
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
void verify_stand_in(PspCpuState* cpu) {
    auto* rt = static_cast<PspRuntime*>(cpu->runtime);
    PspInterpreter::step(*rt, *cpu);
    if (cpu->pc != 0x08804000U) {
        PspInterpreter::step(*rt, *cpu);  // back to the entry
    }
    if (g_verify_corruption != 0U) {
        rt->bus().write8(0x08900000U, g_verify_corruption);
    }
}

void test_verify_mode() {
    std::vector<uint8_t> rom(0x108, 0x00);
    const auto word = [&rom](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i)
            rom[at + i] = static_cast<uint8_t>(value >> (i * 8));
    };
    // ELF32 MIPS executable with one loadable segment: "j entry; nop".
    word(0, 0x464C457F);
    rom[4] = 1;  // 32-bit
    rom[5] = 1;  // little-endian
    rom[6] = 1;
    word(16, 0x00080002);  // ET_EXEC, EM_MIPS
    word(20, 1);
    word(24, 0x08804000);  // entry
    word(28, 52);          // program headers
    word(40, 0x00200034);  // header sizes
    word(44, 1);           // one program header
    word(52, 1);           // PT_LOAD
    word(56, 0x100);
    word(60, 0x08804000);
    word(64, 0x08804000);
    word(68, 8);
    word(72, 8);
    word(76, 7);
    word(0x100, 0x0A201000);
    RunnerOptions opts;
    opts.rom_path = write_verify_rom("dragon_psp_verify.elf", rom);
    opts.headless_frames = 3;
    opts.verify = true;
    verify_require(run_psp_app(opts) == 1, "no recompiled code");

    static const PspRecompFuncEntry table[] = {{0x08804000U, verify_stand_in}};
    verify_require(run_psp_app(opts, table, 1) == 0, "identical runs");
    g_verify_corruption = 1;
    verify_require(run_psp_app(opts, table, 1) == 1, "diverging RAM");
    std::filesystem::remove(opts.rom_path);
}

}  // namespace

int main() {
    test_verify_mode();
    test_allegrex_alu_and_ext();
    test_delay_slot_and_branch_likely();
    test_unaligned_and_fpu();
    test_save_state_roundtrip();
    test_save_state_truncated_and_corrupt_load_is_non_destructive();
    test_save_state_v2_peripherals_roundtrip();
    {
        std::error_code ec;
        std::filesystem::remove_all(temp_dir(), ec);
    }
    if (g_failures == 0) {
        std::printf("psp_cpu_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
