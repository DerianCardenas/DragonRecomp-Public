#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "md/cartridge.h"
#include "md/cycles.h"
#include "mdrecomp/disassembler.h"
#include "mdrecomp/emitter.h"

using namespace dragon::md;
using namespace dragon::mdrecomp;

namespace {

void put_be16(std::vector<uint8_t>& rom, uint32_t addr, uint16_t v) {
    rom[addr] = static_cast<uint8_t>(v >> 8U);
    rom[addr + 1U] = static_cast<uint8_t>(v & 0xFFU);
}

void put_be32(std::vector<uint8_t>& rom, uint32_t addr, uint32_t v) {
    put_be16(rom, addr, static_cast<uint16_t>(v >> 16U));
    put_be16(rom, addr + 2U, static_cast<uint16_t>(v & 0xFFFFU));
}

void test_mdrecomp_cfg_and_emit() {
    std::printf("[Test] mdrecomp CFG builder + C99 emitter...\n");
    std::vector<uint8_t> rom(65536, 0);
    // Vector table: SSP = $FFFE00, RESET = $000200, V-Int = $000220
    put_be32(rom, 0x0000U, 0x00FFFE00U);
    put_be32(rom, 0x0004U, 0x00000200U);
    put_be32(rom, 0x0078U, 0x00000220U);

    // $0200: MOVEQ #5, D0; BSR.S $0210; NOP; BRA.S $0204 (loop)
    put_be16(rom, 0x0200U, 0x7005U);
    put_be16(rom, 0x0202U, 0x610CU);  // BSR.S +12 -> $0210
    put_be16(rom, 0x0204U, 0x4E71U);
    put_be16(rom, 0x0206U, 0x60FCU);  // BRA.S -4 -> $0204

    // $0210: ADDQ.L #1, D0; RTS
    put_be16(rom, 0x0210U, 0x5280U);
    put_be16(rom, 0x0212U, 0x4E75U);

    // $0220 (V-Int): ADDQ.L #1, D1; RTE
    put_be16(rom, 0x0220U, 0x5281U);
    put_be16(rom, 0x0222U, 0x4E73U);

    Cartridge cart;
    assert(cart.load_from_bytes(rom));

    const ProgramCfg cfg = build_cfg(cart);
    assert(cfg.functions.count(0x000200U) == 1U);
    assert(cfg.functions.count(0x000210U) == 1U);
    assert(cfg.functions.count(0x000220U) == 1U);
    assert(cfg.total_instructions >= 8U);

    const auto out_dir = std::filesystem::temp_directory_path() / "dragon_test_mdrecomp";
    std::filesystem::remove_all(out_dir);

    EmitOptions opts;
    opts.output_dir = out_dir;
    opts.rom_path = "synthetic.md";
    opts.game_name = "Synthetic Genesis";
    const EmitResult res = emit_c99(cart, cfg, opts);
    assert(res.success);
    assert(std::filesystem::exists(out_dir / "recomp_decls.h"));
    assert(std::filesystem::exists(out_dir / "recomp_dispatch.c"));
    assert(std::filesystem::exists(out_dir / "recomp_funcs_0.c"));
    assert(std::filesystem::exists(out_dir / "report.toml"));

    std::filesystem::remove_all(out_dir);
    std::printf("  passed!\n");
}

// Regression for the 688 Attack Sub --verify divergence: the emitter used to
// charge a flat 10 cycles for every unconditional branch and a flat 18 for
// every call, so `JMP ($0000073C).L` cost 10 recompiled against 24 interpreted.
// Both sides now read md/cycles.h.
void test_mdrecomp_jump_cycle_costs() {
    std::printf("[Test] mdrecomp JMP / JSR / BRA / BSR cycle costs...\n");
    std::vector<uint8_t> rom(65536, 0);
    put_be32(rom, 0x0000U, 0x00FFFE00U);
    put_be32(rom, 0x0004U, 0x00000200U);

    // $0200: JSR ($00000300).L ; JMP ($00000320).L
    put_be16(rom, 0x0200U, 0x4EB9U);
    put_be32(rom, 0x0202U, 0x00000300U);
    put_be16(rom, 0x0206U, 0x4EF9U);
    put_be32(rom, 0x0208U, 0x00000320U);
    // $0300: BSR.W $0310 ; RTS
    put_be16(rom, 0x0300U, 0x6100U);
    put_be16(rom, 0x0302U, 0x000EU);
    put_be16(rom, 0x0304U, 0x4E75U);
    // $0310: RTS
    put_be16(rom, 0x0310U, 0x4E75U);
    // $0320: BRA.W $0320 (self loop)
    put_be16(rom, 0x0320U, 0x6000U);
    put_be16(rom, 0x0322U, 0xFFFEU);

    Cartridge cart;
    assert(cart.load_from_bytes(rom));
    ProgramCfg cfg = build_cfg(cart);

    const auto out_dir = std::filesystem::temp_directory_path() / "dragon_test_mdrecomp_cycles";
    std::filesystem::remove_all(out_dir);
    EmitOptions opts;
    opts.output_dir = out_dir;
    opts.rom_path = "synthetic.md";
    opts.game_name = "Synthetic Genesis cycles";
    assert(emit_c99(cart, cfg, opts).success);

    std::ostringstream all;
    for (int i = 0; i < 8; ++i) {
        const auto path = out_dir / ("recomp_funcs_" + std::to_string(i) + ".c");
        if (!std::filesystem::exists(path)) {
            break;
        }
        std::ifstream in(path);
        all << in.rdbuf();
    }
    const std::string code = all.str();
    std::filesystem::remove_all(out_dir);

    auto expect = [&](uint32_t cycles, const char* what) {
        const std::string needle = "cpu->cycles += " + std::to_string(cycles) + "U;";
        if (code.find(needle) == std::string::npos) {
            std::printf("  missing %s (%s)\n", what, needle.c_str());
        }
        assert(code.find(needle) != std::string::npos);
    };
    expect(md_jsr_cycles(7U, 1U), "JSR (xxx).L = 20");
    expect(md_jmp_cycles(7U, 1U), "JMP (xxx).L = 12");
    expect(MD_CYCLES_BSR, "BSR.W = 18");
    expect(MD_CYCLES_BRA, "BRA.W = 10");
    assert(md_jsr_cycles(7U, 1U) == 20U);
    assert(md_jmp_cycles(7U, 1U) == 12U);
    std::printf("  passed!\n");
}

// Regression: md_runtime_poll() may take an interrupt, and the 68000 stacks
// cpu->pc as the exception frame's return address.  The emitter used to poll
// after a call or a backward branch without updating cpu->pc, so the frame
// recorded the address of the last fallback instruction instead of the resume
// point -- 688 Attack Sub stacked $006800 for a JSR that had already pushed
// its own return address.
void test_mdrecomp_poll_sets_resume_pc() {
    std::printf("[Test] mdrecomp polls carry the resume PC...\n");
    std::vector<uint8_t> rom(65536, 0);
    put_be32(rom, 0x0000U, 0x00FFFE00U);
    put_be32(rom, 0x0004U, 0x00000200U);

    // $0200: MOVE.L D0,($00FF0000).L  (a fallback instruction, sets cpu->pc)
    put_be16(rom, 0x0200U, 0x23C0U);
    put_be32(rom, 0x0202U, 0x00FF0000U);
    // $0206: JSR ($00000300).L
    put_be16(rom, 0x0206U, 0x4EB9U);
    put_be32(rom, 0x0208U, 0x00000300U);
    // $020C: BRA.W $0206 (backward branch -> poll)
    put_be16(rom, 0x020CU, 0x6000U);
    put_be16(rom, 0x020EU, 0xFFF8U);
    // $0300: RTS
    put_be16(rom, 0x0300U, 0x4E75U);

    Cartridge cart;
    assert(cart.load_from_bytes(rom));
    const ProgramCfg cfg = build_cfg(cart);

    const auto out_dir = std::filesystem::temp_directory_path() / "dragon_test_mdrecomp_poll";
    std::filesystem::remove_all(out_dir);
    EmitOptions opts;
    opts.output_dir = out_dir;
    opts.rom_path = "synthetic.md";
    opts.game_name = "Synthetic Genesis poll";
    assert(emit_c99(cart, cfg, opts).success);

    std::ostringstream all;
    for (int i = 0; i < 8; ++i) {
        const auto path = out_dir / ("recomp_funcs_" + std::to_string(i) + ".c");
        if (!std::filesystem::exists(path)) {
            break;
        }
        std::ifstream in(path);
        all << in.rdbuf();
    }
    const std::string code = all.str();
    std::filesystem::remove_all(out_dir);

    // Every poll the emitter writes must be preceded by a pc assignment in the
    // same guarded block, so no bare "{ if (md_runtime_poll" survives.
    size_t bare = 0;
    for (size_t at = code.find("md_runtime_poll"); at != std::string::npos;
         at = code.find("md_runtime_poll", at + 1U)) {
        const size_t open_brace = code.rfind('{', at);
        if (open_brace == std::string::npos) {
            continue;
        }
        const std::string guard = code.substr(open_brace, at - open_brace);
        // The indirect jump/call forms set cpu->pc through md_runtime_step()
        // on the line above instead; those guards sit on their own line.
        const size_t line_start = code.rfind('\n', open_brace) + 1U;
        const std::string line = code.substr(line_start, at - line_start);
        if (guard.find("cpu->pc =") == std::string::npos &&
            line.find("cpu->pc =") == std::string::npos) {
            const size_t prev_line_start = code.rfind('\n', line_start - 2U) + 1U;
            const std::string prev = code.substr(prev_line_start, line_start - prev_line_start);
            if (prev.find("md_runtime_step(cpu)") == std::string::npos) {
                ++bare;
                if (bare == 1U) {
                    std::printf("  poll without a resume pc: %s\n", line.c_str());
                }
            }
        }
    }
    assert(bare == 0U);

    // The call at $0206 resumes at its target, the branch at $020C at $000206.
    assert(code.find("cpu->pc = 0x000300U; if (md_runtime_poll(cpu)) return;") !=
           std::string::npos);
    assert(code.find("cpu->pc = 0x000206U; if (md_runtime_poll(cpu)) return;") !=
           std::string::npos);
    std::printf("  passed!\n");
}

}  // namespace

int main() {
    test_mdrecomp_cfg_and_emit();
    test_mdrecomp_jump_cycle_costs();
    test_mdrecomp_poll_sets_resume_pc();
    std::printf("All mdrecomp unit tests passed!\n");
    return 0;
}
