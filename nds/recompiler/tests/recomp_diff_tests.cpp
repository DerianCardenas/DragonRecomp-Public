// Differential tests for Spec 007 item 7 (NDS): compiles the emitter's C99
// output for the newly-lifted ARMv5TE DSP extensions (QADD family, SMULxy,
// MUL/MLA, multiply-long, LDRD/STRD -- item 6) to a real shared library and
// compares its execution against the interpreter, the same way
// ps1/recompiler/tests/recomp_diff_tests.cpp and
// psp/recompiler/tests/recomp_diff_tests.cpp do for their consoles.
//
// This complements the static check in recomp_unit_tests.cpp (which asserts
// the generated C99 text never contains a call to nds_runtime_step(), i.e.
// that none of these instructions fall back to the interpreter) with an
// actual behavioral equivalence check: run the same ARM9 code through
// cpu_step() and through the compiled function and require identical
// architectural state (registers, Q flag, and the bytes LDRD/STRD moved).

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "dragon/config.h"
#include "dragon/dynlib.h"
#include "nds/bus.h"
#include "nds/cartridge.h"
#include "nds/interpreter.h"
#include "ndsrecomp/disassembler.h"
#include "ndsrecomp/emitter.h"

namespace {

using namespace dragon::nds;
using namespace dragon::ndsrecomp;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

void wr32(std::vector<uint8_t>& buf, size_t off, uint32_t v) {
    buf[off + 0] = static_cast<uint8_t>(v & 0xFFU);
    buf[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    buf[off + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    buf[off + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

using NdsRecompFn = void (*)(NdsCpuState*);

// Builds a one-function synthetic NDS ROM whose ARM9 binary is exactly
// `code`, disassembles + emits it, compiles the generated C99 to a shared
// library, and resolves the entry function via dlopen/dlsym.
std::pair<void*, NdsRecompFn> build_and_load(const char* test_name, uint32_t entry,
                                             const std::vector<uint32_t>& code) {
    std::vector<uint8_t> rom(0x8000U, 0U);
    std::memcpy(&rom[0x000], "DRAGON_NDS", 10);
    std::memcpy(&rom[0x00C], "DRGE", 4);
    std::memcpy(&rom[0x010], "01", 2);
    wr32(rom, 0x020, 0x4000U);  // arm9 rom offset
    wr32(rom, 0x024, entry);    // arm9 ram addr
    wr32(rom, 0x028, entry);    // arm9 entry
    wr32(rom, 0x02C, static_cast<uint32_t>(code.size() * 4U));
    // Minimal ARM7 binary (unused by this test, but required by the header).
    wr32(rom, 0x030, 0x5000U);
    wr32(rom, 0x034, 0x02380000U);
    wr32(rom, 0x038, 0x02380000U);
    wr32(rom, 0x03C, 0x04U);
    wr32(rom, 0x5000, 0xE12FFF1EU);  // BX LR

    for (size_t i = 0; i < code.size(); ++i) {
        wr32(rom, 0x4000U + i * 4U, code[i]);
    }

    Cartridge cart;
    std::string err;
    if (!cart.load_from_bytes(rom, &err)) {
        CHECK(false && "failed to load synthetic NDS ROM");
        return {nullptr, nullptr};
    }

    const dragon::GameConfig cfg_in{};
    const auto cfg = disassemble_nds(cart, cfg_in);
    if (cfg.find_function(entry, false) == nullptr) {
        CHECK(false && "entry function not found by disassembler");
        return {nullptr, nullptr};
    }

    const std::filesystem::path out_dir =
        std::filesystem::path(DRAGON_BINARY_DIR) / "nds_diff_test_gen" / test_name;
    std::error_code ec;
    std::filesystem::remove_all(out_dir, ec);
    const auto res =
        emit_nds_c99(cfg, cfg_in, out_dir, "0000000000000000000000000000000000000000", "test.nds");
    CHECK(res.files_written >= 3U);

    const std::filesystem::path so_path = out_dir / "libtest_nds_recomp.so";
    std::string sources;
    for (size_t c = 0;; ++c) {
        char fname[32];
        std::snprintf(fname, sizeof(fname), "recomp_funcs_%zu.c", c);
        const auto p = out_dir / fname;
        if (!std::filesystem::exists(p))
            break;
        sources += " \"" + p.string() + "\"";
    }
    std::string cmd = std::string(DRAGON_C_COMPILER) +
                      " -std=c99 -Wall -Wextra -O1 -fPIC -shared"
                      " -I\"" +
                      std::string(DRAGON_RUNTIME_INCLUDE_DIR) + "\" -I\"" + out_dir.string() +
                      "\"" + sources + " \"" + (out_dir / "recomp_dispatch.c").string() +
                      "\" -o \"" + so_path.string() + "\"";
#if defined(_WIN32)
    // nds_runtime depends on dragon_gpu3d (SoftGpu3d), which a MinGW DLL
    // must resolve at link time -- see
    // psp/recompiler/tests/recomp_diff_tests.cpp for the full explanation.
    cmd += " \"" + std::string(DRAGON_LIB_NDS_RUNTIME) + "\" \"" +
           std::string(DRAGON_LIB_DRAGON_GPU3D) + "\" \"" + std::string(DRAGON_LIB_DRAGON_COMMON) +
           "\" -lstdc++";
#endif
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        std::fprintf(stderr, "Failed to compile generated C99 for test '%s':\n  %s\n", test_name,
                     cmd.c_str());
    }
    CHECK(rc == 0);
    if (rc != 0)
        return {nullptr, nullptr};

    void* handle = dlopen(so_path.string().c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        std::fprintf(stderr, "dlopen failed: %s\n", dlerror());
    }
    CHECK(handle != nullptr);
    if (!handle)
        return {nullptr, nullptr};

    char sym[64];
    std::snprintf(sym, sizeof(sym), "func_%08X_arm", entry);
    NdsRecompFn entry_fn = nullptr;
    void* fn_sym = dlsym(handle, sym);
    std::memcpy(&entry_fn, &fn_sym, sizeof(entry_fn));
    CHECK(entry_fn != nullptr);
    return {handle, entry_fn};
}

// QADD saturation, SMULBB, MUL, UMULL, and LDRD/STRD (the five families
// newly lifted for Spec 007 item 6), all compared against cpu_step().
void test_armv5te_dsp_extensions_match_interpreter() {
    std::printf("Running test_armv5te_dsp_extensions_match_interpreter...\n");
    const uint32_t base = 0x02000000U;
    const uint32_t scratch = 0x02100000U;
    const std::vector<uint32_t> code = {
        0xE1023052U,  // QADD R3, R2, R2
        0xE1640685U,  // SMULBB R4, R5, R6
        0xE0070291U,  // MUL R7, R1, R2
        0xE0898291U,  // UMULL R8, R9, R1, R2
        0xE1C0A0D0U,  // LDRD R10, [R0]
        0xE1C0A1F0U,  // STRD R10, [R0, #16]
        0xE12FFF1EU,  // BX LR
    };

    auto [handle, entry_fn] = build_and_load("armv5te_dsp_extensions", base, code);
    if (!entry_fn)
        return;

    auto setup = [&](NdsCpuState& cpu, Bus& bus) {
        cpu_reset_arm9(cpu, bus, base);
        bus.arm9_write32(scratch, 0x11111111U, &cpu);
        bus.arm9_write32(scratch + 4U, 0x22222222U, &cpu);
        cpu.r[0] = scratch;
        cpu.r[1] = 5U;
        cpu.r[2] = 0x7F000000U;
        cpu.r[5] = 0x0000FFF6U;  // -10 in low halfword
        cpu.r[6] = 0x00000007U;  // +7 in low halfword
    };

    // Both buses live at once (the final CHECKs compare them), and an NDS Bus
    // is ~1.6 MiB of guest memory by value. Two on the stack is 3.1 MiB, which
    // overflows the 2 MiB stack MinGW gives a Windows executable by default and
    // crashed this test on the windows-mingw CI job while Linux's 8 MiB hid it.
    // Keep them on the heap; every other NDS test has only one live at a time.
    const auto interp_bus_owner = std::make_unique<Bus>();
    Bus& interp_bus = *interp_bus_owner;
    NdsCpuState interp_cpu{};
    NdsCpuState arm7_dummy{};
    interp_bus.reset(interp_cpu, arm7_dummy);
    setup(interp_cpu, interp_bus);
    // The interpreter fetches instructions live from bus memory (unlike the
    // compiled function, whose body was baked from `code` at emit time), so
    // the code must actually be placed in RAM at `base` for cpu_step() to see it.
    for (size_t i = 0; i < code.size(); ++i) {
        interp_bus.arm9_write32(base + static_cast<uint32_t>(i * 4U), code[i], &interp_cpu);
    }
    for (size_t i = 0; i < code.size(); ++i) {
        cpu_step(interp_cpu, interp_bus);
    }

    const auto rec_bus_owner = std::make_unique<Bus>();
    Bus& rec_bus = *rec_bus_owner;
    NdsCpuState rec_cpu{};
    rec_bus.reset(rec_cpu, arm7_dummy);
    setup(rec_cpu, rec_bus);
    entry_fn(&rec_cpu);

    CHECK(rec_cpu.r[3] == interp_cpu.r[3]);
    CHECK(rec_cpu.r[3] == 0x7FFFFFFFU);
    CHECK(rec_cpu.q == interp_cpu.q);
    CHECK(rec_cpu.q == 1U);

    CHECK(rec_cpu.r[4] == interp_cpu.r[4]);
    CHECK(static_cast<int32_t>(rec_cpu.r[4]) == -70);

    CHECK(rec_cpu.r[7] == interp_cpu.r[7]);

    CHECK(rec_cpu.r[8] == interp_cpu.r[8]);
    CHECK(rec_cpu.r[9] == interp_cpu.r[9]);

    CHECK(rec_cpu.r[10] == interp_cpu.r[10]);
    CHECK(rec_cpu.r[11] == interp_cpu.r[11]);
    CHECK(rec_cpu.r[10] == 0x11111111U);
    CHECK(rec_cpu.r[11] == 0x22222222U);

    CHECK(rec_bus.arm9_read32(scratch + 16U, &rec_cpu) ==
          interp_bus.arm9_read32(scratch + 16U, &interp_cpu));
    CHECK(rec_bus.arm9_read32(scratch + 20U, &rec_cpu) ==
          interp_bus.arm9_read32(scratch + 20U, &interp_cpu));
    CHECK(rec_bus.arm9_read32(scratch + 16U, &rec_cpu) == 0x11111111U);
    CHECK(rec_bus.arm9_read32(scratch + 20U, &rec_cpu) == 0x22222222U);

    dlclose(handle);
    std::printf("  passed!\n");
}

}  // namespace

int main() {
    test_armv5te_dsp_extensions_match_interpreter();
    if (g_failures == 0) {
        std::printf("All nds_recomp_diff_tests passed!\n");
        return 0;
    }
    std::fprintf(stderr, "%d check(s) failed.\n", g_failures);
    return 1;
}
