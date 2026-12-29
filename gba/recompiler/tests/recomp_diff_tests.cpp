// Level 0 end-to-end test (specs/003 ADR-008): a synthetic ROM goes through
// gbarecomp, the generated C99 is compiled and loaded, and `--verify` runs it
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
#include "gba/frontend.h"
#include "gbarecomp/disassembler.h"
#include "gbarecomp/emitter.h"

namespace {

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

// Fills EWRAM in ARM state, switches to Thumb to fill IWRAM, then draws a
// mode 3 pixel and idles.
std::vector<uint8_t> synthetic_rom(uint8_t iterations) {
    std::vector<uint8_t> rom(0x400, 0x00);
    const auto arm = [&rom](size_t at, std::initializer_list<uint32_t> words) {
        for (uint32_t w : words) {
            for (int i = 0; i < 4; ++i)
                rom[at++] = static_cast<uint8_t>(w >> (i * 8));
        }
    };
    const auto thumb = [&rom](size_t at, std::initializer_list<uint16_t> words) {
        for (uint16_t w : words) {
            rom[at++] = static_cast<uint8_t>(w);
            rom[at++] = static_cast<uint8_t>(w >> 8);
        }
    };
    arm(0x00, {0xEA00002EU});  // B $080000C0
    arm(0xC0, {
                  0xE3A00402U,              // MOV r0,#$02000000
                  0xE3A01000U | iterations,  // MOV r1,#n
                  0xE4801004U,              // loop: STR r1,[r0],#4
                  0xE2511001U,              // SUBS r1,r1,#1
                  0x1AFFFFFCU,              // BNE loop
                  0xE3A03404U,              // MOV r3,#$04000000
                  0xE3A04B01U,              // MOV r4,#$400
                  0xE3844003U,              // ORR r4,r4,#3   ; mode 3, BG2
                  0xE1C340B0U,              // STRH r4,[r3]
                  0xE3A05406U,              // MOV r5,#$06000000
                  0xE3A0601FU,              // MOV r6,#$1F
                  0xE1C560B0U,              // STRH r6,[r5]
                  0xE28F2001U,              // ADD r2,pc,#1
                  0xE12FFF12U,              // BX r2
              });
    thumb(0xF8, {
                    0x2003,  // MOVS r0,#3
                    0x0600,  // LSLS r0,r0,#24
                    0x210A,  // MOVS r1,#10
                    0x8001,  // loop: STRH r1,[r0]
                    0x3002,  // ADDS r0,#2
                    0x3901,  // SUBS r1,#1
                    0xD1FB,  // BNE loop
                    0xE7FE,  // B .
                });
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
        std::filesystem::path(DRAGON_BINARY_DIR) / "diff_test_gen" / "gba_verify";
    std::filesystem::remove_all(out_dir);
    std::filesystem::create_directories(out_dir);

    const std::vector<uint8_t> rom = synthetic_rom(0x40);
    const std::filesystem::path rom_path = out_dir / "synthetic.gba";
    write_rom(rom_path, rom);

    const dragon::GameConfig config;
    const auto cfg = dragon::gbarecomp::disassemble_gba(rom, config);
    const auto files = dragon::gbarecomp::write_generated_output(cfg, config, out_dir);

    const std::filesystem::path lib = out_dir / "libgba_verify.so";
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

    dragon::gba::RunnerOptions opts;
    opts.rom_path = rom_path;
    opts.mode = dragon::gba::RunMode::Verify;
    opts.headless_frames = 30;

    CHECK(dragon::gba::run_gba_app(opts) == 1);  // no recompiled code registered

    opts.dispatch_table =
        static_cast<const RecompFuncEntry*>(dlsym(handle, "kRecompDispatchTable"));
    const auto* count = static_cast<const size_t*>(dlsym(handle, "kRecompDispatchTableCount"));
    CHECK(opts.dispatch_table != nullptr && count != nullptr && *count > 0U);
    opts.dispatch_count = *count;

    CHECK(dragon::gba::run_gba_app(opts) == 0);

    // The compiled code no longer matches this ROM: verify must notice.
    write_rom(rom_path, synthetic_rom(0x20));
    CHECK(dragon::gba::run_gba_app(opts) == 1);

    dlclose(handle);
    std::printf("gba_recomp_diff_tests passed\n");
    return 0;
}
