// Level 0 end-to-end test (specs/003 ADR-008): a synthetic ROM goes through
// gbrecomp, the generated C99 is compiled and loaded, and `--verify` runs it
// lock-step against the interpreter.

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
#include "gb/frontend.h"
#include "gbrecomp/disassembler.h"
#include "gbrecomp/emitter.h"

namespace {

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

void place(std::vector<uint8_t>& rom, size_t at, std::initializer_list<uint8_t> bytes) {
    for (uint8_t b : bytes)
        rom[at++] = b;
}

// Fills WRAM through a subroutine, then counts VBlank interrupts from a busy
// wait, which the frame-budget stop has to break out of.
std::vector<uint8_t> synthetic_rom(uint8_t iterations) {
    std::vector<uint8_t> rom(32768, 0x00);
    place(rom, 0x0040, {0xC3, 0x00, 0x02});  // VBlank vector: JP $0200
    place(rom, 0x0100, {0x00, 0xC3, 0x50, 0x01});
    place(rom, 0x0150,
          {
              0x31, 0xFF, 0xDF,    // LD SP,$DFFF
              0x21, 0x00, 0xC0,    // LD HL,$C000
              0x06, iterations,    // LD B,n
              0x78,                // loop: LD A,B
              0x87,                // ADD A,A
              0x22,                // LD (HL+),A
              0xCD, 0x80, 0x01,    // CALL $0180
              0x05,                // DEC B
              0x20, 0xF7,          // JR NZ,loop
              0x3E, 0x01,          // LD A,1
              0xE0, 0xFF,          // LDH ($FF),A   ; IE = VBlank
              0xFB,                // EI
              0x18, 0xFE,          // idle: JR idle
          });
    place(rom, 0x0180, {0xEA, 0x00, 0x80, 0xC9});  // LD ($8000),A; RET
    place(rom, 0x0200,
          {0xF5, 0xFA, 0x00, 0xC1, 0x3C, 0xEA, 0x00, 0xC1, 0xF1, 0xD9});  // ++($C100); RETI
    return rom;
}

void write_rom(const std::filesystem::path& path, const std::vector<uint8_t>& rom) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    CHECK(out.good());
}

}  // namespace

int main() {
    const std::filesystem::path out_dir =
        std::filesystem::path(DRAGON_BINARY_DIR) / "diff_test_gen" / "gb_verify";
    std::filesystem::remove_all(out_dir);
    std::filesystem::create_directories(out_dir);

    const std::vector<uint8_t> rom = synthetic_rom(0x40);
    const std::filesystem::path rom_path = out_dir / "synthetic.gb";
    write_rom(rom_path, rom);

    const dragon::GameConfig config;
    const auto cfg = dragon::gbrecomp::disassemble_game_boy(rom, config);
    const auto files = dragon::gbrecomp::write_generated_output(cfg, config, out_dir);

    const std::filesystem::path lib = out_dir / "libgb_verify.so";
    std::string cmd = std::string(DRAGON_C_COMPILER) +
                      " -std=c99 -Wall -Werror -O1 -fPIC -shared -I\"" +
                      std::string(DRAGON_RUNTIME_INCLUDE_DIR) + "\" -I\"" + out_dir.string() + "\"";
    for (const auto& file : files) {
        if (file.extension() == ".c")
            cmd += " \"" + file.string() + "\"";
    }
    cmd += " -o \"" + lib.string() + "\"";
#if defined(_WIN32)
    cmd += " \"" DRAGON_LIB_RUNTIME "\" \"" DRAGON_LIB_COMMON "\" -lstdc++";
#endif
    CHECK(std::system(cmd.c_str()) == 0);

    void* handle = dlopen(lib.string().c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr)
        std::fprintf(stderr, "%s\n", dlerror());
    CHECK(handle != nullptr);

    dragon::gb::RunnerOptions opts;
    opts.rom_path = rom_path;
    opts.mode = dragon::gb::RunMode::Verify;
    opts.headless_frames = 30;

    CHECK(dragon::gb::run_gb_app(opts) == 1);  // no recompiled code registered

    opts.dispatch_table =
        static_cast<const RecompFuncEntry*>(dlsym(handle, "kRecompDispatchTable"));
    const auto* count = static_cast<const size_t*>(dlsym(handle, "kRecompDispatchTableCount"));
    CHECK(opts.dispatch_table != nullptr && count != nullptr && *count > 0U);
    opts.dispatch_count = *count;

    CHECK(dragon::gb::run_gb_app(opts) == 0);

    // The compiled code no longer matches this ROM: verify must notice.
    write_rom(rom_path, synthetic_rom(0x20));
    CHECK(dragon::gb::run_gb_app(opts) == 1);

    dlclose(handle);
    std::printf("gb_recomp_diff_tests passed\n");
    return 0;
}
