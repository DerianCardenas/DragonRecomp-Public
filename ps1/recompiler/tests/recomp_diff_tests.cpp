// Differential tests for Spec 007 item 5 (PS1): compiles the emitter's C99
// output to a real shared library and compares its execution against the
// interpreter, the same way psp/recompiler/tests/recomp_diff_tests.cpp and
// nes/recompiler/tests/recomp_diff_tests.cpp do for their consoles.
//
// Covers: multiple calls into the same compiled function per "frame",
// BLTZAL/BGEZAL with rs == $ra, the back-edge cycle-budget yield (the same
// mechanism a VBlank spin-wait loop hits), the PC the caller is left at when
// a nested call yields mid-loop, and falling back to the interpreter for an
// opcode the PS1 emitter does not lift (e.g. the MIPS32/Allegrex-only MOVZ,
// which the shared decoder still decodes but PS1 never implements).

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "dragon/config.h"
#include "dragon/dynlib.h"
#include "ps1/interpreter.h"
#include "ps1/loader.h"
#include "ps1/runtime.h"
#include "psxrecomp/disassembler.h"
#include "psxrecomp/emitter.h"

namespace {

using namespace dragon::ps1;
using namespace dragon::psxrecomp;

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

void put_u32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
    b[off + 0U] = static_cast<uint8_t>(v & 0xFFU);
    b[off + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    b[off + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    b[off + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

std::vector<uint8_t> build_synthetic_psx_exe(uint32_t load_va, uint32_t entry_va,
                                             const std::vector<uint32_t>& code) {
    const size_t body_sz = code.size() * 4U;
    std::vector<uint8_t> exe(2048U + body_sz, 0U);
    std::memcpy(exe.data(), "PS-X EXE", 8);
    put_u32(exe, 0x10U, entry_va);
    put_u32(exe, 0x14U, 0x80018000U);
    put_u32(exe, 0x18U, load_va);
    put_u32(exe, 0x1CU, static_cast<uint32_t>(body_sz));
    put_u32(exe, 0x30U, 0x801FFFF0U);
    for (size_t i = 0; i < code.size(); ++i) {
        put_u32(exe, 2048U + i * 4U, code[i]);
    }
    return exe;
}

std::pair<void*, Ps1RecompFn> build_and_load(const char* test_name, uint32_t base,
                                             const LoadedPs1Image& img,
                                             const dragon::GameConfig& cfg_in = {}) {
    const auto cfg = disassemble_ps1(img, cfg_in);
    if (cfg.functions.count(base) == 0U) {
        CHECK(false && "entry function not found by disassembler");
        return {nullptr, nullptr};
    }

    const std::filesystem::path out_dir =
        std::filesystem::path(DRAGON_BINARY_DIR) / "ps1_diff_test_gen" / test_name;
    std::error_code ec;
    std::filesystem::remove_all(out_dir, ec);
    const auto res = emit_ps1_c99(cfg, cfg_in, out_dir, "0000000000000000000000000000000000000000",
                                  "test.psexe");
    CHECK(res.files_written >= 3U);

    const std::filesystem::path so_path = out_dir / "libtest_ps1_recomp.so";
    std::string sources;
    for (size_t c = 0;; ++c) {
        char fname[32];
        std::snprintf(fname, sizeof(fname), "ps1_funcs_%02zu.c", c);
        const auto p = out_dir / fname;
        if (!std::filesystem::exists(p))
            break;
        sources += " \"" + p.string() + "\"";
    }
    std::string cmd = std::string(DRAGON_C_COMPILER) +
                      " -std=c99 -Wall -Wextra -O1 -fPIC -shared"
                      " -I\"" +
                      std::string(DRAGON_RUNTIME_INCLUDE_DIR) + "\" -I\"" + out_dir.string() +
                      "\"" + sources + " \"" + (out_dir / "ps1_dispatch.c").string() + "\" -o \"" +
                      so_path.string() + "\"";
#if defined(_WIN32)
    // ps1_runtime depends on dragon_mips (decode_mips(), used by
    // Ps1Interpreter), which a MinGW DLL must resolve at link time -- see
    // psp/recompiler/tests/recomp_diff_tests.cpp for the full explanation.
    cmd += " \"" + std::string(DRAGON_LIB_PS1_RUNTIME) + "\" \"" +
           std::string(DRAGON_LIB_DRAGON_MIPS) + "\" \"" + std::string(DRAGON_LIB_DRAGON_COMMON) +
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
    std::snprintf(sym, sizeof(sym), "func_%08X", base);
    Ps1RecompFn entry_fn = nullptr;
    void* fn_sym = dlsym(handle, sym);
    std::memcpy(&entry_fn, &fn_sym, sizeof(entry_fn));
    CHECK(entry_fn != nullptr);
    return {handle, entry_fn};
}

// Test 1: multi-call per frame. The same compiled function, with no shared
// mutable state besides the Ps1CpuState it is handed, must give the same
// answer every time it is called with fresh register inputs -- as happens
// when a single recompiled subroutine is invoked repeatedly across a frame
// (or across frames) from different call sites / threads of control.
void test_multi_call_per_frame() {
    const uint32_t base = 0x80010000U;
    const std::vector<uint32_t> code = {
        enc_i(0x09, 4, 2, 1),            // +0x00: addiu $v0, $a0, 1
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // +0x04: jr $ra
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x08: nop (delay slot)
    };
    const auto exe = build_synthetic_psx_exe(base, base, code);
    LoadedPs1Image img;
    std::string err;
    CHECK(load_ps1_exe_buffer(exe.data(), exe.size(), img, err));

    auto [handle, entry_fn] = build_and_load("multi_call_per_frame", base, img);
    if (!entry_fn)
        return;

    const uint32_t inputs[] = {0U, 41U, 999U, 0xFFFFFFFFU};
    for (uint32_t a0 : inputs) {
        Ps1Runtime interp_rt;
        CHECK(interp_rt.load_exe_memory(exe.data(), exe.size(), err));
        interp_rt.cpu().gpr[4] = a0;
        Ps1Interpreter::run_slice(interp_rt, interp_rt.cpu(), 64);

        Ps1CpuState rec_cpu{};
        rec_cpu.gpr[4] = a0;
        entry_fn(&rec_cpu);

        CHECK(rec_cpu.gpr[2] == interp_rt.cpu().gpr[2]);
        CHECK(rec_cpu.gpr[2] == a0 + 1U);
    }
    dlclose(handle);
}

// Test 2: BLTZAL/BGEZAL with rs == $ra. The branch condition must read
// $ra's value from BEFORE the branch-and-link write.
void test_bltzal_bgezal_rs_equals_ra() {
    for (int which = 0; which < 2; ++which) {
        const uint32_t base = 0x80010100U + static_cast<uint32_t>(which) * 0x100U;
        const uint8_t regimm_rt = (which == 0) ? 0x10U : 0x11U;  // BLTZAL : BGEZAL
        // BLTZAL/BGEZAL writes $ra unconditionally, so returning via `jr $ra`
        // here would jump back into this same function (ra == pc+8). Both
        // exit paths instead `jr $t3` with $t3 left at its zero-initialized
        // value, which (unlike `j 0`, whose 26-bit target field cannot reach
        // address 0 from this load address) reaches the exact address-0
        // run_slice()/dispatch termination sentinel used throughout these
        // tests.
        const std::vector<uint32_t> code = {
            enc_i(0x01, 31, regimm_rt, 4),   // +0x00: bltzal/bgezal $ra, target (+0x14)
            enc_r(0x00, 0, 0, 8, 0, 0x20),   // +0x04: delay slot: addu $t0, $zero, $zero
            enc_i(0x09, 0, 2, 7),            // +0x08: (not-taken) addiu $v0, $zero, 7
            enc_r(0x00, 11, 0, 0, 0, 0x08),  // +0x0C: jr $t3 ($t3 == 0)
            enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x10: nop (delay slot)
            enc_i(0x09, 0, 2, 9),            // +0x14: (taken target) addiu $v0, $zero, 9
            enc_r(0x00, 11, 0, 0, 0, 0x08),  // +0x18: jr $t3 ($t3 == 0)
            enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x1C: nop (delay slot)
        };

        const auto exe = build_synthetic_psx_exe(base, base, code);
        LoadedPs1Image img;
        std::string err;
        CHECK(load_ps1_exe_buffer(exe.data(), exe.size(), img, err));

        // rs = $ra < 0 taken for BLTZAL, >= 0 taken for BGEZAL. In both cases
        // start with $ra = -1 so the respective branch is taken.
        Ps1Runtime interp_rt;
        CHECK(interp_rt.load_exe_memory(exe.data(), exe.size(), err));
        interp_rt.cpu().gpr[31] = 0xFFFFFFFFU;
        Ps1Interpreter::run_slice(interp_rt, interp_rt.cpu(), 64);

        char name[32];
        std::snprintf(name, sizeof(name), "bltzal_bgezal_%d", which);
        auto [handle, entry_fn] = build_and_load(name, base, img);
        if (!entry_fn)
            continue;
        Ps1CpuState rec_cpu{};
        rec_cpu.gpr[31] = 0xFFFFFFFFU;
        entry_fn(&rec_cpu);

        if (which == 0) {
            CHECK(interp_rt.cpu().gpr[2] == 9U);  // BLTZAL: taken (ra < 0)
        } else {
            CHECK(interp_rt.cpu().gpr[2] == 7U);  // BGEZAL: NOT taken (ra < 0)
        }
        CHECK(rec_cpu.gpr[2] == interp_rt.cpu().gpr[2]);
        CHECK(rec_cpu.gpr[31] == interp_rt.cpu().gpr[31]);
        dlclose(handle);
    }
}

// Test 3: back-edge cycle-budget poll (the same mechanism that lets a guest
// VBlank spin-wait loop -- `while (!(I_STAT & 1)) {}` -- yield cooperatively
// instead of spinning forever inside one compiled call). The budget here is
// only 500 cycles (ps1/recompiler/src/emitter.cpp), much smaller than PSP's
// 250000, so a modest iteration count is enough to cross it mid-loop.
void test_back_edge_yield_matches_interpreter() {
    const uint32_t base = 0x80010200U;
    const uint32_t loop_addr = base + 4U;
    const std::vector<uint32_t> code = {
        enc_i(0x09, 0, 8, 0),            // +0x00: addiu $t0, $zero, 0  (counter)
        enc_i(0x09, 8, 8, 1),            // +0x04 (loop): addiu $t0, $t0, 1
        enc_r(0x00, 8, 10, 9, 0, 0x2A),  // +0x08: slt $t1, $t0, $t2  (t2 = loop bound)
        enc_i(0x05, 9, 0, 0xFFFDU),      // +0x0C: bne $t1, $zero, loop (back edge)
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x10: nop (delay slot)
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // +0x14: jr $ra
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x18: nop (delay slot)
    };
    const auto exe = build_synthetic_psx_exe(base, base, code);
    LoadedPs1Image img;
    std::string err;
    CHECK(load_ps1_exe_buffer(exe.data(), exe.size(), img, err));

    // 3 cycles/iteration; budget is 500, so ~167 iterations cross it.
    constexpr uint32_t kIterations = 400U;
    constexpr uint64_t kRunSliceBudget = 8192ULL;

    Ps1Runtime interp_rt;
    CHECK(interp_rt.load_exe_memory(exe.data(), exe.size(), err));
    interp_rt.cpu().gpr[10] = kIterations;
    interp_rt.cpu().gpr[31] = 0U;  // terminate via jr $ra -> pc 0
    Ps1Interpreter::run_slice(interp_rt, interp_rt.cpu(), kRunSliceBudget);
    CHECK(interp_rt.cpu().gpr[8] == kIterations);

    auto [handle, entry_fn] = build_and_load("back_edge_yield", base, img);
    if (!entry_fn)
        return;
    Ps1CpuState rec_cpu{};
    rec_cpu.gpr[10] = kIterations;
    rec_cpu.gpr[31] = 0U;
    entry_fn(&rec_cpu);
    CHECK(rec_cpu.vblank_yield == 1U);
    CHECK(rec_cpu.pc == loop_addr);
    CHECK(rec_cpu.gpr[8] < kIterations);

    rec_cpu.vblank_yield = 0U;
    Ps1Runtime continuation_rt;
    CHECK(continuation_rt.load_exe_memory(exe.data(), exe.size(), err));
    continuation_rt.cpu() = rec_cpu;
    continuation_rt.cpu().runtime = &continuation_rt;
    Ps1Interpreter::run_slice(continuation_rt, continuation_rt.cpu(), kRunSliceBudget);

    CHECK(continuation_rt.cpu().gpr[8] == interp_rt.cpu().gpr[8]);
    dlclose(handle);
}

// Test 4: PC the caller is left at when a nested (JAL'd) call yields
// mid-loop. There is no equivalent construct in the plain interpreter
// (which has no notion of a "function call" dispatch table -- it just steps
// raw instructions), so this pins the compiled-code-only contract directly:
// on return with cpu->vblank_yield set, the caller's generated code must
// restore cpu->pc/npc to its OWN resumption point (the instruction after
// the call), not wherever inside the callee the yield happened, and must
// not execute anything past the call.
void test_pc_unwind_on_nested_call_yield() {
    const uint32_t helper_base = 0x80010300U;
    const uint32_t main_base = 0x80010400U;
    const uint32_t call_site = main_base;  // the jal itself

    const std::vector<uint32_t> helper_code = {
        enc_i(0x09, 0, 8, 0),            // +0x00: addiu $t0, $zero, 0
        enc_i(0x09, 8, 8, 1),            // +0x04 (loop): addiu $t0, $t0, 1
        enc_r(0x00, 8, 10, 9, 0, 0x2A),  // +0x08: slt $t1, $t0, $t2
        enc_i(0x05, 9, 0, 0xFFFDU),      // +0x0C: bne $t1, $zero, loop
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x10: nop (delay slot)
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // +0x14: jr $ra
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x18: nop (delay slot)
    };
    const std::vector<uint32_t> main_code = {
        (0x03U << 26U) | ((helper_base >> 2U) & 0x03FFFFFFU),  // +0x00: jal helper
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x04: nop (delay slot)
        enc_i(0x09, 0, 11, 99),          // +0x08: addiu $t3, $zero, 99 (must NOT run)
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // +0x0C: jr $ra
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x10: nop (delay slot)
    };

    // Lay helper and main out in one image: helper at helper_base, main at
    // main_base, with enough padding between them.
    std::vector<uint32_t> combined((main_base - helper_base) / 4U + main_code.size(), 0U);
    std::memcpy(combined.data(), helper_code.data(), helper_code.size() * 4U);
    std::memcpy(combined.data() + (main_base - helper_base) / 4U, main_code.data(),
                main_code.size() * 4U);

    const auto exe = build_synthetic_psx_exe(helper_base, main_base, combined);
    LoadedPs1Image img;
    std::string err;
    CHECK(load_ps1_exe_buffer(exe.data(), exe.size(), img, err));

    dragon::GameConfig cfg_in{};
    cfg_in.entry_points.push_back({helper_base, -1, "helper", false, false});
    cfg_in.entry_points.push_back({main_base, -1, "main", false, false});

    auto [handle, entry_fn] = build_and_load("pc_unwind", main_base, img, cfg_in);
    if (!entry_fn)
        return;

    Ps1CpuState rec_cpu{};
    rec_cpu.gpr[10] = 400U;  // helper loop bound, large enough to cross the 500-cycle budget
    rec_cpu.gpr[31] = 0U;
    entry_fn(&rec_cpu);

    CHECK(rec_cpu.vblank_yield == 1U);
    CHECK(rec_cpu.pc == call_site + 8U);    // caller's own resumption point, not helper's label
    CHECK(rec_cpu.npc == call_site + 12U);
    CHECK(rec_cpu.gpr[11] == 0U);  // $t3 addiu after the call never ran
    CHECK(rec_cpu.gpr[8] > 0U && rec_cpu.gpr[8] < 400U);  // helper made partial progress
    dlclose(handle);
}

// Test 5: an opcode the PS1 emitter does not lift (MOVZ, a MIPS32/Allegrex
// extension the shared decoder still decodes for any profile) must fall
// back to the interpreter at the EXACT faulting pc, not silently become a
// NOP in the recompiled path, and execution of later instructions must
// continue correctly afterwards.
void test_opcode_fallback_preserves_pc_and_regs() {
    const uint32_t base = 0x80010500U;
    const std::vector<uint32_t> code = {
        enc_i(0x09, 0, 8, 5),             // +0x00: addiu $t0, $zero, 5
        enc_r(0x00, 8, 0, 9, 0, 0x0A),    // +0x04: movz $t1, $t0, $zero (funct 0x0A)
        enc_i(0x09, 0, 10, 7),            // +0x08: addiu $t2, $zero, 7
        enc_r(0x00, 31, 0, 0, 0, 0x08),   // +0x0C: jr $ra
        enc_r(0x00, 0, 0, 0, 0, 0x00),    // +0x10: nop (delay slot)
    };
    const auto exe = build_synthetic_psx_exe(base, base, code);
    LoadedPs1Image img;
    std::string err;
    CHECK(load_ps1_exe_buffer(exe.data(), exe.size(), img, err));

    Ps1Runtime interp_rt;
    CHECK(interp_rt.load_exe_memory(exe.data(), exe.size(), err));
    interp_rt.cpu().gpr[31] = 0U;
    Ps1Interpreter::run_slice(interp_rt, interp_rt.cpu(), 64);

    auto [handle, entry_fn] = build_and_load("opcode_fallback", base, img);
    if (!entry_fn)
        return;
    Ps1Runtime rec_rt;
    CHECK(rec_rt.load_exe_memory(exe.data(), exe.size(), err));
    rec_rt.cpu().runtime = &rec_rt;
    rec_rt.cpu().gpr[31] = 0U;
    entry_fn(&rec_rt.cpu());

    CHECK(rec_rt.cpu().gpr[8] == interp_rt.cpu().gpr[8]);    // $t0 == 5, unaffected
    CHECK(rec_rt.cpu().gpr[9] == interp_rt.cpu().gpr[9]);    // $t1 (movz result) matches
    CHECK(rec_rt.cpu().gpr[10] == interp_rt.cpu().gpr[10]);  // $t2 == 7: execution continued
    CHECK(rec_rt.cpu().gpr[10] == 7U);
    dlclose(handle);
}

}  // namespace

int main() {
    test_multi_call_per_frame();
    test_bltzal_bgezal_rs_equals_ra();
    test_back_edge_yield_matches_interpreter();
    test_pc_unwind_on_nested_call_yield();
    test_opcode_fallback_preserves_pc_and_regs();
    if (g_failures == 0) {
        std::printf("ps1_recomp_diff_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
