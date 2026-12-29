#include "psxrecomp/emitter.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace dragon::psxrecomp {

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

inline bool is_bios_vector(uint32_t addr) noexcept {
    const uint32_t p = addr & 0x1FFFFFFFU;
    return p == 0x000000A0U || p == 0x000000B0U || p == 0x000000C0U;
}

void emit_non_branch_stmt(std::ostringstream& os, const dragon::mips::DecodedMips& d,
                          const char* indent) {
    using dragon::mips::MipsOp;
    auto gpr = [](uint8_t r) -> std::string {
        return (r == 0) ? "0U" : ("cpu->gpr[" + std::to_string(r) + "]");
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
        case MipsOp::Break:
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
               << "; if (_b == 0) { cpu->lo = (_a >= 0) ? 0xFFFFFFFFU : 1U; cpu->hi = "
                  "(uint32_t)_a; }"
                  " else if (!(_a == (-2147483647 - 1) && _b == -1)) { cpu->lo = (uint32_t)(_a / "
                  "_b); cpu->hi = (uint32_t)(_a % _b); } }\n";
            break;
        case MipsOp::Divu:
            os << indent << "{ uint32_t _a = " << gpr(d.rs) << ", _b = " << gpr(d.rt)
               << "; if (_b == 0U) { cpu->lo = 0xFFFFFFFFU; cpu->hi = _a; }"
                  " else { cpu->lo = _a / _b; cpu->hi = _a % _b; } }\n";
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

        case MipsOp::Lb:
            set_gpr(d.rt, "(uint32_t)(int32_t)(int8_t)ps1_read8(cpu, " + gpr(d.rs) +
                              " + (uint32_t)(" + std::to_string(simm) + "))");
            break;
        case MipsOp::Lbu:
            set_gpr(d.rt, "(uint32_t)ps1_read8(cpu, " + gpr(d.rs) + " + (uint32_t)(" +
                              std::to_string(simm) + "))");
            break;
        case MipsOp::Lh:
            set_gpr(d.rt, "(uint32_t)(int32_t)(int16_t)ps1_read16(cpu, " + gpr(d.rs) +
                              " + (uint32_t)(" + std::to_string(simm) + "))");
            break;
        case MipsOp::Lhu:
            set_gpr(d.rt, "(uint32_t)ps1_read16(cpu, " + gpr(d.rs) + " + (uint32_t)(" +
                              std::to_string(simm) + "))");
            break;
        case MipsOp::Lw:
            set_gpr(d.rt, "ps1_read32(cpu, " + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) +
                              "))");
            break;
        case MipsOp::Lwl:
            set_gpr(d.rt, "ps1_lwl(cpu, " + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) +
                              "), " + gpr(d.rt) + ")");
            break;
        case MipsOp::Lwr:
            set_gpr(d.rt, "ps1_lwr(cpu, " + gpr(d.rs) + " + (uint32_t)(" + std::to_string(simm) +
                              "), " + gpr(d.rt) + ")");
            break;
        case MipsOp::Sb:
            os << indent << "ps1_write8(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm
               << "), (uint8_t)(" << gpr(d.rt) << " & 0xFFU));\n";
            break;
        case MipsOp::Sh:
            os << indent << "ps1_write16(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm
               << "), (uint16_t)(" << gpr(d.rt) << " & 0xFFFFU));\n";
            break;
        case MipsOp::Sw:
            os << indent << "ps1_write32(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << "), "
               << gpr(d.rt) << ");\n";
            break;
        case MipsOp::Swl:
            os << indent << "ps1_swl(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << "), "
               << gpr(d.rt) << ");\n";
            break;
        case MipsOp::Swr:
            os << indent << "ps1_swr(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << "), "
               << gpr(d.rt) << ");\n";
            break;

        // COP0
        case MipsOp::Mfc0:
            set_gpr(d.rt, "ps1_cop0_read(cpu, " + std::to_string(d.rd) + "U)");
            break;
        case MipsOp::Mtc0:
            os << indent << "ps1_cop0_write(cpu, " << static_cast<unsigned>(d.rd) << "U, "
               << gpr(d.rt) << ");\n";
            break;
        case MipsOp::Rfe:
            os << indent << "ps1_rfe(cpu);\n";
            break;

        // COP2 (GTE)
        case MipsOp::Lwc2:
            os << indent << "ps1_gte_write_data(cpu, " << static_cast<unsigned>(d.rt)
               << "U, ps1_read32(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm << ")));\n";
            break;
        case MipsOp::Swc2:
            os << indent << "ps1_write32(cpu, " << gpr(d.rs) << " + (uint32_t)(" << simm
               << "), ps1_gte_read_data(cpu, " << static_cast<unsigned>(d.rt) << "U));\n";
            break;
        case MipsOp::Cop2:
            if ((d.raw & 0x02000000U) != 0U) {
                os << indent << "ps1_gte_cmd(cpu, " << hex32(d.raw) << ");\n";
            } else if (d.rs == 0x00U) {
                set_gpr(d.rt, "ps1_gte_read_data(cpu, " + std::to_string(d.rd) + "U)");
            } else if (d.rs == 0x02U) {
                set_gpr(d.rt, "ps1_gte_read_ctrl(cpu, " + std::to_string(d.rd) + "U)");
            } else if (d.rs == 0x04U) {
                os << indent << "ps1_gte_write_data(cpu, " << static_cast<unsigned>(d.rd) << "U, "
                   << gpr(d.rt) << ");\n";
            } else if (d.rs == 0x06U) {
                os << indent << "ps1_gte_write_ctrl(cpu, " << static_cast<unsigned>(d.rd) << "U, "
                   << gpr(d.rt) << ");\n";
            }
            break;

        case MipsOp::Syscall:
            os << indent << "ps1_syscall(cpu, " << hex32(d.syscall_code) << ");\n";
            break;

        default:
            // Delegate unsupported opcodes to the interpreter rather than silently treating
            // them as NOPs (which would corrupt register state on real code).
            os << indent << "cpu->pc = " << hex32(d.pc) << "; ps1_interp_step(cpu);\n";
            os << indent << "if (cpu->halted || cpu->vblank_yield) return;\n";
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
            return "(" + gpr(d.rs) + " == " + gpr(d.rt) + ")";
        case MipsOp::Bne:
            return "(" + gpr(d.rs) + " != " + gpr(d.rt) + ")";
        case MipsOp::Blez:
            return "((int32_t)" + gpr(d.rs) + " <= 0)";
        case MipsOp::Bgtz:
            return "((int32_t)" + gpr(d.rs) + " > 0)";
        case MipsOp::Bltz:
        case MipsOp::Bltzal:
            return "((int32_t)" + gpr(d.rs) + " < 0)";
        case MipsOp::Bgez:
        case MipsOp::Bgezal:
            return "((int32_t)" + gpr(d.rs) + " >= 0)";
        default:
            return "0";
    }
}

void emit_function(std::ostringstream& os, const Ps1Function& fn, const Ps1Cfg& cfg) {
    using dragon::mips::MipsOp;
    os << "void " << func_symbol(fn.entry_addr) << "(Ps1CpuState* cpu) {\n";
    os << "    uint64_t _cycle_slice_start = cpu->cycles;\n";

    std::set<uint32_t> skip_ds;
    for (auto it = fn.instructions.begin(); it != fn.instructions.end(); ++it) {
        const uint32_t pc = it->first;
        const auto& d = it->second;

        if (skip_ds.count(pc) != 0U && fn.local_labels.count(pc) == 0U)
            continue;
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

        const auto ds_it = fn.instructions.find(pc + 4U);
        const bool has_ds = (ds_it != fn.instructions.end());
        if (has_ds)
            skip_ds.insert(pc + 4U);

        if (d.op == MipsOp::Jal) {
            os << "    cpu->gpr[31] = " << hex32(pc + 8U) << ";\n";
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "    ");
            if (is_bios_vector(d.target)) {
                os << "    ps1_bios_call(cpu, " << hex32(d.target) << ");\n";
            } else if (cfg.functions.count(d.target) != 0U) {
                os << "    " << func_symbol(d.target) << "(cpu);\n";
            } else {
                os << "    ps1_runtime_dispatch(cpu, " << hex32(d.target) << ");\n";
            }
            os << "    if (cpu->halted || cpu->vblank_yield) { cpu->pc = " << hex32(pc + 8U)
               << "; cpu->npc = " << hex32(pc + 12U) << "; return; }\n";
        } else if (d.op == MipsOp::Jalr) {
            os << "    { uint32_t _t = cpu->gpr[" << static_cast<unsigned>(d.rs) << "]; ";
            if (d.rd != 0)
                os << "cpu->gpr[" << static_cast<unsigned>(d.rd) << "] = " << hex32(pc + 8U)
                   << ";\n";
            else
                os << "\n";
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "      ");
            os << "      ps1_runtime_dispatch(cpu, _t); }\n";
            os << "    if (cpu->halted || cpu->vblank_yield) { cpu->pc = " << hex32(pc + 8U)
               << "; cpu->npc = " << hex32(pc + 12U) << "; return; }\n";
        } else if (d.op == MipsOp::Jr) {
            os << "    { uint32_t _t = cpu->gpr[" << static_cast<unsigned>(d.rs) << "];\n";
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "      ");
            if (d.is_return) {
                os << "      cpu->pc = _t; cpu->npc = _t + 4U; return; }\n";
            } else {
                os << "      ps1_runtime_dispatch(cpu, _t); return; }\n";
            }
        } else if (d.op == MipsOp::J) {
            if (has_ds)
                emit_non_branch_stmt(os, ds_it->second, "    ");
            if (is_bios_vector(d.target)) {
                os << "    ps1_bios_call(cpu, " << hex32(d.target) << "); return;\n";
            } else if (fn.local_labels.count(d.target) != 0U &&
                       fn.instructions.count(d.target) != 0U) {
                char lbl[32];
                std::snprintf(lbl, sizeof(lbl), "L_%08X", d.target);
                if (d.target <= pc) {
                    os << "    if (cpu->cycles - _cycle_slice_start >= 500ULL) { cpu->pc = "
                       << hex32(d.target)
                       << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                }
                os << "    if (cpu->vblank_yield) { cpu->pc = " << hex32(d.target)
                   << "; return; }\n";
                os << "    goto " << lbl << ";\n";
            } else if (cfg.functions.count(d.target) != 0U) {
                os << "    " << func_symbol(d.target) << "(cpu); return;\n";
            } else {
                os << "    ps1_runtime_dispatch(cpu, " << hex32(d.target) << "); return;\n";
            }
        } else if (d.is_branch) {
            const std::string cond = branch_cond_expr(d);
            const bool is_local =
                (fn.local_labels.count(d.target) != 0U && fn.instructions.count(d.target) != 0U);
            char lbl[32];
            std::snprintf(lbl, sizeof(lbl), "L_%08X", d.target);
            if (d.is_call) {
                // BLTZAL/BGEZAL: evaluate condition BEFORE writing $ra
                // (handles rs == $ra where condition reads the old LR value)
                os << "    { int _c = (" << cond << ");\n";
                os << "      cpu->gpr[31] = " << hex32(pc + 8U) << ";\n";
                if (has_ds)
                    emit_non_branch_stmt(os, ds_it->second, "      ");
                if (is_local) {
                    if (d.target <= pc) {
                        os << "      if (_c && cpu->cycles - _cycle_slice_start >= 500ULL) { cpu->pc = "
                           << hex32(d.target)
                           << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                    }
                    os << "      if (_c) goto " << lbl << "; }\n";
                } else {
                    os << "      if (_c) {\n";
                    os << "          ps1_runtime_dispatch(cpu, " << hex32(d.target) << ");\n";
                    os << "          if (cpu->halted || cpu->vblank_yield) { cpu->pc = "
                       << hex32(pc + 8U) << "; cpu->npc = " << hex32(pc + 12U) << "; return; }\n";
                    os << "      }\n";
                    os << "    }\n";
                }
            } else {
                os << "    { int _c = (" << cond << ");\n";
                if (has_ds)
                    emit_non_branch_stmt(os, ds_it->second, "      ");
                if (is_local) {
                    os << "      if (_c) {\n";
                    if (d.target <= pc) {
                        os << "          if (cpu->cycles - _cycle_slice_start >= 500ULL) { cpu->pc = "
                           << hex32(d.target)
                           << "; cpu->npc = cpu->pc + 4U; cpu->vblank_yield = 1U; return; }\n";
                    }
                    os << "          if (cpu->vblank_yield) { cpu->pc = " << hex32(d.target)
                       << "; return; }\n";
                    os << "          goto " << lbl << "; } }\n";
                } else
                    os << "      if (_c) { ps1_runtime_dispatch(cpu, " << hex32(d.target)
                       << "); return; } }\n";
            }
        }
    }

    os << "    cpu->pc = " << hex32(fn.end_addr) << "; cpu->npc = " << hex32(fn.end_addr + 4U)
       << ";\n";
    os << "}\n\n";
}

}  // namespace

EmitResult emit_ps1_c99(const Ps1Cfg& cfg, const dragon::GameConfig& config,
                        const std::filesystem::path& out_dir, const std::string& rom_sha1,
                        const std::string& default_rom_path) {
    // [game].interpreter_only emits an empty dispatch table, so the binary runs
    // every instruction on the interpreter.
    static const std::map<uint32_t, Ps1Function> kNoFunctions;
    const auto& functions = config.interpreter_only ? kNoFunctions : cfg.functions;
    // [output].split_every: functions per translation unit.
    const size_t funcs_per_file = std::max<size_t>(1U, config.split_every);
    std::filesystem::create_directories(out_dir);
    EmitResult res{};

    {
        std::ostringstream hdr;
        hdr << "#ifndef DRAGON_PS1_RECOMP_GENERATED_H\n";
        hdr << "#define DRAGON_PS1_RECOMP_GENERATED_H\n\n";
        hdr << "#include \"ps1/cpu_state.h\"\n\n";
        for (const auto& [addr, fn] : functions) {
            (void)fn;
            hdr << "void " << func_symbol(addr) << "(Ps1CpuState* cpu);\n";
        }
        hdr << "\n#endif\n";
        std::ofstream f(out_dir / "ps1_recomp.h", std::ios::binary);
        f << hdr.str();
        ++res.files_written;
    }

    std::vector<const Ps1Function*> all_funcs;
    all_funcs.reserve(functions.size());
    for (const auto& [addr, fn] : functions) {
        (void)addr;
        all_funcs.push_back(&fn);
    }

    const size_t num_chunks =
        std::max<size_t>(1U, (all_funcs.size() + funcs_per_file - 1U) / funcs_per_file);
    for (size_t c = 0; c < num_chunks; ++c) {
        std::ostringstream src;
        src << "#include \"ps1_recomp.h\"\n\n";
        const size_t begin = c * funcs_per_file;
        const size_t end = std::min(all_funcs.size(), begin + funcs_per_file);
        for (size_t i = begin; i < end; ++i) {
            emit_function(src, *all_funcs[i], cfg);
            ++res.functions_emitted;
            res.instructions_emitted += all_funcs[i]->instructions.size();
        }
        char fname[32];
        std::snprintf(fname, sizeof(fname), "ps1_funcs_%02zu.c", c);
        std::ofstream f(out_dir / fname, std::ios::binary);
        f << src.str();
        ++res.files_written;
    }

    {
        std::ostringstream disp;
        disp << "#include \"ps1_recomp.h\"\n\n";
        disp << "const char* g_ps1_expected_rom_sha1 = \"" << escape_c_string(rom_sha1) << "\";\n";
        disp << "const char* g_ps1_default_rom_path = \"" << escape_c_string(default_rom_path)
             << "\";\n\n";
        disp << "const Ps1RecompFuncEntry g_ps1_recomp_functions[] = {\n";
        for (const auto& [addr, fn] : functions) {
            (void)fn;
            disp << "    { " << hex32(addr) << ", " << func_symbol(addr) << " },\n";
        }
        if (functions.empty()) {
            disp << "    { 0U, NULL },\n";
        }
        disp << "};\n";
        disp << "const size_t g_ps1_recomp_function_count = " << functions.size() << "U;\n";
        std::ofstream f(out_dir / "ps1_dispatch.c", std::ios::binary);
        f << disp.str();
        ++res.files_written;
    }

    return res;
}

}  // namespace dragon::psxrecomp
