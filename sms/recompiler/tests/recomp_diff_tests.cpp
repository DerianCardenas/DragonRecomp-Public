// Level 0 end-to-end test (specs/003 ADR-008): a synthetic ROM goes through
// smsrecomp, the generated C99 is compiled and loaded, and `--verify` runs it
// lock-step against the interpreter.
//
// The ROM pins down the EI delay: `EI` only takes effect after the instruction
// that follows it (Zilog UM0080), so with a VDP frame interrupt already pending
// the interrupt must be taken at the instruction after `EI` and nowhere later.
// The handler writes the interrupted PC into work RAM, which makes the moment
// the interrupt was taken visible to `--verify`.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

#include "dragon/config.h"
#include "dragon/dynlib.h"
#include "sms/cartridge.h"
#include "sms/frontend.h"
#include "sms/interpreter.h"
#include "smsrecomp/disassembler.h"
#include "smsrecomp/emitter.h"

namespace {

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

// The address `CALL $0100` returns to, and so the PC the interrupt must push.
constexpr uint16_t kExpectedInterruptedPc = 0x0021U;

void place(std::vector<uint8_t>& rom, size_t at, std::initializer_list<uint8_t> bytes) {
    for (uint8_t b : bytes) {
        rom[at++] = b;
    }
}

std::vector<uint8_t> synthetic_rom() {
    std::vector<uint8_t> rom(32768, 0x00U);

    place(rom, 0x0000,
          {
              0xF3,              // DI
              0x31, 0xF0, 0xDF,  // LD SP,$DFF0
              0xED, 0x56,        // IM 1
              0x3E, 0xE0,        // LD A,$E0   ; display on + frame IRQ
              0xD3, 0xBF,        // OUT ($BF),A
              0x3E, 0x81,        // LD A,$81   ; ...into VDP register 1
              0xD3, 0xBF,        // OUT ($BF),A
              0xAF,              // XOR A
              0x32, 0x02, 0xC0,  // LD ($C002),A  ; "already recorded" flag
              0x32, 0x00, 0xC0,  // LD ($C000),A
              0x32, 0x01, 0xC0,  // LD ($C001),A
              0xDB, 0x7E,        // wait: IN A,($7E)   ; V counter
              0xFE, 0xC1,        // CP $C1             ; one line into VBlank
              0x20, 0xFA,        // JR NZ,wait
              0xCD, 0x00, 0x01,  // CALL $0100   ; returns to $0021
              0x00, 0x00, 0x00,  // NOP x3       ; only reached if the
              0x18, 0xFE,        // idle: JR idle; interrupt came too late
          });

    // EI arms the delay; the RET that follows it is the last instruction before
    // the pending frame interrupt must be serviced.
    place(rom, 0x0100, {0xFB, 0xC9});

    // $0038 (IM 1 vector): record the interrupted PC once, acknowledge, return.
    place(rom, 0x0038,
          {
              0xF5,              // PUSH AF
              0xE5,              // PUSH HL
              0x3A, 0x02, 0xC0,  // LD A,($C002)
              0xB7,              // OR A
              0x20, 0x12,        // JR NZ,skip
              0x3E, 0x01,        // LD A,$01
              0x32, 0x02, 0xC0,  // LD ($C002),A
              0x21, 0x04, 0x00,  // LD HL,$0004   ; past PUSH AF + PUSH HL
              0x39,              // ADD HL,SP     ; -> the pushed PC
              0x7E,              // LD A,(HL)
              0x32, 0x00, 0xC0,  // LD ($C000),A
              0x23,              // INC HL
              0x7E,              // LD A,(HL)
              0x32, 0x01, 0xC0,  // LD ($C001),A
              0xDB, 0xBF,        // skip: IN A,($BF)  ; acknowledge
              0xE1,              // POP HL
              0xF1,              // POP AF
              0xFB,              // EI
              0xED, 0x4D,        // RETI
          });

    std::memcpy(rom.data() + 0x7FF0, "TMR SEGA", 8);
    return rom;
}

void write_rom(const std::filesystem::path& path, const std::vector<uint8_t>& rom) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    CHECK(out.good());
}

// The interpreter is the reference: check it really records $0021, so a
// disagreement below is the recompiled side's.
void check_interpreter_reference(const std::vector<uint8_t>& rom) {
    dragon::sms::Bus bus;
    std::vector<uint8_t> copy = rom;
    CHECK(bus.cartridge().load_from_bytes(std::move(copy)));
    SmsCpuState cpu{};
    bus.reset(cpu);
    for (int frame = 0; frame < 3; ++frame) {
        dragon::sms::run_frame_interpreter(cpu, bus);
    }
    const uint16_t recorded =
        static_cast<uint16_t>(bus.wram()[0x0000] | (bus.wram()[0x0001] << 8U));
    if (recorded != kExpectedInterruptedPc) {
        std::fprintf(stderr, "FAIL: interpreter recorded $%04X, expected $%04X\n", recorded,
                     kExpectedInterruptedPc);
        std::exit(1);
    }
}

}  // namespace

int main() {
    const std::filesystem::path out_dir =
        std::filesystem::path(DRAGON_BINARY_DIR) / "diff_test_gen" / "sms_verify";
    std::filesystem::remove_all(out_dir);
    std::filesystem::create_directories(out_dir);

    const std::vector<uint8_t> rom = synthetic_rom();
    const std::filesystem::path rom_path = out_dir / "synthetic.sms";
    write_rom(rom_path, rom);

    check_interpreter_reference(rom);

    dragon::sms::Cartridge cart;
    std::vector<uint8_t> copy = rom;
    CHECK(cart.load_from_bytes(std::move(copy)));

    const dragon::GameConfig config;
    const auto disasm = dragon::smsrecomp::disassemble_rom(cart, config);
    dragon::smsrecomp::EmitOptions emit_opts;
    emit_opts.output_dir = out_dir;
    emit_opts.single_file = true;
    const auto emitted = dragon::smsrecomp::emit_c99(disasm, emit_opts);
    CHECK(emitted.success);

    const std::filesystem::path lib = out_dir / "libsms_verify.so";
    std::string cmd = std::string(DRAGON_C_COMPILER) +
                      " -std=c99 -Wall -Werror -O1 -fPIC -shared -I\"" +
                      std::string(DRAGON_RUNTIME_INCLUDE_DIR) + "\" -I\"" + out_dir.string() + "\"";
    for (const auto& entry : std::filesystem::directory_iterator(out_dir)) {
        if (entry.path().extension() == ".c") {
            cmd += " \"" + entry.path().string() + "\"";
        }
    }
    cmd += " -o \"" + lib.string() + "\"";
#if defined(_WIN32)
    cmd += " \"" DRAGON_LIB_RUNTIME "\" \"" DRAGON_LIB_COMMON "\" -lstdc++";
#endif
    CHECK(std::system(cmd.c_str()) == 0);

    void* handle = dlopen(lib.string().c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        std::fprintf(stderr, "%s\n", dlerror());
    }
    CHECK(handle != nullptr);

    dragon::sms::RunnerOptions opts;
    opts.rom_path = rom_path;
    opts.mode = dragon::sms::RunMode::Verify;
    opts.headless_frames = 3;

    CHECK(dragon::sms::run_sms_app(opts) == 1);  // no recompiled code registered

    opts.dispatch_table =
        static_cast<const SmsRecompFuncEntry*>(dlsym(handle, "kRecompDispatchTable"));
    const auto* count = static_cast<const size_t*>(dlsym(handle, "kRecompDispatchTableCount"));
    CHECK(opts.dispatch_table != nullptr && count != nullptr && *count > 0U);
    opts.dispatch_count = *count;

    CHECK(dragon::sms::run_sms_app(opts) == 0);

    dlclose(handle);
    std::printf("sms_recomp_diff_tests passed\n");
    return 0;
}
