#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include "nds/cartridge.h"
#include "ndsrecomp/disassembler.h"
#include "ndsrecomp/emitter.h"

namespace {

void wr32(std::vector<uint8_t>& buf, size_t off, uint32_t v) {
    buf[off + 0] = static_cast<uint8_t>(v & 0xFFU);
    buf[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    buf[off + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    buf[off + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

void test_nds_disassemble_and_emit() {
    std::printf("Running test_nds_disassemble_and_emit...\n");
    std::vector<uint8_t> rom(0x8000U, 0U);
    std::memcpy(&rom[0x000], "DRAGON_NDS", 10);
    std::memcpy(&rom[0x00C], "DRGE", 4);
    std::memcpy(&rom[0x010], "01", 2);
    // ARM9 binary at ROM 0x4000, RAM 0x02000000, entry 0x02000000, size 0x40
    wr32(rom, 0x020, 0x4000U);
    wr32(rom, 0x024, 0x02000000U);
    wr32(rom, 0x028, 0x02000000U);
    wr32(rom, 0x02C, 0x40U);
    // ARM7 binary at ROM 0x5000, RAM 0x02380000, entry 0x02380000, size 0x20
    wr32(rom, 0x030, 0x5000U);
    wr32(rom, 0x034, 0x02380000U);
    wr32(rom, 0x038, 0x02380000U);
    wr32(rom, 0x03C, 0x20U);

    // ARM9 code:
    // 0x02000000: BL 0x02000010 (EB000002)
    // 0x02000004: CLZ R0, R0    (E16F0F10)
    // 0x02000008: BX LR         (E12FFF1E)
    // 0x02000010: MOV R0, #42   (E3A0002A)
    // 0x02000014: BX LR         (E12FFF1E)
    wr32(rom, 0x4000, 0xEB000002U);
    wr32(rom, 0x4004, 0xE16F0F10U);
    wr32(rom, 0x4008, 0xE12FFF1EU);
    wr32(rom, 0x4010, 0xE3A0002AU);
    wr32(rom, 0x4014, 0xE2801001U);  // ADD R1, R0, #1
    wr32(rom, 0x4018, 0xE351002BU);  // CMP R1, #43
    wr32(rom, 0x401C, 0xE5821004U);  // STR R1, [R2, #4]
    wr32(rom, 0x4020, 0xE5924004U);  // LDR R4, [R2, #4]
    wr32(rom, 0x4024, 0xE8B60003U);  // LDMIA R6!, {R0, R1}
    wr32(rom, 0x4028, 0xE8A60003U);  // STMIA R6!, {R0, R1}
    wr32(rom, 0x402C, 0xE1023051U);  // QADD R3, R1, R2
    wr32(rom, 0x4030, 0xE1630182U);  // SMULBB R3, R2, R1
    wr32(rom, 0x4034, 0xE0040291U);  // MUL R4, R1, R2
    wr32(rom, 0x4038, 0xE0865291U);  // UMULL R5, R6, R1, R2
    wr32(rom, 0x403C, 0xE1C200D0U);  // LDRD R0, [R2]
    wr32(rom, 0x4040, 0xE1C200F0U);  // STRD R0, [R2]
    wr32(rom, 0x4044, 0xE12FFF1EU);

    dragon::nds::Cartridge cart;
    std::string err;
    assert(cart.load_from_bytes(rom, &err));
    assert(cart.header().title == "DRAGON_NDS");

    dragon::GameConfig config{};
    const auto cfg = dragon::ndsrecomp::disassemble_nds(cart, config);
    assert(cfg.functions.size() == 2U);
    assert(cfg.find_function(0x02000000U, false) != nullptr);
    assert(cfg.find_function(0x02000010U, false) != nullptr);

    const auto out_dir = std::filesystem::temp_directory_path() / "dragon_ndsrecomp_test";
    std::filesystem::remove_all(out_dir);
    const auto res = dragon::ndsrecomp::emit_nds_c99(cfg, config, out_dir, "0123456789abcdef", "");
    assert(res.functions_emitted == 2U);
    assert(res.files_written == 3U);
    assert(std::filesystem::exists(out_dir / "recomp_funcs.h"));
    assert(std::filesystem::exists(out_dir / "recomp_funcs_0.c"));
    assert(std::filesystem::exists(out_dir / "recomp_dispatch.c"));
    std::string generated;
    {
        // Close the stream before remove_all() below: on Windows, deleting a
        // directory while a file inside it is still open fails with
        // std::filesystem::filesystem_error ("used by another process").
        std::ifstream emitted_file(out_dir / "recomp_funcs_0.c", std::ios::binary);
        std::ostringstream emitted_text;
        emitted_text << emitted_file.rdbuf();
        generated = emitted_text.str();
    }
    assert(generated.find("nds_runtime_step(cpu)") == std::string::npos);
    assert(generated.find("nds_add_flags(cpu") != std::string::npos);
    assert(generated.find("nds_bus_write32(cpu") != std::string::npos);
    assert(generated.find("nds_ldr32(cpu") != std::string::npos);
    assert(generated.find("nds_bus_read32(cpu") != std::string::npos);
    // ARMv5TE DSP extensions (QADD family, SMULxy, MUL/MLA, multiply-long,
    // LDRD/STRD) must all be lifted to native C99, not fall back to the
    // interpreter (the nds_runtime_step() absence check above already covers
    // this, but assert the specific helper calls are present as evidence each
    // family really went through its dedicated emitter, not a coincidental
    // match of the generic ALU path).
    assert(generated.find("nds_sat32(cpu") != std::string::npos);
    assert(generated.find("int16_t _sx") != std::string::npos);
    assert(generated.find("cpu->r[4] = _res") != std::string::npos);
    assert(generated.find("_res >> 32U") != std::string::npos);
    std::filesystem::remove_all(out_dir);
    std::printf("  passed!\n");
}

}  // namespace

int main() {
    test_nds_disassemble_and_emit();
    std::printf("All ndsrecomp unit tests passed!\n");
    return 0;
}
