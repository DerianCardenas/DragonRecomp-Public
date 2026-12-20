#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "dragon/rom_locator.h"
#include "nds/frontend.h"

#ifndef DRAGON_GAME_TITLE
#define DRAGON_GAME_TITLE "DragonRecomp Nintendo DS Game"
#endif

#ifndef DRAGON_DEFAULT_ROM_PATH
#define DRAGON_DEFAULT_ROM_PATH ""
#endif

#ifndef DRAGON_DEFAULT_ROM_SHA1
#define DRAGON_DEFAULT_ROM_SHA1 ""
#endif

extern "C" {
extern const NdsRecompFuncEntry g_nds_recomp_functions[];
extern const size_t g_nds_recomp_function_count;
extern const char* g_nds_expected_rom_sha1;
extern const char* g_nds_default_rom_path;
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
            dragon::nds::RunnerOptions help_opts{};
            (void)dragon::nds::parse_runner_args(argc, argv, help_opts);
            return 0;
        }
    }

    dragon::nds::RunnerOptions opts{};
    opts.window_title = DRAGON_GAME_TITLE;
    opts.recomp_mode = true;

    const std::string macro_rom = DRAGON_DEFAULT_ROM_PATH;
    if (!macro_rom.empty()) {
        opts.rom_path = macro_rom;
    } else if (g_nds_default_rom_path && g_nds_default_rom_path[0] != '\0') {
        opts.rom_path = g_nds_default_rom_path;
    }

    const std::string macro_sha1 = DRAGON_DEFAULT_ROM_SHA1;
    if (!macro_sha1.empty()) {
        opts.expected_sha1 = macro_sha1;
    } else if (g_nds_expected_rom_sha1 && g_nds_expected_rom_sha1[0] != '\0') {
        opts.expected_sha1 = g_nds_expected_rom_sha1;
    }

    (void)dragon::nds::parse_runner_args(argc, argv, opts);

    const std::filesystem::path resolved_rom =
        dragon::resolve_rom_path(opts.rom_path, opts.expected_sha1, "DRAGON_ROM_DIR", {".nds"});
    if (resolved_rom.empty()) {
        std::fprintf(stderr,
                     "No se encontro el ROM original.\n"
                     "Coloca tu copia legal del ROM (sha1 esperado: %s) en la carpeta "
                     "'roms/' junto al ejecutable, o indica su ruta con --rom <archivo>.\n",
                     opts.expected_sha1.c_str());
        return 1;
    }
    opts.rom_path = resolved_rom;

    return dragon::nds::run_nds_app(opts, g_nds_recomp_functions, g_nds_recomp_function_count);
}
