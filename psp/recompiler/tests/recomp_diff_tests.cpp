// Differential tests for Spec 007 item 2 (PSP): compiles the emitter's C99
// output to a real shared library and compares its execution against the
// interpreter for the three emitter fixes made in 1.1 (BLTZAL/BGEZAL with
// rs == $ra, back-edge cycle-budget yield + interpreter continuation, and
// the halted/vblank_yield check inlined after a SYSCALL). The existing
// psp_recomp_unit_tests only inspects the generated C text; this test
// actually runs the compiled code and checks it against the interpreter,
// the same way nes/recompiler/tests/recomp_diff_tests.cpp does for NES.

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
#include "psp/interpreter.h"
#include "psp/loader.h"
#include "psp/runtime.h"
#include "psprecomp/disassembler.h"
#include "psprecomp/emitter.h"

namespace {

using namespace dragon::psp;
using namespace dragon::psprecomp;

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

uint32_t enc_syscall(uint32_t code) {
    return ((code & 0xFFFFFU) << 6U) | 0x0CU;
}

void put_u16(std::vector<uint8_t>& b, size_t off, uint16_t v) {
    b[off] = static_cast<uint8_t>(v & 0xFFU);
    b[off + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
}

void put_u32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
    b[off] = static_cast<uint8_t>(v & 0xFFU);
    b[off + 1U] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    b[off + 2U] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    b[off + 3U] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

// Minimal valid ELF32 MIPS binary with a single PT_LOAD segment at `entry_va`.
std::vector<uint8_t> build_synthetic_elf(uint32_t entry_va, const std::vector<uint32_t>& code) {
    const size_t code_off = 0x100U;
    const size_t code_bytes = code.size() * 4U;
    std::vector<uint8_t> elf(code_off + code_bytes, 0U);

    elf[0] = 0x7F;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    elf[4] = 1;
    elf[5] = 1;
    elf[6] = 1;
    put_u16(elf, 16, 2);
    put_u16(elf, 18, 8);
    put_u32(elf, 20, 1);
    put_u32(elf, 24, entry_va);
    put_u32(elf, 28, 52);
    put_u16(elf, 40, 52);
    put_u16(elf, 42, 32);
    put_u16(elf, 44, 1);

    put_u32(elf, 52 + 0, 1);
    put_u32(elf, 52 + 4, static_cast<uint32_t>(code_off));
    put_u32(elf, 52 + 8, entry_va);
    put_u32(elf, 52 + 12, entry_va);
    put_u32(elf, 52 + 16, static_cast<uint32_t>(code_bytes));
    put_u32(elf, 52 + 20, static_cast<uint32_t>(code_bytes));
    put_u32(elf, 52 + 24, 5);

    for (size_t i = 0; i < code.size(); ++i) {
        put_u32(elf, code_off + i * 4U, code[i]);
    }
    return elf;
}

// Emit the given program to C99, compile it to a shared library and return
// the dlopen() handle plus the function pointer for the entry point. Fails
// the test (via CHECK) and returns {nullptr, nullptr} on any error.
std::pair<void*, PspRecompFn> build_and_load(const char* test_name, uint32_t base,
                                             const LoadedPspImage& img) {
    dragon::GameConfig cfg_in{};
    const auto cfg = disassemble_psp(img, cfg_in);
    if (cfg.functions.count(base) == 0U) {
        CHECK(false && "entry function not found by disassembler");
        return {nullptr, nullptr};
    }

    const std::filesystem::path out_dir =
        std::filesystem::path(DRAGON_BINARY_DIR) / "psp_diff_test_gen" / test_name;
    std::error_code ec;
    std::filesystem::remove_all(out_dir, ec);
    const auto res = emit_psp_c99(cfg, cfg_in, out_dir, "0000000000000000000000000000000000000000",
                                  "test.elf");
    CHECK(res.files_written >= 3U);

    const std::filesystem::path so_path = out_dir / "libtest_psp_recomp.so";
    std::string sources;
    for (size_t c = 0;; ++c) {
        char fname[32];
        std::snprintf(fname, sizeof(fname), "psp_funcs_%02zu.c", c);
        const auto p = out_dir / fname;
        if (!std::filesystem::exists(p))
            break;
        sources += " \"" + p.string() + "\"";
    }
    std::string cmd = std::string(DRAGON_C_COMPILER) +
                      " -std=c99 -Wall -Wextra -O1 -fPIC -shared"
                      " -I\"" +
                      std::string(DRAGON_RUNTIME_INCLUDE_DIR) + "\" -I\"" + out_dir.string() +
                      "\"" + sources + " \"" + (out_dir / "psp_dispatch.c").string() + "\" -o \"" +
                      so_path.string() + "\"";
#if defined(_WIN32)
    // A MinGW DLL (unlike an ELF .so) must resolve every symbol at link
    // time, even ones a .so would leave undefined for dlopen() to fill in
    // later. psp_runtime itself depends on dragon_mips (decode_mips(), used
    // by PspInterpreter) and dragon_gpu3d (SoftGpu3d, used by PspGe), so
    // both must be linked in alongside it, not just psp_runtime +
    // dragon_common.
    cmd += " \"" + std::string(DRAGON_LIB_PSP_RUNTIME) + "\" \"" +
           std::string(DRAGON_LIB_DRAGON_MIPS) + "\" \"" + std::string(DRAGON_LIB_DRAGON_GPU3D) +
           "\" \"" + std::string(DRAGON_LIB_DRAGON_COMMON) + "\"";
    // The loader inflates CSO blocks when the runtime was built with zlib, so
    // the archive carries references to inflateInit2_ and friends. Empty when
    // ZLIB was not found, and then the loader has no such references either.
    if (std::string(DRAGON_LIB_ZLIB).size() > 0U)
        cmd += " \"" + std::string(DRAGON_LIB_ZLIB) + "\"";
    cmd += " -lstdc++";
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
    PspRecompFn entry_fn = nullptr;
    void* fn_sym = dlsym(handle, sym);
    std::memcpy(&entry_fn, &fn_sym, sizeof(entry_fn));
    CHECK(entry_fn != nullptr);
    return {handle, entry_fn};
}

// Test 1: BLTZAL with rs == $ra. The branch condition must read $ra's value
// from BEFORE the branch-and-link write, not after (fixed in 1.1).
void test_bltzal_rs_equals_ra() {
    const uint32_t base = 0x08804000U;
    const std::vector<uint32_t> code = {
        enc_i(0x01, 31, 0x10, 3),       // +0x00: bltzal $ra, target  (rs=$ra=31, BLTZAL rt field=0x10)
        enc_r(0x00, 0, 0, 8, 0, 0x20),  // +0x04: delay slot: addu $t0, $zero, $zero (t0 = 0)
        enc_i(0x09, 0, 2, 7),           // +0x08: (not taken fallthrough) addiu $v0, $zero, 7
        enc_r(0x1C, 0, 0, 0, 0, 0x00),  // +0x0C: halt
        enc_i(0x09, 0, 2, 9),           // +0x10: (taken target) addiu $v0, $zero, 9
        enc_r(0x1C, 0, 0, 0, 0, 0x00),  // +0x14: halt
    };
    const auto elf = build_synthetic_elf(base, code);
    LoadedPspImage img;
    std::string err;
    CHECK(load_psp_elf_buffer(elf.data(), elf.size(), img, err));

    // Reference: interpreter, starting with $ra < 0 so the branch is taken.
    PspRuntime interp_rt;
    CHECK(interp_rt.load_elf_memory(elf.data(), elf.size(), err));
    interp_rt.cpu().gpr[31] = 0xFFFFFFFFU;  // $ra = -1 (< 0): branch condition true
    PspInterpreter::run_slice(interp_rt, interp_rt.cpu(), 64);

    // Recompiled: same initial state, run through the compiled function.
    auto [handle, entry_fn] = build_and_load("bltzal_rs_eq_ra", base, img);
    if (!entry_fn)
        return;
    PspCpuState rec_cpu{};
    rec_cpu.gpr[31] = 0xFFFFFFFFU;
    entry_fn(&rec_cpu);

    CHECK(interp_rt.cpu().gpr[2] == 9U);  // sanity: branch really was taken
    CHECK(rec_cpu.gpr[2] == interp_rt.cpu().gpr[2]);
    CHECK(rec_cpu.gpr[31] == interp_rt.cpu().gpr[31]);
    dlclose(handle);
}

// Test 2: back-edge cycle-budget poll. A tight backward-branching loop must
// yield (vblank_yield=1, pc at the loop label) once the 250000-cycle budget
// (measured from the start of this function call, i.e.
// cpu->cycles - _cycle_slice_start) is crossed mid-loop, and resuming via
// the interpreter from that pc must reach the exact same final state as
// running the whole loop purely in the interpreter from the start.
void test_back_edge_yield_matches_interpreter() {
    const uint32_t base = 0x08804100U;
    const uint32_t loop_addr = base + 4U;
    const std::vector<uint32_t> code = {
        enc_i(0x09, 0, 8, 0),            // +0x00: addiu $t0, $zero, 0  (counter)
        enc_i(0x09, 8, 8, 1),            // +0x04 (loop): addiu $t0, $t0, 1
        enc_r(0x00, 8, 10, 9, 0, 0x2A),  // +0x08: slt $t1, $t0, $t2  (t2 = loop bound)
        enc_i(0x05, 9, 0, 0xFFFDU),      // +0x0C: bne $t1, $zero, loop (back edge, delay slot below)
        enc_r(0x00, 0, 0, 0, 0, 0x00),   // +0x10: nop (delay slot)
        enc_r(0x1C, 0, 0, 0, 0, 0x00),   // +0x14: halt
    };
    const auto elf = build_synthetic_elf(base, code);
    LoadedPspImage img;
    std::string err;
    CHECK(load_psp_elf_buffer(elf.data(), elf.size(), img, err));

    // Each iteration costs 3 emitted cycles (addiu + slt + branch), so this
    // loop crosses the 250000-cycle budget partway through (~83334
    // iterations) instead of finishing in a single call.
    constexpr uint32_t kIterations = 90000U;  // $t2 (gpr[10]) holds the loop bound below
    constexpr uint64_t kRunSliceBudget = 400000ULL;

    // Reference: pure interpreter run from a fresh state.
    PspRuntime interp_rt;
    CHECK(interp_rt.load_elf_memory(elf.data(), elf.size(), err));
    interp_rt.cpu().gpr[10] = kIterations;
    PspInterpreter::run_slice(interp_rt, interp_rt.cpu(), kRunSliceBudget);
    CHECK(interp_rt.cpu().gpr[8] == kIterations);  // sanity: loop really ran to completion

    // Recompiled: run the compiled entry function once from a fresh cycle
    // counter (_cycle_slice_start == 0 at entry), expecting it to bail out
    // mid-loop once the delta crosses 250000.
    auto [handle, entry_fn] = build_and_load("back_edge_yield", base, img);
    if (!entry_fn)
        return;
    PspCpuState rec_cpu{};
    rec_cpu.gpr[10] = kIterations;
    entry_fn(&rec_cpu);
    CHECK(rec_cpu.vblank_yield == 1U);
    CHECK(rec_cpu.pc == loop_addr);  // bailed out exactly at the loop label
    CHECK(rec_cpu.gpr[8] < kIterations);  // did not finish the loop yet

    // Continue exactly as PspRuntime::run_frame() does on a mid-function
    // pc: hand off to the interpreter from the current pc/cycles.
    rec_cpu.vblank_yield = 0U;
    PspRuntime continuation_rt;
    CHECK(continuation_rt.load_elf_memory(elf.data(), elf.size(), err));
    continuation_rt.cpu() = rec_cpu;
    continuation_rt.cpu().runtime = &continuation_rt;
    PspInterpreter::run_slice(continuation_rt, continuation_rt.cpu(), kRunSliceBudget);

    CHECK(continuation_rt.cpu().gpr[8] == interp_rt.cpu().gpr[8]);
    CHECK(continuation_rt.cpu().gpr[9] == interp_rt.cpu().gpr[9]);
    dlclose(handle);
}

// Test 3: SYSCALL dispatch inlines `if (cpu->halted || cpu->vblank_yield)
// return;` right after the call so a halting syscall (sceKernelExitGame)
// stops the recompiled function mid-stream, exactly like the interpreter
// stops its own fetch/decode loop.
void test_syscall_inline_halt_check() {
    const uint32_t base = 0x08804200U;
    constexpr uint32_t kSyscallCode = 0x321U;
    const std::vector<uint32_t> code = {
        enc_syscall(kSyscallCode),      // +0x00: syscall 0x321 -> mapped to sceKernelExitGame
        enc_i(0x09, 0, 2, 0x55U),       // +0x04: addiu $v0, $zero, 0x55 (must NOT execute if halted)
        enc_r(0x1C, 0, 0, 0, 0, 0x00),  // +0x08: halt
    };
    const auto elf = build_synthetic_elf(base, code);
    LoadedPspImage img;
    std::string err;
    CHECK(load_psp_elf_buffer(elf.data(), elf.size(), img, err));

    LoadedPspImage fake_imports;
    fake_imports.imports.push_back({"ThreadManForUser", 0x05572A5FU /* sceKernelExitGame */, 0,
                                    kSyscallCode});

    // Reference: interpreter with the same import mapping registered.
    PspRuntime interp_rt;
    CHECK(interp_rt.load_elf_memory(elf.data(), elf.size(), err));
    interp_rt.hle().register_imports(fake_imports);
    PspInterpreter::run_slice(interp_rt, interp_rt.cpu(), 64);
    CHECK(interp_rt.cpu().halted == 1U);
    CHECK(interp_rt.cpu().gpr[2] != 0x55U);  // the post-syscall instruction never ran

    // Recompiled: same import mapping, run the compiled entry function.
    auto [handle, entry_fn] = build_and_load("syscall_inline_halt", base, img);
    if (!entry_fn)
        return;
    PspRuntime rec_rt;
    CHECK(rec_rt.load_elf_memory(elf.data(), elf.size(), err));
    rec_rt.hle().register_imports(fake_imports);
    rec_rt.cpu().runtime = &rec_rt;
    entry_fn(&rec_rt.cpu());

    CHECK(rec_rt.cpu().halted == interp_rt.cpu().halted);
    CHECK(rec_rt.cpu().gpr[2] == interp_rt.cpu().gpr[2]);
    dlclose(handle);
}

// Test 4: a thread suspended inside a blocking call comes back natively, both
// in the function that made the call and in that function's caller (Spec 008,
// task 5.4). Calls that cannot block get no resume entry.
void test_resume_entries() {
    const uint32_t base = 0x08804000U;
    const auto jal = [](uint32_t target) { return (3U << 26U) | ((target >> 2U) & 0x3FFFFFFU); };
    const uint32_t wait_stub = base + 0x50U;
    const uint32_t plain_stub = base + 0x58U;
    const std::vector<uint32_t> code = {
        jal(base + 0x20U),                // +0x00: call helper
        0U,                               // +0x04
        enc_i(0x09, 8, 8, 100),           // +0x08: addiu $t0, $t0, 100
        enc_r(0x00, 16, 0, 31, 0, 0x21),  // +0x0C: addu $ra, $s0, $zero
        enc_r(0x00, 31, 0, 0, 0, 0x08),   // +0x10: jr $ra
        0U,                               // +0x14
        0U,
        0U,
        enc_r(0x00, 31, 0, 17, 0, 0x21),  // +0x20: helper: addu $s1, $ra, $zero
        jal(wait_stub),                   // +0x24
        0U,                               // +0x28
        enc_i(0x09, 9, 9, 10),            // +0x2C: addiu $t1, $t1, 10
        jal(plain_stub),                  // +0x30
        0U,                               // +0x34
        enc_i(0x09, 9, 9, 3),             // +0x38: addiu $t1, $t1, 3
        enc_r(0x00, 17, 0, 31, 0, 0x21),  // +0x3C: addu $ra, $s1, $zero
        enc_r(0x00, 31, 0, 0, 0, 0x08),   // +0x40: jr $ra
        0U,                               // +0x44
        0U,
        0U,
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // +0x50: blocking stub
        enc_syscall(1U),
        enc_r(0x00, 31, 0, 0, 0, 0x08),  // +0x58: other stub
        enc_syscall(2U),
    };
    const auto elf = build_synthetic_elf(base, code);
    LoadedPspImage img;
    std::string err;
    CHECK(load_psp_elf_buffer(elf.data(), elf.size(), img, err));
    img.imports.push_back({"sceDisplay", 0x984C27E7U, wait_stub, 1U});  // WaitVblankStart
    img.imports.push_back({"sceGe_user", 0x12345678U, plain_stub, 2U});

    const auto [handle, entry] = build_and_load("resume_entries", base, img);
    if (handle == nullptr || entry == nullptr) {
        return;
    }
    const auto* table =
        static_cast<const PspRecompFuncEntry*>(dlsym(handle, "g_psp_recomp_functions"));
    const auto* count = static_cast<const size_t*>(dlsym(handle, "g_psp_recomp_function_count"));
    CHECK(table != nullptr && count != nullptr);
    if (table == nullptr || count == nullptr) {
        dlclose(handle);
        return;
    }

    PspRuntime rt;
    CHECK(rt.load_elf_memory(elf.data(), elf.size(), err));
    rt.register_recomp_functions(table, *count);
    CHECK(rt.lookup_recomp(base + 0x08U) != nullptr);  // caller of a function that may block
    CHECK(rt.lookup_recomp(base + 0x2CU) != nullptr);  // right after the blocking call
    CHECK(rt.lookup_recomp(base + 0x38U) == nullptr);  // right after the other one

    // Resume inside the helper, then in its caller, as PspRuntime::run_frame does.
    auto& cpu = rt.cpu();
    cpu.gpr[16] = 0x08000200U;   // $s0: where main returns to
    cpu.gpr[17] = base + 0x08U;  // $s1: the helper's saved return address
    cpu.pc = base + 0x2CU;
    if (const auto resume = rt.lookup_recomp(cpu.pc)) {
        resume(&cpu);
    }
    CHECK(cpu.gpr[9] == 13U);
    CHECK(cpu.pc == base + 0x08U);
    if (const auto resume = rt.lookup_recomp(cpu.pc)) {
        resume(&cpu);
    }
    CHECK(cpu.gpr[8] == 100U);
    CHECK(cpu.pc == 0x08000200U);
    dlclose(handle);
}

}  // namespace

int main() {
    test_bltzal_rs_equals_ra();
    test_back_edge_yield_matches_interpreter();
    test_syscall_inline_halt_check();
    test_resume_entries();
    if (g_failures == 0) {
        std::printf("psp_recomp_diff_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
