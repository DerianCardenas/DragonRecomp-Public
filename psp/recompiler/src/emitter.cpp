#include "psprecomp/emitter.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace dragon::psprecomp {

namespace {

std::string hex32(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08XU", v);
    return buf;
}

std::string func_symbol(uint32_t addr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "func_%08X", addr);
    return buf;
}

std::string escape_c_string(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8U);
    for (char c : s) {
        if (c == '\\')
            out += "\\\\";
        else if (c == '"')
            out += "\\\"";
        else
            out.push_back(c);
    }
    return out;
}

void emit_non_branch_stmt(std::ostringstream& os, const dragon::mips::DecodedMips& d,
                          const char* indent) {
    using dragon::mips::MipsOp;
    auto gpr = [](uint8_t r) -> std::string {
        if (r == 0)
            return "0U";
        return "cpu->gpr[" + std::to_string(r) + "]";
    };
    auto set_gpr = [&](uint8_t r, const std::string& expr) {
        if (r != 0)
            os << indent << "cpu->gpr[" << static_cast<unsigned>(r) << "] = " << expr << ";\n";
    };
    const int32_t simm = static_cast<int32_t>(d.simm);

    switch (d.op) {
        case MipsOp::Nop:
        case MipsOp::Sync:
        case MipsOp::Cache:
        case MipsOp::Vflush:
        case MipsOp::Break:
            break;

        case MipsOp::Halt:
            os << indent << "cpu->halted = 1U; return;\n";
            break;

        case MipsOp::Sll:
            set_gpr(d.rd, "(" + gpr(d.rt) + " << " + std::to_string(d.sa) + "U)");
            break;
        case MipsOp::Srl:
            set_gpr(d.rd, "(" + gpr(d.rt) + " >> " + std::to_string(d.sa) + "U)");
            break;
        case MipsOp::Sra:
            set_gpr(d.rd, "(uint32_t)((int32_t)" + gpr(d.rt) + " >> " + std::to_string(d.sa) + ")");
            break;
        case MipsOp::Sllv:
            set_gpr(d.rd, "(" + gpr(d.rt) + " << (" + gpr(d.rs) + " & 31U))");
            break;
        case MipsOp::Srlv:
            set_gpr(d.rd, "(" + gpr(d.rt) + " >> (" + gpr(d.rs) + " & 31U))");
            break;
        case MipsOp::Srav:
            set_gpr(d.rd, "(uint32_t)((int32_t)" + gpr(d.rt) + " >> (" + gpr(d.rs) + " & 31U))");
            break;
        case MipsOp::Rotr:
            set_gpr(d.rd, "psp_rotr32(" + gpr(d.rt) + ", " + std::to_string(d.sa) + "U)");
            break;
        case MipsOp::Rotrv:
            set_gpr(d.rd, "psp_rotr32(" + gpr(d.rt) + ", " + gpr(d.rs) + ")");
            break;

        case MipsOp::Add:
        case MipsOp::Addu:
            set_gpr(d.rd, "(" + gpr(d.rs) + " + " + gpr(d.rt) + ")");
            break;
        case MipsOp::Sub:
        case MipsOp::Subu:
            set_gpr(d.rd, "(" + gpr(d.rs) + " - " + gpr(d.rt) + ")");
            break;
        case MipsOp::Addi:
        case MipsOp::Addiu:
            set_gpr(d.rt, "(" + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) + "))");
            break;
        case MipsOp::And:
            set_gpr(d.rd, "(" + gpr(d.rs) + " & " + gpr(d.rt) + ")");
            break;
        case MipsOp::Or:
            set_gpr(d.rd, "(" + gpr(d.rs) + " | " + gpr(d.rt) + ")");
            break;
        case MipsOp::Xor:
            set_gpr(d.rd, "(" + gpr(d.rs) + " ^ " + gpr(d.rt) + ")");
            break;
        case MipsOp::Nor:
            set_gpr(d.rd, "(~(" + gpr(d.rs) + " | " + gpr(d.rt) + "))");
            break;
        case MipsOp::Andi:
            set_gpr(d.rt, "(" + gpr(d.rs) + " & " + hex32(d.imm) + ")");
            break;
        case MipsOp::Ori:
            set_gpr(d.rt, "(" + gpr(d.rs) + " | " + hex32(d.imm) + ")");
            break;
        case MipsOp::Xori:
            set_gpr(d.rt, "(" + gpr(d.rs) + " ^ " + hex32(d.imm) + ")");
            break;
        case MipsOp::Lui:
            set_gpr(d.rt, hex32(static_cast<uint32_t>(d.imm) << 16U));
            break;
        case MipsOp::Slt:
            set_gpr(d.rd, "((int32_t)" + gpr(d.rs) + " < (int32_t)" + gpr(d.rt) + " ? 1U : 0U)");
            break;
        case MipsOp::Sltu:
            set_gpr(d.rd, "(" + gpr(d.rs) + " < " + gpr(d.rt) + " ? 1U : 0U)");
            break;
        case MipsOp::Slti:
            set_gpr(d.rt, "((int32_t)" + gpr(d.rs) + " < " + std::to_string(simm) + " ? 1U : 0U)");
            break;
        case MipsOp::Sltiu:
            set_gpr(d.rt,
                    "(" + gpr(d.rs) + " < (uint32_t)(" + std::to_string(simm) + ") ? 1U : 0U)");
            break;

        case MipsOp::Movz:
            if (d.rd != 0) {
                os << indent << "if (" << gpr(d.rt) << " == 0U) cpu->gpr["
                   << static_cast<unsigned>(d.rd) << "] = " << gpr(d.rs) << ";\n";
            }
            break;
        case MipsOp::Movn:
            if (d.rd != 0) {
                os << indent << "if (" << gpr(d.rt) << " != 0U) cpu->gpr["
                   << static_cast<unsigned>(d.rd) << "] = " << gpr(d.rs) << ";\n";
            }
            break;
        case MipsOp::Max:
            set_gpr(d.rd, "((int32_t)" + gpr(d.rs) + " > (int32_t)" + gpr(d.rt) + " ? " +
                              gpr(d.rs) + " : " + gpr(d.rt) + ")");
            break;
        case MipsOp::Min:
            set_gpr(d.rd, "((int32_t)" + gpr(d.rs) + " < (int32_t)" + gpr(d.rt) + " ? " +
                              gpr(d.rs) + " : " + gpr(d.rt) + ")");
            break;
        case MipsOp::Seb:
            set_gpr(d.rd, "(uint32_t)(int32_t)(int8_t)(" + gpr(d.rt) + " & 0xFFU)");
            break;
        case MipsOp::Seh:
            set_gpr(d.rd, "(uint32_t)(int32_t)(int16_t)(" + gpr(d.rt) + " & 0xFFFFU)");
            break;
        case MipsOp::Wsbh:
            set_gpr(d.rd, "(((" + gpr(d.rt) + " & 0x00FF00FFU) << 8U) | ((" + gpr(d.rt) +
                              " & 0xFF00FF00U) >> 8U))");
            break;
        case MipsOp::Wsbw:
            set_gpr(d.rd, "(((" + gpr(d.rt) + " & 0x000000FFU) << 24U) | ((" + gpr(d.rt) +
                              " & 0x0000FF00U) << 8U) | ((" + gpr(d.rt) +
                              " & 0x00FF0000U) >> 8U) | ((" + gpr(d.rt) +
                              " & 0xFF000000U) >> 24U))");
            break;

        case MipsOp::Mult:
            os << indent << "{ int64_t _p = (int64_t)(int32_t)" << gpr(d.rs)
               << " * (int64_t)(int32_t)" << gpr(d.rt)
               << "; cpu->lo = (uint32_t)_p; cpu->hi = (uint32_t)((uint64_t)_p >> 32U); }\n";
            break;
        case MipsOp::Multu:
            os << indent << "{ uint64_t _p = (uint64_t)" << gpr(d.rs) << " * (uint64_t)"
               << gpr(d.rt) << "; cpu->lo = (uint32_t)_p; cpu->hi = (uint32_t)(_p >> 32U); }\n";
            break;
        case MipsOp::Div:
            os << indent << "{ int32_t _a = (int32_t)" << gpr(d.rs) << ", _b = (int32_t)"
               << gpr(d.rt)
               << "; if (_b != 0 && !(_a == (-2147483647 - 1) && _b == -1)) { cpu->lo = "
                  "(uint32_t)(_a / _b); cpu->hi = (uint32_t)(_a % _b); } }\n";
            break;
        case MipsOp::Divu:
            os << indent << "{ uint32_t _a = " << gpr(d.rs) << ", _b = " << gpr(d.rt)
               << "; if (_b != 0U) { cpu->lo = _a / _b; cpu->hi = _a % _b; } }\n";
            break;
        case MipsOp::Mfhi:
            set_gpr(d.rd, "cpu->hi");
            break;
        case MipsOp::Mthi:
            os << indent << "cpu->hi = " << gpr(d.rs) << ";\n";
            break;
        case MipsOp::Mflo:
            set_gpr(d.rd, "cpu->lo");
            break;
        case MipsOp::Mtlo:
            os << indent << "cpu->lo = " << gpr(d.rs) << ";\n";
            break;

        // Loads & Stores
        case MipsOp::Lb:
            set_gpr(d.rt, "(uint32_t)(int32_t)(int8_t)psp_read8(cpu, " + gpr(d.rs) +
                              " + (uint32_t)(" + std::to_string(simm) + "))");
            break;
        case MipsOp::Lbu:
            set_gpr(d.rt, "(uint32_t)psp_read8(cpu, " + gpr(d.rs) + " + (uint32_t)(" +
                              std::to_string(simm) + "))");
            break;
        case MipsOp::Lh:
            set_gpr(d.rt, "(uint32_t)(int32_t)(int16_t)psp_read16(cpu, " + gpr(d.rs) +
                              " + (uint32_t)(" + std::to_string(simm) + "))");
            break;
        case MipsOp::Lhu:
            set_gpr(d.rt, "(uint32_t)psp_read16(cpu, " + gpr(d.rs) + " + (uint32_t)(" +
                              std::to_string(simm) + "))");
            break;
        case MipsOp::Lw:
        case MipsOp::Ll:
            set_gpr(d.rt, "psp_read32(cpu, " + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) +
                              "))");
            break;
        case MipsOp::Lwl:
            set_gpr(d.rt, "psp_lwl(cpu, " + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) +
                              "), " + gpr(d.rt) + ")");
            break;
        case MipsOp::Lwr:
            set_gpr(d.rt, "psp_lwr(cpu, " + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) +
                              "), " + gpr(d.rt) + ")");
            break;
        case MipsOp::Sb:
            os << indent << "psp_write8(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm
               << "), (uint8_t)(" << gpr(d.rt) << " & 0xFFU));\n";
            break;
        case MipsOp::Sh:
            os << indent << "psp_write16(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm
               << "), (uint16_t)(" << gpr(d.rt) << " & 0xFFFFU));\n";
            break;
        case MipsOp::Sw:
            os << indent << "psp_write32(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << "), "
               << gpr(d.rt) << ");\n";
            break;
        case MipsOp::Swl:
            os << indent << "psp_swl(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << "), "
               << gpr(d.rt) << ");\n";
            break;
        case MipsOp::Swr:
            os << indent << "psp_swr(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << "), "
               << gpr(d.rt) << ");\n";
            break;

        case MipsOp::Syscall:
            os << indent << "psp_hle_syscall(cpu, " << hex32(d.syscall_code) << ");\n";
            os << indent << "if (cpu->halted || cpu->vblank_yield) return;\n";
            break;

        // Basic FPU ops inlined directly in C99
        case MipsOp::AddS:
            os << indent << "cpu->f[" << static_cast<unsigned>(d.sa) << "] = cpu->f["
               << static_cast<unsigned>(d.rd) << "] + cpu->f[" << static_cast<unsigned>(d.rt)
               << "];\n";
            break;
        case MipsOp::SubS:
            os << indent << "cpu->f[" << static_cast<unsigned>(d.sa) << "] = cpu->f["
               << static_cast<unsigned>(d.rd) << "] - cpu->f[" << static_cast<unsigned>(d.rt)
               << "];\n";
            break;
        case MipsOp::MulS:
            os << indent << "cpu->f[" << static_cast<unsigned>(d.sa) << "] = cpu->f["
               << static_cast<unsigned>(d.rd) << "] * cpu->f[" << static_cast<unsigned>(d.rt)
               << "];\n";
            break;
        case MipsOp::DivS:
            os << indent << "cpu->f[" << static_cast<unsigned>(d.sa) << "] = cpu->f["
               << static_cast<unsigned>(d.rd) << "] / cpu->f[" << static_cast<unsigned>(d.rt)
               << "];\n";
            break;
        case MipsOp::MovS:
            os << indent << "cpu->f[" << static_cast<unsigned>(d.sa) << "] = cpu->f["
               << static_cast<unsigned>(d.rd) << "];\n";
            break;
        case MipsOp::NegS:
            os << indent << "cpu->f[" << static_cast<unsigned>(d.sa) << "] = -cpu->f["
               << static_cast<unsigned>(d.rd) << "];\n";
            break;

        default:
            // Fallback to interpreter for Allegrex bitops (clz/clo/ext/ins/bitrev/madd/msub) & VFPU
            os << indent << "psp_exec_fallback_insn(cpu, " << hex32(d.raw) << ", " << hex32(d.pc)
               << ");\n";
            break;
    }
}

std::string branch_cond_expr(const dragon::mips::DecodedMips& d) {
    using dragon::mips::MipsOp;
    auto gpr = [](uint8_t r) -> std::string {
        return (r == 0) ? "0U" : ("cpu->gpr[" + std::to_string(r) + "]");
    };
    switch (d.op) {
        case MipsOp::Beq:
        case MipsOp::Beql:
            return "(" + gpr(d.rs) + " == " + gpr(d.rt) + ")";
        case MipsOp::Bne:
        case MipsOp::Bnel:
            return "(" + gpr(d.rs) + " != " + gpr(d.rt) + ")";
        case MipsOp::Blez:
        case MipsOp::Blezl:
            return "((int32_t)" + gpr(d.rs) + " <= 0)";
        case MipsOp::Bgtz:
        case MipsOp::Bgtzl:
            return "((int32_t)" + gpr(d.rs) + " > 0)";
        case MipsOp::Bltz:
        case MipsOp::Bltzl:
        case MipsOp::Bltzal:
        case MipsOp::Bltzall:
            return "((int32_t)" + gpr(d.rs) + " < 0)";
        case MipsOp::Bgez:
        case MipsOp::Bgezl:
        case MipsOp::Bgezal:
        case MipsOp::Bgezall:
            return "((int32_t)" + gpr(d.rs) + " >= 0)";
        case MipsOp::Bc1f:
        case MipsOp::Bc1fl:
            return "(((cpu->fcr31 >> 23U) & 1U) == 0U)";
        case MipsOp::Bc1t:
        case MipsOp::Bc1tl:
            return "(((cpu->fcr31 >> 23U) & 1U) != 0U)";
        default:
            return "0";
    }
}

bool is_call(const dragon::mips::DecodedMips& d) {
    using dragon::mips::MipsOp;
    return d.op == MipsOp::Jal || d.op == MipsOp::Jalr || (d.is_branch && d.is_call);
}

// Whether the control transfer `d` of `fn` can reach code that blocks: a
// blocking import, a function that may yield, or a target unknown here.
bool target_may_yield(const dragon::mips::DecodedMips& d, const PspFunction& fn, const PspCfg& cfg,
                      const std::set<uint32_t>& yielding) {
    using dragon::mips::MipsOp;
    if (d.op == MipsOp::Jalr || (d.op == MipsOp::Jr && !d.is_return)) {
        return true;
    }
    if (d.op != MipsOp::Jal && d.op != MipsOp::J && !(d.is_branch && d.is_call)) {
        return false;
    }
    if (d.op != MipsOp::Jal && fn.local_labels.count(d.target) != 0U) {
        return false;  // a jump within the function
    }
    if (cfg.functions.count(d.target) != 0U) {
        return yielding.count(d.target) != 0U;
    }
    return cfg.stub_addresses.count(d.target) == 0U || cfg.blocking_stubs.count(d.target) != 0U;
}

// Guest addresses where a suspended thread can come back into the middle of a
// function: after a syscall, and after a call that may yield. Each maps to the
// function that resumes there (Spec 008, task 5.4;
// .orchestrator/research/psp-lifecycle-runtime.md).
std::map<uint32_t, uint32_t> find_resume_points(const std::map<uint32_t, PspFunction>& functions,
                                                const PspCfg& cfg) {
    using dragon::mips::MipsOp;
    std::set<uint32_t> yielding;
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& [addr, fn] : functions) {
            if (yielding.count(addr) != 0U) {
                continue;
            }
            for (const auto& [pc, d] : fn.instructions) {
                (void)pc;
                if (d.op == MipsOp::Syscall || target_may_yield(d, fn, cfg, yielding)) {
                    yielding.insert(addr);
                    changed = true;
                    break;
                }
            }
        }
    }

    std::map<uint32_t, uint32_t> points;  // resume address -> owning function
    for (const auto& [addr, fn] : functions) {
        for (const auto& [pc, d] : fn.instructions) {
            uint32_t resume = 0U;
            if (d.op == MipsOp::Syscall) {
                resume = pc + 4U;
            } else if (is_call(d) && target_may_yield(d, fn, cfg, yielding)) {
                resume = pc + 8U;
            }
            if (resume != 0U && functions.count(resume) == 0U &&
                fn.instructions.count(resume) != 0U) {
                points.emplace(resume, addr);
            }
        }
    }
    return points;
}

void emit_function(std::ostringstream& os, const PspFunction& fn, const PspCfg& cfg,
                   const std::set<uint32_t>& resume_points) {
    using dragon::mips::MipsOp;
    const std::string name = func_symbol(fn.entry_addr);
    if (resume_points.empty()) {
        os << "void " << name << "(PspCpuState* cpu) {\n";
    } else {
        os << "static void " << name << "_body(PspCpuState* cpu, uint32_t _resume) {\n";
    }
    os << "    uint64_t _cycle_slice_start = cpu->cycles;\n";
    os << "    (void)_cycle_slice_start;\n";  // only loops read it
    if (!resume_points.empty()) {
        os << "    switch (_resume) {\n";
        for (const uint32_t pc : resume_points) {
            char lbl[32];
            std::snprintf(lbl, sizeof(lbl), "R_%08X", pc);
            os << "        case " << hex32(pc) << ": goto " << lbl << ";\n";
        }
        os << "        default: break;\n";
        os << "    }\n";
    }
    if (fn.entry_addr == 0x08BBDA6CU) {
        os << "    { const char* _trace_path = getenv(\"DRAGON_PSP_TRACE_FILE\");\n";
        os << "      if (_trace_path && *_trace_path) { FILE* _trace = fopen(_trace_path, \"a\");\n";
        os << "        if (_trace) { const uint32_t _next_off = cpu->gpr[6] ? 20U : 16U;\n";
        os << "          const uint32_t _first_off = cpu->gpr[6] ? 36U : 32U;\n";
        os << "          uint32_t _node = psp_read32(cpu, cpu->gpr[4] + _first_off);\n";
        os << "          fprintf(_trace, \"entry pc=%08X a0=%08X a1=%08X a2=%08X a3=%08X ra=%08X first=%08X\\n\", 0x08BBDA6CU, cpu->gpr[4], cpu->gpr[5], cpu->gpr[6], cpu->gpr[7], cpu->gpr[31], _node);\n";
        os << "          for (uint32_t _i = 0; _i < 8U && _node; ++_i) { const uint32_t _key = psp_read32(cpu, _node + 4U); const uint32_t _next = psp_read32(cpu, _node + _next_off);\n";
        os << "            fprintf(_trace, \"node[%u]=%08X key=%08X next=%08X\\n\", _i, _node, _key, _next); _node = _next; }\n";
        os << "          fflush(_trace); fclose(_trace); } } }\n";
    }

    std::set<uint32_t> skip_delay_slots;
    for (auto it = fn.instructions.begin(); it != fn.instructions.end(); ++it) {
        const uint32_t pc = it->first;
        const auto& d = it->second;

        if (resume_points.count(pc) != 0U) {
            char lbl[32];
            std::snprintf(lbl, sizeof(lbl), "R_%08X", pc);
            os << lbl << ":;\n";
        }

        if (skip_delay_slots.count(pc) != 0U) {
            if (fn.local_labels.count(pc) == 0U)
                continue;
        }

        if (fn.local_labels.count(pc) != 0U) {
            char lbl[32];
            std::snprintf(lbl, sizeof(lbl), "L_%08X", pc);
            os << lbl << ":;\n";
        }

        os << "    cpu->cycles += 1ULL;\n";

        if (!d.has_delay_slot) {
            emit_non_branch_stmt(os, d, "    ");
            continue;
        }

        // Look up delay-slot instruction at pc + 4
        const auto ds_it = fn.instructions.find(pc + 4U);
        const bool has_ds = (ds_it != fn.instructions.end());
        if (has_ds)
            skip_delay_slots.insert(pc + 4U);

        if (d.op == MipsOp::Jal) {
            os << "    cpu->gpr[31] = " << hex32(pc + 8U) << ";\n";
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "    ");
            os << "    cpu->pc = " << hex32(pc + 8U) << "; cpu->npc = " << hex32(pc + 12U) << ";\n";
            if (cfg.functions.count(d.target) != 0U) {
                os << "    " << func_symbol(d.target) << "(cpu);\n";
            } else {
                os << "    psp_runtime_dispatch(cpu, " << hex32(d.target) << ");\n";
            }
            os << "    if (cpu->halted || cpu->vblank_yield) return;\n";
        } else if (d.op == MipsOp::Jalr) {
            os << "    { uint32_t _t = cpu->gpr[" << static_cast<unsigned>(d.rs) << "]; ";
            if (d.rd != 0)
                os << "cpu->gpr[" << static_cast<unsigned>(d.rd) << "] = " << hex32(pc + 8U)
                   << ";\n";
            else
                os << "\n";
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "      ");
            os << "      cpu->pc = " << hex32(pc + 8U) << "; cpu->npc = " << hex32(pc + 12U)
               << ";\n";
            os << "      psp_runtime_dispatch(cpu, _t); }\n";
            os << "    if (cpu->halted || cpu->vblank_yield) return;\n";
        } else if (d.op == MipsOp::Jr) {
            os << "    { uint32_t _t = cpu->gpr[" << static_cast<unsigned>(d.rs) << "];\n";
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "      ");
            if (d.is_return) {
                os << "      cpu->pc = _t; cpu->npc = _t + 4U; return; }\n";
            } else {
                os << "      cpu->pc = cpu->gpr[31]; cpu->npc = cpu->pc + 4U;\n";
                os << "      psp_runtime_dispatch(cpu, _t); return; }\n";
            }
        } else if (d.op == MipsOp::J) {
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "    ");
            if (fn.local_labels.count(d.target) != 0U && fn.instructions.count(d.target) != 0U) {
                char lbl[32];
                std::snprintf(lbl, sizeof(lbl), "L_%08X", d.target);
                if (d.target <= pc) {
                    os << "    if (cpu->cycles - _cycle_slice_start >= 250000ULL) { cpu->pc = "
                       << hex32(d.target)
                       << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                }
                os << "    if (cpu->vblank_yield) { cpu->pc = " << hex32(d.target) << "; return; }\n";
                os << "    goto " << lbl << ";\n";
            } else if (cfg.functions.count(d.target) != 0U) {
                os << "    " << func_symbol(d.target) << "(cpu); return;\n";
            } else {
                os << "    cpu->pc = cpu->gpr[31]; cpu->npc = cpu->pc + 4U;\n";
                os << "    psp_runtime_dispatch(cpu, " << hex32(d.target) << "); return;\n";
            }
        } else if (d.is_branch) {
            const std::string cond = branch_cond_expr(d);
            const bool is_local =
                (fn.local_labels.count(d.target) != 0U && fn.instructions.count(d.target) != 0U);
            char lbl[32];
            std::snprintf(lbl, sizeof(lbl), "L_%08X", d.target);

            if (d.is_call) {
                // BLTZAL/BGEZAL/BLTZALL/BGEZALL: evaluate condition BEFORE writing $ra
                // (handles the rs == $ra case where the condition reads $ra's old value)
                if (d.is_branch_likely) {
                    os << "    { int _c = (" << cond << ");\n";
                    os << "      cpu->gpr[31] = " << hex32(pc + 8U) << ";\n";
                    os << "      if (_c) {\n";
                    if (has_ds)
                        emit_non_branch_stmt(os, ds_it->second, "          ");
                    if (is_local) {
                        if (d.target <= pc) {
                            os << "          if (cpu->cycles - _cycle_slice_start >= 250000ULL) { cpu->pc = "
                               << hex32(d.target)
                               << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                        }
                        os << "          goto " << lbl << ";\n";
                    } else {
                        os << "          psp_runtime_dispatch(cpu, " << hex32(d.target) << ");\n";
                        os << "          if (cpu->halted || cpu->vblank_yield) return;\n";
                    }
                    os << "      }\n";
                    os << "    }\n";
                } else {
                    os << "    { int _c = (" << cond << ");\n";
                    os << "      cpu->gpr[31] = " << hex32(pc + 8U) << ";\n";
                    if (has_ds)
                        emit_non_branch_stmt(os, ds_it->second, "      ");
                    if (is_local) {
                        if (d.target <= pc) {
                            os << "      if (_c && cpu->cycles - _cycle_slice_start >= 250000ULL) { cpu->pc = "
                               << hex32(d.target)
                               << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                        }
                        os << "      if (_c) goto " << lbl << "; }\n";
                    } else {
                        os << "      if (_c) {\n";
                        os << "          psp_runtime_dispatch(cpu, " << hex32(d.target) << ");\n";
                        os << "          if (cpu->halted || cpu->vblank_yield) return;\n";
                        os << "      }\n";
                        os << "    }\n";
                    }
                }
            } else if (d.is_branch_likely) {
                os << "    if (" << cond << ") {\n";
                if (has_ds)
                    emit_non_branch_stmt(os, ds_it->second, "        ");
                if (is_local) {
                    if (d.target <= pc) {
                        os << "        if (cpu->cycles - _cycle_slice_start >= 250000ULL) { cpu->pc = "
                           << hex32(d.target)
                           << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                    }
                    os << "        if (cpu->vblank_yield) { cpu->pc = " << hex32(d.target)
                       << "; return; }\n";
                    os << "        goto " << lbl << ";\n";
                } else
                    os << "        psp_runtime_dispatch(cpu, " << hex32(d.target) << "); return;\n";
                os << "    }\n";
            } else {
                os << "    { int _c = (" << cond << ");\n";
                if (has_ds)
                    emit_non_branch_stmt(os, ds_it->second, "      ");
                if (is_local) {
                    os << "      if (_c) {\n";
                    if (d.target <= pc) {
                        os << "          if (cpu->cycles - _cycle_slice_start >= 250000ULL) { cpu->pc = "
                           << hex32(d.target)
                           << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                    }
                    os << "          if (cpu->vblank_yield) { cpu->pc = " << hex32(d.target)
                       << "; return; }\n";
                    os << "          goto " << lbl << "; } }\n";
                } else
                    os << "      if (_c) { psp_runtime_dispatch(cpu, " << hex32(d.target)
                       << "); return; } }\n";
            }
        }
    }

    os << "    cpu->pc = " << hex32(fn.end_addr) << "; cpu->npc = " << hex32(fn.end_addr + 4U)
       << ";\n";
    os << "}\n\n";
    if (!resume_points.empty()) {
        os << "void " << name << "(PspCpuState* cpu) { " << name << "_body(cpu, 0U); }\n";
        os << "void " << name << "_resume(PspCpuState* cpu) { " << name
           << "_body(cpu, cpu->pc); }\n\n";
    }
}

}  // namespace

EmitResult emit_psp_c99(const PspCfg& cfg, const dragon::GameConfig& config,
                        const std::filesystem::path& out_dir, const std::string& rom_sha1,
                        const std::string& default_rom_path) {
    // [game].interpreter_only emits an empty dispatch table, so the binary runs
    // every instruction on the interpreter.
    static const std::map<uint32_t, PspFunction> kNoFunctions;
    const auto& functions = config.interpreter_only ? kNoFunctions : cfg.functions;
    // [output].split_every: functions per translation unit.
    const size_t funcs_per_file = std::max<size_t>(1U, config.split_every);
    std::filesystem::create_directories(out_dir);
    EmitResult res{};

    const std::map<uint32_t, uint32_t> resume = find_resume_points(functions, cfg);
    std::map<uint32_t, std::set<uint32_t>> resume_by_function;
    for (const auto& [pc, owner] : resume) {
        resume_by_function[owner].insert(pc);
    }

    // 1. psp_recomp.h
    {
        std::ostringstream hdr;
        hdr << "#ifndef DRAGON_PSP_RECOMP_GENERATED_H\n";
        hdr << "#define DRAGON_PSP_RECOMP_GENERATED_H\n\n";
        hdr << "#include \"psp/cpu_state.h\"\n\n";
        hdr << "static inline uint32_t psp_rotr32(uint32_t v, uint32_t sh) {\n";
        hdr << "    sh &= 31U;\n";
        hdr << "    return (sh == 0U) ? v : ((v >> sh) | (v << (32U - sh)));\n";
        hdr << "}\n\n";
        for (const auto& [addr, fn] : functions) {
            (void)fn;
            hdr << "void " << func_symbol(addr) << "(PspCpuState* cpu);\n";
        }
        for (const auto& [addr, points] : resume_by_function) {
            (void)points;
            hdr << "void " << func_symbol(addr) << "_resume(PspCpuState* cpu);\n";
        }
        hdr << "\n#endif\n";

        std::ofstream f(out_dir / "psp_recomp.h", std::ios::binary);
        f << hdr.str();
        ++res.files_written;
    }

    // 2. Partition functions across C99 files (~256 funcs per TU for fast parallel clang builds)
    std::vector<const PspFunction*> all_funcs;
    all_funcs.reserve(functions.size());
    for (const auto& [addr, fn] : functions) {
        (void)addr;
        all_funcs.push_back(&fn);
    }

    const size_t num_chunks =
        std::max<size_t>(1U, (all_funcs.size() + funcs_per_file - 1U) / funcs_per_file);
    for (size_t c = 0; c < num_chunks; ++c) {
        std::ostringstream src;
        src << "#include \"psp_recomp.h\"\n";
        src << "#include <stdio.h>\n#include <stdlib.h>\n\n";
        const size_t begin = c * funcs_per_file;
        const size_t end = std::min(all_funcs.size(), begin + funcs_per_file);
        for (size_t i = begin; i < end; ++i) {
            emit_function(src, *all_funcs[i], cfg, resume_by_function[all_funcs[i]->entry_addr]);
            ++res.functions_emitted;
            res.instructions_emitted += all_funcs[i]->instructions.size();
        }
        char fname[32];
        std::snprintf(fname, sizeof(fname), "psp_funcs_%02zu.c", c);
        std::ofstream f(out_dir / fname, std::ios::binary);
        f << src.str();
        ++res.files_written;
    }

    // 3. psp_dispatch.c
    {
        std::ostringstream disp;
        disp << "#include \"psp_recomp.h\"\n\n";
        disp << "const char* g_psp_expected_rom_sha1 = \"" << escape_c_string(rom_sha1) << "\";\n";
        disp << "const char* g_psp_default_rom_path = \"" << escape_c_string(default_rom_path)
             << "\";\n\n";
        disp << "const PspRecompFuncEntry g_psp_recomp_functions[] = {\n";
        for (const auto& [addr, fn] : functions) {
            (void)fn;
            disp << "    { " << hex32(addr) << ", " << func_symbol(addr) << " },\n";
        }
        for (const auto& [pc, owner] : resume) {
            disp << "    { " << hex32(pc) << ", " << func_symbol(owner) << "_resume },\n";
        }
        if (functions.empty()) {
            disp << "    { 0U, NULL },\n";
        }
        disp << "};\n";
        disp << "const size_t g_psp_recomp_function_count = " << functions.size() + resume.size()
             << "U;\n";

        std::ofstream f(out_dir / "psp_dispatch.c", std::ios::binary);
        f << disp.str();
        ++res.files_written;
    }

    return res;
}

}  // namespace dragon::psprecomp
