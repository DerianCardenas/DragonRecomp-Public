#include "dragon/mips.h"

#include <cstdio>
#include <cstdlib>

namespace {

using namespace dragon::mips;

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

uint32_t enc_j(uint8_t op, uint32_t target) {
    return (static_cast<uint32_t>(op) << 26U) | ((target >> 2U) & 0x03FFFFFFU);
}

void test_basic_mips32() {
    auto nop = decode_mips(0x00000000U, 0x08804000U);
    CHECK(nop.op == MipsOp::Nop);

    auto addiu = decode_mips(enc_i(0x09, 29, 29, static_cast<uint16_t>(-32)), 0x08804000U);
    CHECK(addiu.op == MipsOp::Addiu);
    CHECK(addiu.rs == 29 && addiu.rt == 29 && addiu.simm == -32);

    auto jal = decode_mips(enc_j(0x03, 0x08805100U), 0x08804004U);
    CHECK(jal.op == MipsOp::Jal);
    CHECK(jal.target == 0x08805100U);
    CHECK(jal.is_call && jal.is_jump && jal.has_delay_slot);

    auto jr_ra = decode_mips(enc_r(0x00, 31, 0, 0, 0, 0x08), 0x08804008U);
    CHECK(jr_ra.op == MipsOp::Jr);
    CHECK(jr_ra.is_return && jr_ra.is_indirect_jump && jr_ra.has_delay_slot);

    auto bne = decode_mips(enc_i(0x05, 4, 5, 4), 0x08804000U);
    CHECK(bne.op == MipsOp::Bne);
    CHECK(bne.is_branch && !bne.is_branch_likely && bne.has_delay_slot);
    CHECK(bne.target == 0x08804014U);

    auto beql = decode_mips(enc_i(0x14, 4, 0, static_cast<uint16_t>(-2)), 0x08804010U);
    CHECK(beql.op == MipsOp::Beql);
    CHECK(beql.is_branch && beql.is_branch_likely && beql.target == 0x0880400CU);

    auto syscall = decode_mips(enc_r(0x00, 0, 0, 0, 0, 0x0C) | (0x2005U << 6U), 0x08804020U);
    CHECK(syscall.op == MipsOp::Syscall);
    CHECK(syscall.syscall_code == 0x2005U);
}

void test_allegrex_extensions() {
    // Verified Allegrex encodings against PPSSPP MIPSTables.cpp
    CHECK(decode_mips(enc_r(0x00, 1, 5, 4, 8, 0x02), 0).op == MipsOp::Rotr);
    CHECK(decode_mips(enc_r(0x00, 0, 5, 4, 8, 0x02), 0).op == MipsOp::Srl);
    CHECK(decode_mips(enc_r(0x00, 6, 5, 4, 1, 0x06), 0).op == MipsOp::Rotrv);
    CHECK(decode_mips(enc_r(0x00, 6, 5, 4, 0, 0x06), 0).op == MipsOp::Srlv);

    CHECK(decode_mips(enc_r(0x00, 5, 0, 4, 0, 0x16), 0).op == MipsOp::Clz);
    CHECK(decode_mips(enc_r(0x00, 5, 0, 4, 0, 0x17), 0).op == MipsOp::Clo);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 0, 0, 0x1C), 0).op == MipsOp::Madd);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 0, 0, 0x1D), 0).op == MipsOp::Maddu);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 4, 0, 0x2C), 0).op == MipsOp::Max);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 4, 0, 0x2D), 0).op == MipsOp::Min);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 0, 0, 0x2E), 0).op == MipsOp::Msub);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 0, 0, 0x2F), 0).op == MipsOp::Msubu);

    CHECK(decode_mips(enc_r(0x1F, 5, 4, 7, 3, 0x00), 0).op == MipsOp::Ext);
    CHECK(decode_mips(enc_r(0x1F, 5, 4, 10, 3, 0x04), 0).op == MipsOp::Ins);
    CHECK(decode_mips(enc_r(0x1F, 0, 5, 4, 2, 0x20), 0).op == MipsOp::Wsbh);
    CHECK(decode_mips(enc_r(0x1F, 0, 5, 4, 3, 0x20), 0).op == MipsOp::Wsbw);
    CHECK(decode_mips(enc_r(0x1F, 0, 5, 4, 16, 0x20), 0).op == MipsOp::Seb);
    CHECK(decode_mips(enc_r(0x1F, 0, 5, 4, 20, 0x20), 0).op == MipsOp::Bitrev);
    CHECK(decode_mips(enc_r(0x1F, 0, 5, 4, 24, 0x20), 0).op == MipsOp::Seh);
}

void test_fpu_and_r4300i() {
    CHECK(decode_mips(enc_r(0x11, 0x10, 2, 1, 0, 0x00), 0).op == MipsOp::AddS);
    CHECK(decode_mips(enc_r(0x11, 0x10, 2, 1, 0, 0x02), 0).op == MipsOp::MulS);
    CHECK(decode_mips(enc_r(0x11, 0x10, 2, 1, 0, 0x32), 0).op == MipsOp::CCondS);
    CHECK(decode_mips(enc_r(0x11, 0x14, 0, 1, 0, 0x20), 0).op == MipsOp::CvtSW);
    CHECK(decode_mips(enc_i(0x11, 0x08, 0x01, 2), 0x08804000U).op == MipsOp::Bc1t);

    // R4300i profile disambiguates 64-bit instructions from Allegrex extensions
    CHECK(decode_mips(enc_r(0x00, 5, 6, 4, 0, 0x2C), 0, MipsProfile::R4300i).op == MipsOp::Dadd);
    CHECK(decode_mips(enc_r(0x00, 5, 6, 4, 0, 0x2D), 0, MipsProfile::R4300i).op == MipsOp::Daddu);
    CHECK(decode_mips(enc_i(0x37, 29, 4, 8), 0, MipsProfile::R4300i).op == MipsOp::Ld);
    CHECK(decode_mips(enc_i(0x3F, 29, 4, 8), 0, MipsProfile::R4300i).op == MipsOp::Sd);
    // Same opcodes under Allegrex are VFPU
    CHECK(decode_mips(enc_i(0x37, 29, 4, 8), 0, MipsProfile::Allegrex).op == MipsOp::Vfpu5);
    CHECK(decode_mips(enc_i(0x3F, 0, 0, 0), 0, MipsProfile::Allegrex).op == MipsOp::Vflush);
}

// Spec 008, task 2.3: the PS1 profile must reject everything its R3000A cannot
// execute, however the other profiles decode the same word.
void test_r3000a_profile_isolation() {
    constexpr uint32_t pc = 0x80010000U;
    struct Word {
        const char* name;
        uint32_t raw;
    };
    const Word foreign[] = {
        // Allegrex integer extensions
        {"movz", enc_r(0x00, 4, 5, 2, 0, 0x0A)},
        {"movn", enc_r(0x00, 4, 5, 2, 0, 0x0B)},
        {"sync", enc_r(0x00, 0, 0, 0, 0, 0x0F)},
        {"clz", enc_r(0x00, 4, 0, 2, 0, 0x16)},
        {"clo", enc_r(0x00, 4, 0, 2, 0, 0x17)},
        {"madd", enc_r(0x00, 4, 5, 0, 0, 0x1C)},
        {"maddu", enc_r(0x00, 4, 5, 0, 0, 0x1D)},
        {"max", enc_r(0x00, 4, 5, 2, 0, 0x2C)},
        {"min", enc_r(0x00, 4, 5, 2, 0, 0x2D)},
        {"msub", enc_r(0x00, 4, 5, 0, 0, 0x2E)},
        {"msubu", enc_r(0x00, 4, 5, 0, 0, 0x2F)},
        {"halt", enc_r(0x1C, 0, 0, 0, 0, 0x00) | 1U << 21U},
        {"ext", enc_r(0x1F, 4, 2, 7, 4, 0x00)},
        // MIPS II branch-likely
        {"bltzl", enc_i(0x01, 4, 0x02, 4)},
        {"bgezl", enc_i(0x01, 4, 0x03, 4)},
        {"bltzall", enc_i(0x01, 4, 0x12, 4)},
        {"bgezall", enc_i(0x01, 4, 0x13, 4)},
        {"beql", enc_i(0x14, 4, 5, 4)},
        {"bnel", enc_i(0x15, 4, 5, 4)},
        {"blezl", enc_i(0x16, 4, 0, 4)},
        {"bgtzl", enc_i(0x17, 4, 0, 4)},
        // VFPU
        {"vfpu0", enc_i(0x18, 4, 5, 6)},
        {"vfpu1", enc_i(0x19, 4, 5, 6)},
        {"vfpu3", enc_i(0x1B, 4, 5, 6)},
        {"cache", enc_i(0x2F, 4, 5, 6)},
        {"ll", enc_i(0x30, 4, 5, 6)},
        {"lwc1", enc_i(0x31, 4, 5, 6)},
        {"lv.s", enc_i(0x32 + 2, 4, 5, 6)},
        {"lv.q", enc_i(0x36, 4, 5, 6)},
        {"sc", enc_i(0x38, 4, 5, 6)},
        {"swc1", enc_i(0x39, 4, 5, 6)},
        {"sv.q", enc_i(0x3E, 4, 5, 6)},
        {"vflush", enc_i(0x3F, 4, 5, 6)},
        // PS1 has no COP1, and eret is MIPS III.
        {"mfc1", enc_r(0x11, 0x00, 2, 4, 0, 0x00)},
        {"add.s", enc_r(0x11, 0x10, 2, 4, 6, 0x00)},
        {"bc1t", enc_i(0x11, 0x08, 0x01, 4)},
        {"eret", enc_r(0x10, 0x10, 0, 0, 0, 0x18)},
    };
    for (const Word& w : foreign) {
        const auto d = decode_mips(w.raw, pc, MipsProfile::R3000A);
        if (d.op != MipsOp::Unknown || d.is_branch || d.is_jump || d.is_call || d.has_delay_slot ||
            d.is_branch_likely) {
            std::fprintf(stderr, "FAIL: %s leaks into R3000A as %s\n", w.name, mips_op_name(d.op));
            ++g_failures;
        }
    }

    // Exhaustive sweep of the opcode space: nothing outside MIPS I survives.
    for (uint32_t opcode = 0; opcode < 64U; ++opcode) {
        for (uint32_t low = 0; low < 64U; ++low) {
            for (uint32_t rs = 0; rs < 32U; ++rs) {
                const uint32_t raw = (opcode << 26U) | (rs << 21U) | (1U << 16U) | low;
                const auto d = decode_mips(raw, pc, MipsProfile::R3000A);
                CHECK(!d.is_branch_likely);
                const char* name = mips_op_name(d.op);
                CHECK(name != nullptr && name[0] != 'v');
            }
        }
    }

    // And the MIPS I / GTE set is still there.
    CHECK(decode_mips(enc_r(0x00, 4, 5, 2, 0, 0x21), pc, MipsProfile::R3000A).op == MipsOp::Addu);
    CHECK(decode_mips(enc_r(0x00, 4, 5, 0, 0, 0x1A), pc, MipsProfile::R3000A).op == MipsOp::Div);
    CHECK(decode_mips(enc_i(0x22, 4, 2, 3), pc, MipsProfile::R3000A).op == MipsOp::Lwl);
    CHECK(decode_mips(enc_i(0x32, 4, 2, 0), pc, MipsProfile::R3000A).op == MipsOp::Lwc2);
    CHECK(decode_mips(enc_i(0x3A, 4, 2, 0), pc, MipsProfile::R3000A).op == MipsOp::Swc2);
    CHECK(decode_mips(enc_r(0x12, 0x10, 0, 0, 0, 0x01), pc, MipsProfile::R3000A).op ==
          MipsOp::Cop2);
    CHECK(decode_mips(enc_r(0x10, 0x10, 0, 0, 0, 0x10), pc, MipsProfile::R3000A).op == MipsOp::Rfe);
    const auto bgezal = decode_mips(enc_i(0x01, 4, 0x11, 4), pc, MipsProfile::R3000A);
    CHECK(bgezal.op == MipsOp::Bgezal && bgezal.is_call && bgezal.has_delay_slot);

    // The same words keep their meaning on the other profiles.
    CHECK(decode_mips(enc_r(0x00, 4, 5, 2, 0, 0x2C), pc).op == MipsOp::Max);
    CHECK(decode_mips(enc_i(0x14, 4, 5, 4), pc).op == MipsOp::Beql);
}

}  // namespace

int main() {
    test_basic_mips32();
    test_allegrex_extensions();
    test_fpu_and_r4300i();
    test_r3000a_profile_isolation();
    if (g_failures == 0) {
        std::printf("dragon_mips_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
