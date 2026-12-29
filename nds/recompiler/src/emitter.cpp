#include "ndsrecomp/emitter.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace dragon::ndsrecomp {

namespace {

std::string escape_c_str(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8U);
    for (char c : s) {
        if (c == '\\' || c == '"')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string hex32(uint32_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08XU", value);
    return buf;
}

uint32_t ror32_const(uint32_t value, uint32_t amount) {
    amount &= 31U;
    return amount ? ((value >> amount) | (value << (32U - amount))) : value;
}

bool emit_arm_data_processing(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0C000000U) != 0U || (raw & 0x0FB00FF0U) == 0x01000090U ||
        (raw & 0x0F8000F0U) == 0x00800090U)
        return false;

    const uint32_t cond = raw >> 28U;
    const uint32_t opcode = (raw >> 21U) & 0xFU;
    const bool set_flags = ((raw >> 20U) & 1U) != 0U;
    const bool immediate = ((raw >> 25U) & 1U) != 0U;
    const uint32_t rn = (raw >> 16U) & 0xFU;
    const uint32_t rd = (raw >> 12U) & 0xFU;
    const bool test_op = opcode >= 8U && opcode <= 11U;
    if (test_op && !set_flags)
        return false;
    if (rd == 15U && set_flags)
        return false;  // exception-return semantics stay on the interpreter path

    static const char* const kOps[] = {"AND", "EOR", "SUB", "RSB", "ADD", "ADC", "SBC", "RSC",
                                       "TST", "TEQ", "CMP", "CMN", "ORR", "MOV", "BIC", "MVN"};
    (void)kOps;
    const bool logical = opcode == 0U || opcode == 1U || opcode == 8U || opcode == 9U ||
                         opcode == 12U || opcode == 13U || opcode == 14U || opcode == 15U;
    const uint32_t rhs_reg = raw & 0xFU;
    const uint32_t lhs_value = rn == 15U ? addr + 8U : 0U;
    const uint32_t rhs_value = rhs_reg == 15U ? addr + 8U : 0U;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ uint32_t _op1 = "
       << (rn == 15U ? hex32(lhs_value) : "cpu->r[" + std::to_string(rn) + "]")
       << "; uint32_t _op2; uint8_t _sh_c = cpu->c;\n";
    if (immediate) {
        const uint32_t imm8 = raw & 0xFFU;
        const uint32_t rotate = ((raw >> 8U) & 0xFU) * 2U;
        const uint32_t value = ror32_const(imm8, rotate);
        os << indent << "  _op2 = " << hex32(value) << ";\n";
        if (rotate != 0U)
            os << indent << "  _sh_c = (uint8_t)(_op2 >> 31U);\n";
    } else {
        const uint32_t shift_type = (raw >> 5U) & 3U;
        const uint32_t rm = raw & 0xFU;
        const bool by_reg = ((raw >> 4U) & 1U) != 0U;
        const std::string value = rm == 15U ? hex32(rhs_value) : "cpu->r[" + std::to_string(rm) + "]";
        os << indent << "  _op2 = " << value << ";\n";
        if (by_reg) {
            const uint32_t rs = (raw >> 8U) & 0xFU;
            os << indent << "  _op2 = nds_shift_reg(_op2, " << shift_type << "U, (uint8_t)"
               << (rs == 15U ? hex32(addr + 8U) : "cpu->r[" + std::to_string(rs) + "]")
               << " & 0xFFU, &_sh_c); cpu->cycles += 1ULL;\n";
        } else {
            os << indent << "  _op2 = nds_shift_imm(_op2, " << shift_type << "U, "
               << ((raw >> 7U) & 0x1FU) << "U, &_sh_c);\n";
        }
    }

    std::string result;
    switch (opcode) {
        case 0: result = "_op1 & _op2"; break;
        case 1: result = "_op1 ^ _op2"; break;
        case 2: result = "nds_sub_flags(cpu, _op1, _op2, " + std::string(set_flags ? "1" : "0") + ")"; break;
        case 3: result = "nds_sub_flags(cpu, _op2, _op1, " + std::string(set_flags ? "1" : "0") + ")"; break;
        case 4: result = "nds_add_flags(cpu, _op1, _op2, " + std::string(set_flags ? "1" : "0") + ")"; break;
        case 5: result = "nds_adc_flags(cpu, _op1, _op2, " + std::string(set_flags ? "1" : "0") + ")"; break;
        case 6: result = "nds_sbc_flags(cpu, _op1, _op2, " + std::string(set_flags ? "1" : "0") + ")"; break;
        case 7: result = "nds_sbc_flags(cpu, _op2, _op1, " + std::string(set_flags ? "1" : "0") + ")"; break;
        case 8: result = "_op1 & _op2"; break;
        case 9: result = "_op1 ^ _op2"; break;
        case 10: result = "nds_sub_flags(cpu, _op1, _op2, 1)"; break;
        case 11: result = "nds_add_flags(cpu, _op1, _op2, 1)"; break;
        case 12: result = "_op1 | _op2"; break;
        case 13: result = "_op2"; break;
        case 14: result = "_op1 & ~_op2"; break;
        default: result = "~_op2"; break;
    }
    const bool write_result = !test_op;
    os << indent << "  uint32_t _res = " << result << ";\n";
    if (set_flags && logical) {
        os << indent << "  nds_set_nz(cpu, _res); cpu->c = _sh_c;\n";
    }
    if (write_result) {
        if (rd == 15U)
            os << indent << "  cpu->r[15] = _res & ~3U; return;\n";
        else
            os << indent << "  cpu->r[" << rd << "] = _res;\n";
    }
    os << indent << "  cpu->cycles += 1ULL; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

bool emit_arm_single_transfer(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0C000000U) != 0x04000000U)
        return false;
    const uint32_t cond = raw >> 28U;
    const bool reg_offset = ((raw >> 25U) & 1U) != 0U;
    const bool pre = ((raw >> 24U) & 1U) != 0U;
    const bool up = ((raw >> 23U) & 1U) != 0U;
    const bool byte = ((raw >> 22U) & 1U) != 0U;
    const bool writeback = ((raw >> 21U) & 1U) != 0U || !pre;
    const bool load = ((raw >> 20U) & 1U) != 0U;
    const uint32_t rn = (raw >> 16U) & 0xFU;
    const uint32_t rd = (raw >> 12U) & 0xFU;
    if (reg_offset && ((raw >> 4U) & 1U) != 0U)
        return false;
    if (rn == 15U && writeback)
        return false;
    if (load && writeback && rn == rd)
        return false;
    if (!load && rd == 15U && byte)
        return false;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ uint32_t _base = "
       << (rn == 15U ? hex32(addr + 8U) : "cpu->r[" + std::to_string(rn) + "]")
       << "; uint8_t _offset_c = cpu->c; (void)_offset_c; uint32_t _off = ";
    if (!reg_offset) {
        os << hex32(raw & 0xFFFU);
    } else {
        const uint32_t rm = raw & 0xFU;
        const std::string rm_expr = rm == 15U ? hex32(addr + 8U) : "cpu->r[" + std::to_string(rm) + "]";
        const uint32_t shift = (raw >> 7U) & 0x1FU;
        const uint32_t type = (raw >> 5U) & 3U;
        os << "nds_shift_imm(" << rm_expr << ", " << type << "U, " << shift << "U, &_offset_c)";
    }
    os << "; uint32_t _addr = _base";
    if (pre)
        os << (up ? " + _off" : " - _off");
    os << ";\n";
    if (load) {
        os << indent << "  uint32_t _value = "
           << (byte ? "nds_bus_read8(cpu, _addr)" : "nds_ldr32(cpu, _addr)") << ";\n";
    } else {
        const std::string value = rd == 15U ? hex32(addr + 12U) : "cpu->r[" + std::to_string(rd) + "]";
        os << indent << "  " << (byte ? "nds_bus_write8(cpu, _addr, (uint8_t)(" : "nds_bus_write32(cpu, _addr & ~3U, ")
           << value << (byte ? "));\n" : ");\n");
    }
    if (writeback)
        os << indent << "  cpu->r[" << rn << "] = _base" << (up ? " + _off" : " - _off") << ";\n";
    if (load) {
        if (rd == 15U) {
            os << indent << "  cpu->cycles += 2ULL; nds_write_pc(cpu, _value, 1); return;\n";
        } else {
            os << indent << "  cpu->r[" << rd << "] = _value;\n";
        }
    }
    os << indent << "  cpu->cycles += " << (load ? "2ULL" : "1ULL") << "; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

bool emit_arm_halfword_transfer(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0E000090U) != 0x00000090U)
        return false;
    const uint32_t cond = raw >> 28U;
    const bool immediate = ((raw >> 22U) & 1U) != 0U;
    const bool pre = ((raw >> 24U) & 1U) != 0U;
    const bool up = ((raw >> 23U) & 1U) != 0U;
    const bool writeback = ((raw >> 21U) & 1U) != 0U || !pre;
    const bool load = ((raw >> 20U) & 1U) != 0U;
    const uint32_t rn = (raw >> 16U) & 0xFU;
    const uint32_t rd = (raw >> 12U) & 0xFU;
    const uint32_t type = (raw >> 5U) & 3U;
    if (type == 0U || (!load && type != 1U) || rd == 15U ||
        (immediate == false && ((raw >> 8U) & 0xFU) != 0U) ||
        (rn == 15U && writeback) || (load && writeback && rn == rd))
        return false;
    const uint32_t offset = immediate ? ((((raw >> 8U) & 0xFU) << 4U) | (raw & 0xFU)) : (raw & 0xFU);
    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ uint32_t _base = "
       << (rn == 15U ? hex32(addr + 8U) : "cpu->r[" + std::to_string(rn) + "]")
       << "; uint32_t _off = " << hex32(offset) << "; uint32_t _addr = _base";
    if (pre)
        os << (up ? " + _off" : " - _off");
    os << ";\n";
    if (load) {
        const char* helper = type == 1U ? "nds_ldrh16" : (type == 2U ? "nds_ldrsb8" : "nds_ldrsh16");
        os << indent << "  uint32_t _value = " << helper << "(cpu, _addr);\n";
    } else {
        os << indent << "  nds_bus_write16(cpu, _addr & ~1U, (uint16_t)cpu->r[" << rd << "]);\n";
    }
    if (writeback)
        os << indent << "  cpu->r[" << rn << "] = _base" << (up ? " + _off" : " - _off") << ";\n";
    if (load)
        os << indent << "  cpu->r[" << rd << "] = _value;\n";
    os << indent << "  cpu->cycles += " << (load ? "2ULL" : "1ULL") << "; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

bool emit_arm_block_transfer(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0E000000U) != 0x08000000U)
        return false;
    const uint32_t cond = raw >> 28U;
    const bool pre = ((raw >> 24U) & 1U) != 0U;
    const bool up = ((raw >> 23U) & 1U) != 0U;
    const bool writeback = ((raw >> 21U) & 1U) != 0U;
    const bool load = ((raw >> 20U) & 1U) != 0U;
    const uint32_t rn = (raw >> 16U) & 0xFU;
    const uint32_t list = raw & 0xFFFFU;
    if (list == 0U || rn == 15U || ((raw >> 22U) & 1U) != 0U ||
        (writeback && load && (list & (1U << rn))))
        return false;
    uint32_t count = 0;
    for (uint32_t bits = list; bits; bits >>= 1U)
        count += bits & 1U;
    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    const std::string base = rn == 15U ? hex32(addr + 8U) : "cpu->r[" + std::to_string(rn) + "]";
    os << indent << "{ uint32_t _base = " << base << "; uint32_t _addr = _base";
    if (up)
        os << (pre ? " + 4U" : "");
    else
        os << " - " << (pre ? hex32(count * 4U) : hex32((count - 1U) * 4U));
    os << ";\n";
    os << indent << "  for (uint32_t _reg = 0U; _reg < 16U; ++_reg) {\n";
    os << indent << "    if ((" << hex32(list) << " & (1U << _reg)) != 0U) {\n";
    if (load)
        os << indent << "      cpu->r[_reg] = nds_bus_read32(cpu, _addr);\n";
    else
        os << indent << "      nds_bus_write32(cpu, _addr, _reg == 15U ? " << hex32(addr + 12U)
           << " : cpu->r[_reg]);\n";
    os << indent << "      _addr += 4U; }\n";
    os << indent << "  }\n";
    if (writeback)
        os << indent << "  cpu->r[" << rn << "] = _base " << (up ? "+" : "-") << " "
           << hex32(count * 4U) << ";\n";
    if (load && (list & (1U << 15U)))
        os << indent << "  cpu->cycles += " << (count + 1U)
           << "ULL; nds_write_pc(cpu, cpu->r[15], 1); return;\n";
    os << indent << "  cpu->cycles += " << (count + 1U) << "ULL; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

// QADD / QSUB / QDADD / QDSUB (ARMv5TE saturating add/subtract).
// Mirrors nds/runtime/src/interpreter.cpp's exec_arm handling bit-for-bit,
// including the Q (sticky overflow) flag side effect of nds_sat32().
bool emit_arm_qadd_family(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0F900FF0U) != 0x01000050U)
        return false;
    const uint32_t cond = raw >> 28U;
    const uint32_t op = (raw >> 21U) & 3U;
    const uint32_t rn = (raw >> 16U) & 0xFU;
    const uint32_t rd = (raw >> 12U) & 0xFU;
    const uint32_t rm = raw & 0xFU;
    (void)addr;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ int64_t _a = (int64_t)(int32_t)cpu->r[" << rm << "];\n";
    os << indent << "  int64_t _b = (int64_t)(int32_t)cpu->r[" << rn << "];\n";
    if (op == 2U || op == 3U)
        os << indent << "  _b = nds_sat32(cpu, _b * 2LL);\n";
    os << indent << "  int64_t _res = " << ((op == 0U || op == 2U) ? "_a + _b" : "_a - _b")
       << ";\n";
    os << indent << "  cpu->r[" << rd << "] = (uint32_t)nds_sat32(cpu, _res);\n";
    os << indent << "  cpu->cycles += 2ULL; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

// Signed 16x16 / 32x16 DSP multiplies (ARMv5TE): SMLAxy, SMLAWy/SMULWy,
// SMLALxy, SMULxy. Mirrors the interpreter's exec_arm handling exactly.
bool emit_arm_dsp_multiply(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0F900090U) != 0x01000080U)
        return false;
    const uint32_t cond = raw >> 28U;
    const uint32_t op = (raw >> 21U) & 3U;
    const uint32_t rd = (raw >> 16U) & 0xFU;
    const uint32_t rn = (raw >> 12U) & 0xFU;
    const uint32_t rs = (raw >> 8U) & 0xFU;
    const uint32_t rm = raw & 0xFU;
    const bool x_hi = (raw & (1U << 5U)) != 0U;
    const bool y_hi = (raw & (1U << 6U)) != 0U;
    (void)addr;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ int16_t _sx = (int16_t)" << (x_hi ? "(cpu->r[" + std::to_string(rm) + "] >> 16U)"
                                                         : "(cpu->r[" + std::to_string(rm) + "] & 0xFFFFU)")
       << ";\n";
    os << indent << "  int16_t _sy = (int16_t)" << (y_hi ? "(cpu->r[" + std::to_string(rs) + "] >> 16U)"
                                                         : "(cpu->r[" + std::to_string(rs) + "] & 0xFFFFU)")
       << ";\n";
    if (op == 0U) {  // SMLAxy
        os << indent << "  int64_t _p = (int64_t)_sx * _sy + (int64_t)(int32_t)cpu->r[" << rn
           << "];\n";
        os << indent << "  if (_p > 0x7FFFFFFFLL || _p < -0x80000000LL) cpu->q = 1U;\n";
        os << indent << "  cpu->r[" << rd << "] = (uint32_t)_p;\n";
    } else if (op == 1U) {  // SMLAWy / SMULWy
        os << indent << "  int64_t _p = ((int64_t)(int32_t)cpu->r[" << rm << "] * _sy) >> 16;\n";
        if (!x_hi) {
            os << indent << "  int64_t _acc = _p + (int64_t)(int32_t)cpu->r[" << rn << "];\n";
            os << indent << "  if (_acc > 0x7FFFFFFFLL || _acc < -0x80000000LL) cpu->q = 1U;\n";
            os << indent << "  cpu->r[" << rd << "] = (uint32_t)_acc;\n";
        } else {
            os << indent << "  cpu->r[" << rd << "] = (uint32_t)_p;\n";
        }
    } else if (op == 2U) {  // SMLALxy
        os << indent << "  int64_t _cur = (int64_t)(((uint64_t)cpu->r[" << rd << "] << 32U) | cpu->r["
           << rn << "]);\n";
        os << indent << "  int64_t _res = _cur + (int64_t)_sx * _sy;\n";
        os << indent << "  cpu->r[" << rn << "] = (uint32_t)(_res & 0xFFFFFFFFULL);\n";
        os << indent << "  cpu->r[" << rd << "] = (uint32_t)((uint64_t)_res >> 32U);\n";
    } else {  // SMULxy
        os << indent << "  cpu->r[" << rd << "] = (uint32_t)((int32_t)_sx * (int32_t)_sy);\n";
    }
    os << indent << "  cpu->cycles += 2ULL; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

// Plain MUL / MLA.
bool emit_arm_mul(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0FC000F0U) != 0x00000090U)
        return false;
    const uint32_t cond = raw >> 28U;
    const bool acc = (raw & (1U << 21U)) != 0U;
    const bool set_flags = (raw & (1U << 20U)) != 0U;
    const uint32_t rd = (raw >> 16U) & 0xFU;
    const uint32_t rn = (raw >> 12U) & 0xFU;
    const uint32_t rs = (raw >> 8U) & 0xFU;
    const uint32_t rm = raw & 0xFU;
    (void)addr;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ uint32_t _res = cpu->r[" << rm << "] * cpu->r[" << rs << "];\n";
    if (acc)
        os << indent << "  _res += cpu->r[" << rn << "];\n";
    os << indent << "  cpu->r[" << rd << "] = _res;\n";
    if (set_flags)
        os << indent << "  nds_set_nz(cpu, _res);\n";
    os << indent << "  cpu->cycles += 2ULL; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

// Multiply Long: UMULL / UMLAL / SMULL / SMLAL.
bool emit_arm_mul_long(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0F8000F0U) != 0x00800090U)
        return false;
    const uint32_t cond = raw >> 28U;
    const bool is_signed = (raw & (1U << 22U)) != 0U;
    const bool acc = (raw & (1U << 21U)) != 0U;
    const bool set_flags = (raw & (1U << 20U)) != 0U;
    const uint32_t rd_hi = (raw >> 16U) & 0xFU;
    const uint32_t rd_lo = (raw >> 12U) & 0xFU;
    const uint32_t rs = (raw >> 8U) & 0xFU;
    const uint32_t rm = raw & 0xFU;
    (void)addr;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ uint64_t _res = " ;
    if (is_signed) {
        os << "(uint64_t)((int64_t)(int32_t)cpu->r[" << rm << "] * (int64_t)(int32_t)cpu->r[" << rs
           << "]);\n";
    } else {
        os << "(uint64_t)cpu->r[" << rm << "] * (uint64_t)cpu->r[" << rs << "];\n";
    }
    if (acc)
        os << indent << "  _res += ((uint64_t)cpu->r[" << rd_hi << "] << 32U) | cpu->r[" << rd_lo
           << "];\n";
    os << indent << "  cpu->r[" << rd_lo << "] = (uint32_t)(_res & 0xFFFFFFFFULL);\n";
    os << indent << "  cpu->r[" << rd_hi << "] = (uint32_t)(_res >> 32U);\n";
    if (set_flags) {
        os << indent << "  cpu->n = (uint8_t)((_res >> 63U) & 1U); cpu->z = (uint8_t)(_res == 0ULL);\n";
    }
    os << indent << "  cpu->cycles += 3ULL; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

// LDRD / STRD (ARMv5TE doubleword transfer): L=0, SH=10 (LDRD) or SH=11 (STRD).
bool emit_arm_ldrd_strd(std::ostringstream& os, uint32_t raw, uint32_t addr) {
    if ((raw & 0x0E000090U) != 0x00000090U)
        return false;
    if (((raw >> 20U) & 1U) != 0U)
        return false;  // L must be 0: L=1 here is LDRH/LDRSB/LDRSH, handled elsewhere
    const uint32_t sh = (raw >> 5U) & 3U;
    if (sh != 2U && sh != 3U)
        return false;
    const bool is_ldrd = (sh == 2U);
    const uint32_t cond = raw >> 28U;
    const bool immediate = ((raw >> 22U) & 1U) != 0U;
    const bool pre = ((raw >> 24U) & 1U) != 0U;
    const bool up = ((raw >> 23U) & 1U) != 0U;
    const bool writeback = ((raw >> 21U) & 1U) != 0U || !pre;
    const uint32_t rn = (raw >> 16U) & 0xFU;
    const uint32_t rd = (raw >> 12U) & 0xFU;
    const uint32_t rd2 = (rd + 1U) & 0xFU;
    if (rn == 15U && writeback)
        return false;
    const uint32_t offset = immediate ? ((((raw >> 8U) & 0xFU) << 4U) | (raw & 0xFU)) : 0U;

    if (cond != 0xEU)
        os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
    const char* indent = cond == 0xEU ? "    " : "        ";
    os << indent << "{ uint32_t _base = "
       << (rn == 15U ? hex32(addr + 8U) : "cpu->r[" + std::to_string(rn) + "]")
       << "; uint32_t _off = ";
    if (immediate) {
        os << hex32(offset);
    } else {
        os << "cpu->r[" << (raw & 0xFU) << "]";
    }
    os << "; uint32_t _addr = _base";
    if (pre)
        os << (up ? " + _off" : " - _off");
    os << ";\n";
    if (is_ldrd) {
        os << indent << "  cpu->r[" << rd << "] = nds_bus_read32(cpu, _addr & ~3U);\n";
        os << indent << "  cpu->r[" << rd2 << "] = nds_bus_read32(cpu, (_addr & ~3U) + 4U);\n";
    } else {
        os << indent << "  nds_bus_write32(cpu, _addr & ~3U, cpu->r[" << rd << "]);\n";
        os << indent << "  nds_bus_write32(cpu, (_addr & ~3U) + 4U, cpu->r[" << rd2 << "]);\n";
    }
    if (writeback && rn != 15U)
        os << indent << "  cpu->r[" << rn << "] = _base" << (up ? " + _off" : " - _off") << ";\n";
    os << indent << "  cpu->cycles += " << (is_ldrd ? "3ULL" : "2ULL") << "; }\n";
    if (cond != 0xEU)
        os << "    }\n";
    return true;
}

void emit_function_body(std::ostringstream& os, const Function& fn, const ProgramCFG& cfg) {
    (void)cfg;
    std::set<uint32_t> needed_labels;
    needed_labels.insert(fn.entry_addr);
    for (const auto& [addr, ins] : fn.instructions) {
        (void)addr;
        if (ins.has_branch_target && fn.instructions.count(ins.branch_target) != 0U) {
            needed_labels.insert(ins.branch_target);
        }
    }

    os << "void " << fn.c_symbol() << "(NdsCpuState* cpu) {\n";
    os << "    goto L_" << std::hex << std::uppercase << fn.entry_addr << std::dec << ";\n";

    for (const auto& [addr, ins] : fn.instructions) {
        if (needed_labels.count(addr) != 0U) {
            os << "L_" << std::hex << std::uppercase << addr << std::dec << ":\n";
        }
        os << "    cpu->r[15] = 0x" << std::hex << addr << "U;\n" << std::dec;
        os << "    if (cpu->cycles >= cpu->next_event) { nds_runtime_poll(cpu); "
              "if (cpu->halted == 2U) return; }\n";

        if (!ins.thumb) {
            const uint32_t w = ins.raw;
            const uint32_t cond = w >> 28U;
            // ARM BL / BLX <label>
            if (cond == 0xFU && ((w & 0xFE000000U) == 0xFA000000U)) {
                os << "    cpu->r[14] = 0x" << std::hex << (addr + 4U)
                   << "U; cpu->cycles += 3ULL;\n"
                   << "    nds_runtime_dispatch(cpu, 0x" << (ins.branch_target | 1U) << "U, 0x"
                   << addr << "U);\n"
                   << "    if (cpu->r[15] != 0x" << (addr + 4U)
                   << "U || cpu->thumb != 0U || cpu->halted == 2U) return;\n"
                   << std::dec;
                continue;
            }
            if (cond != 0xFU && ((w & 0x0E000000U) == 0x0A000000U)) {
                const bool is_bl = (w & 0x01000000U) != 0U;
                const bool is_local = (!is_bl) && (fn.instructions.count(ins.branch_target) != 0U);
                if (cond != 0xEU) {
                    os << "    if (nds_cond_passed(cpu, " << cond << "U)) {\n";
                }
                if (is_bl) {
                    os << "        cpu->r[14] = 0x" << std::hex << (addr + 4U)
                       << "U; cpu->cycles += 3ULL;\n"
                       << "        nds_runtime_dispatch(cpu, 0x" << ins.branch_target << "U, 0x"
                       << addr << "U);\n"
                       << "        if (cpu->r[15] != 0x" << (addr + 4U)
                       << "U || cpu->thumb != 0U || cpu->halted == 2U) return;\n"
                       << std::dec;
                } else if (is_local) {
                    os << "        cpu->cycles += 3ULL; goto L_" << std::hex << std::uppercase
                       << ins.branch_target << std::dec << ";\n";
                } else {
                    os << "        cpu->cycles += 3ULL; nds_runtime_dispatch(cpu, 0x" << std::hex
                       << ins.branch_target << "U, 0x" << addr << "U); return;\n"
                       << std::dec;
                }
                if (cond != 0xEU) {
                    os << "    }\n";
                } else if (!is_bl) {
                    continue;
                }
                continue;
            }
            // ARM BX LR -> return
            if (w == 0xE12FFF1EU) {
                os << "    cpu->thumb = (uint8_t)(cpu->r[14] & 1U); "
                   << "cpu->r[15] = cpu->thumb ? (cpu->r[14] & ~1U) : (cpu->r[14] & ~3U); "
                   << "cpu->cycles += 3ULL; return;\n";
                continue;
            }
            // ARM CLZ
            if ((w & 0x0FFF0FF0U) == 0x016F0F10U) {
                const uint32_t rd = (w >> 12U) & 0xFU;
                const uint32_t rm = w & 0xFU;
                if (cond != 0xEU)
                    os << "    if (nds_cond_passed(cpu, " << cond << "U)) ";
                os << "cpu->r[" << rd << "] = nds_clz32(cpu->r[" << rm
                   << "]); cpu->cycles += 2ULL;\n";
                continue;
            }
            // ARM data-processing ALU and test instructions.
            if (emit_arm_single_transfer(os, w, addr) || emit_arm_halfword_transfer(os, w, addr) ||
                emit_arm_block_transfer(os, w, addr) || emit_arm_ldrd_strd(os, w, addr)) {
                continue;
            }
            // ARMv5TE DSP extensions must be tried before the generic ALU/multiply
            // lifters below, since their encodings overlap (e.g. SMULxy/SMLAxy has
            // bit4==0 and is not excluded by emit_arm_data_processing()'s guards).
            if (emit_arm_qadd_family(os, w, addr) || emit_arm_dsp_multiply(os, w, addr) ||
                emit_arm_mul_long(os, w, addr) || emit_arm_mul(os, w, addr)) {
                continue;
            }
            if (emit_arm_data_processing(os, w, addr)) {
                continue;
            }
        } else {
            // Thumb 32-bit BL / BLX
            if (ins.is_thumb_bl32 || ins.is_thumb_blx32) {
                const bool target_thumb = ins.is_thumb_bl32;
                os << "    cpu->r[14] = 0x" << std::hex << ((addr + 4U) | 1U)
                   << "U; cpu->cycles += 4ULL;\n"
                   << "    nds_runtime_dispatch(cpu, 0x"
                   << (ins.branch_target | (target_thumb ? 1U : 0U)) << "U, 0x" << addr << "U);\n"
                   << "    if (cpu->r[15] != 0x" << (addr + 4U)
                   << "U || cpu->thumb != 1U || cpu->halted == 2U) return;\n"
                   << std::dec;
                continue;
            }
            // Thumb BX LR -> return
            if (ins.raw == 0x4770U) {
                os << "    cpu->thumb = (uint8_t)(cpu->r[14] & 1U); "
                   << "cpu->r[15] = cpu->thumb ? (cpu->r[14] & ~1U) : (cpu->r[14] & ~3U); "
                   << "cpu->cycles += 3ULL; return;\n";
                continue;
            }
            // Thumb local B / Bcc
            if (ins.has_branch_target && fn.instructions.count(ins.branch_target) != 0U) {
                if ((ins.raw >> 12U) == 0x0DU) {
                    const uint32_t cond = (ins.raw >> 8U) & 0xFU;
                    os << "    if (nds_cond_passed(cpu, " << cond << "U)) { cpu->cycles += 3ULL; "
                       << "goto L_" << std::hex << std::uppercase << ins.branch_target << std::dec
                       << "; }\n";
                    continue;
                }
                if ((ins.raw >> 11U) == 0x1CU) {
                    os << "    cpu->cycles += 3ULL; goto L_" << std::hex << std::uppercase
                       << ins.branch_target << std::dec << ";\n";
                    continue;
                }
            }
        }

        // Exact hardware fallback step for remaining instructions (ensures 100% ARMv5TE/CP15
        // fidelity)
        const uint32_t next_pc = addr + ins.length;
        os << "    nds_runtime_step(cpu);\n";
        os << "    if (cpu->r[15] != 0x" << std::hex << next_pc
           << "U || cpu->thumb != " << (ins.thumb ? 1 : 0) << "U) return;\n"
           << std::dec;
    }

    os << "}\n\n";
}

}  // namespace

EmitResult emit_nds_c99(const ProgramCFG& cfg, const GameConfig& config,
                        const std::filesystem::path& out_dir, const std::string& rom_sha1,
                        const std::string& default_rom_path) {
    // [game].interpreter_only emits an empty dispatch table, so the binary runs
    // every instruction on the interpreter.
    static const decltype(cfg.functions) kNoFunctions;
    const auto& functions = config.interpreter_only ? kNoFunctions : cfg.functions;
    // [output].split_every: functions per translation unit.
    const size_t funcs_per_file = std::max<size_t>(1U, config.split_every);
    std::filesystem::create_directories(out_dir);

    EmitResult res{};

    // 1. recomp_funcs.h
    {
        std::ofstream hdr(out_dir / "recomp_funcs.h");
        hdr << "#pragma once\n"
            << "#include \"nds/cpu_state.h\"\n\n";
        for (const auto& [key, fn] : functions) {
            hdr << "void " << fn.c_symbol() << "(NdsCpuState* cpu);\n";
        }
        ++res.files_written;
    }

    // 2. Partitioned recomp_funcs_<N>.c
    std::vector<const Function*> all_fns;
    all_fns.reserve(functions.size());
    for (const auto& [key, fn] : functions) {
        all_fns.push_back(&fn);
    }

    const size_t chunks = (all_fns.size() + funcs_per_file - 1U) / funcs_per_file;
    const size_t num_files = (chunks == 0U) ? 1U : chunks;

    for (size_t chunk = 0; chunk < num_files; ++chunk) {
        std::ostringstream os;
        os << "#include \"recomp_funcs.h\"\n\n";
        const size_t begin = chunk * funcs_per_file;
        const size_t end = std::min(begin + funcs_per_file, all_fns.size());
        for (size_t i = begin; i < end; ++i) {
            emit_function_body(os, *all_fns[i], cfg);
            ++res.functions_emitted;
            res.instructions_emitted += all_fns[i]->instructions.size();
        }
        std::ofstream cf(out_dir / ("recomp_funcs_" + std::to_string(chunk) + ".c"));
        cf << os.str();
        ++res.files_written;
    }

    // 3. recomp_dispatch.c
    {
        std::ofstream disp(out_dir / "recomp_dispatch.c");
        disp << "#include \"recomp_funcs.h\"\n\n";
        disp << "const char* g_nds_expected_rom_sha1 = \"" << escape_c_str(rom_sha1) << "\";\n";
        disp << "const char* g_nds_default_rom_path = \"" << escape_c_str(default_rom_path)
             << "\";\n\n";
        disp << "const NdsRecompFuncEntry g_nds_recomp_functions[] = {\n";
        for (const auto* fn : all_fns) {
            char line[128];
            std::snprintf(line, sizeof(line), "    { 0x%08XU, %uU, %s },\n", fn->entry_addr,
                          fn->thumb ? 1U : 0U, fn->c_symbol().c_str());
            disp << line;
        }
        if (all_fns.empty()) {
            disp << "    { 0U, 0U, NULL },\n";
        }
        disp << "};\n\n";
        disp << "const size_t g_nds_recomp_function_count = " << all_fns.size() << "U;\n";
        ++res.files_written;
    }

    return res;
}

}  // namespace dragon::ndsrecomp
