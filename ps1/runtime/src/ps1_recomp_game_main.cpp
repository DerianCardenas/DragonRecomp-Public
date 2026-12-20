#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "dragon/rom_locator.h"
#include "ps1/frontend.h"
#include "ps1/loader.h"

#ifndef DRAGON_GAME_TITLE
#define DRAGON_GAME_TITLE "DragonRecomp PlayStation 1 Game"
#endif

#ifndef DRAGON_DEFAULT_ROM_PATH
#define DRAGON_DEFAULT_ROM_PATH ""
#endif

#ifndef DRAGON_DEFAULT_ROM_SHA1
#define DRAGON_DEFAULT_ROM_SHA1 ""
#endif

extern "C" {
extern const Ps1RecompFuncEntry g_ps1_recomp_functions[];
extern const size_t g_ps1_recomp_function_count;
extern const char* g_ps1_expected_rom_sha1;
extern const char* g_ps1_default_rom_path;
}

namespace {

std::string to_lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::filesystem::path find_ps1_disc_by_probe_sha1(const std::filesystem::path& root,
                                                  const std::string& expected_sha1) {
    if (expected_sha1.empty()) {
        return {};
    }
    std::error_code ec;
    if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
        return {};
    }
    const std::string exp = to_lower_str(expected_sha1);
    for (std::filesystem::recursive_directory_iterator
             it(root, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         it != end && !ec; it.increment(ec)) {
        std::error_code st_ec;
        if (!it->is_regular_file(st_ec) || st_ec) {
            continue;
        }
        const std::string ext = to_lower_str(it->path().extension().string());
        if (ext != ".cue" && ext != ".bin" && ext != ".iso" && ext != ".psexe" && ext != ".psx" &&
            ext != ".exe") {
            continue;
        }
        std::string title;
        std::string boot_id;
        std::string probe_sha;
        if (dragon::ps1::probe_ps1_image(it->path(), title, boot_id, probe_sha) &&
            to_lower_str(probe_sha) == exp) {
            return it->path();
        }
    }
    return {};
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
            std::printf("usage: %s [--rom <path>] [--fullscreen] [--crt] [--scale <1-6>]\n",
                        argv[0]);
            return 0;
        }
    }

    dragon::ps1::RunnerOptions opts{};
    opts.window_title = DRAGON_GAME_TITLE;
    opts.recomp_mode = true;

    const std::string macro_rom = DRAGON_DEFAULT_ROM_PATH;
    if (!macro_rom.empty()) {
        opts.rom_path = macro_rom;
    } else if (g_ps1_default_rom_path && g_ps1_default_rom_path[0] != '\0') {
        opts.rom_path = g_ps1_default_rom_path;
    }

    const std::string macro_sha1 = DRAGON_DEFAULT_ROM_SHA1;
    if (!macro_sha1.empty()) {
        opts.expected_sha1 = macro_sha1;
    } else if (g_ps1_expected_rom_sha1 && g_ps1_expected_rom_sha1[0] != '\0') {
        opts.expected_sha1 = g_ps1_expected_rom_sha1;
    }

    dragon::ps1::parse_runner_args(argc, argv, opts);

    std::filesystem::path resolved_rom =
        dragon::resolve_rom_path(opts.rom_path, opts.expected_sha1, "DRAGON_ROM_DIR",
                                 {".cue", ".bin", ".iso", ".psexe", ".psx", ".exe"});
    if (resolved_rom.empty() && !opts.expected_sha1.empty()) {
        std::filesystem::path search_root = "roms";
        if (const char* env_val = std::getenv("DRAGON_ROM_DIR"); env_val && env_val[0] != '\0') {
            search_root = env_val;
        }
        resolved_rom = find_ps1_disc_by_probe_sha1(search_root, opts.expected_sha1);
    }

    if (resolved_rom.empty()) {
        std::fprintf(stderr,
                     "No se encontro el ROM original.\n"
                     "Coloca tu copia legal del ROM (sha1 esperado: %s) en la carpeta "
                     "'roms/' junto al ejecutable, o indica su ruta con --rom <archivo>.\n",
                     opts.expected_sha1.c_str());
        return 1;
    }
    opts.rom_path = resolved_rom;

    return dragon::ps1::run_ps1_app(opts, g_ps1_recomp_functions, g_ps1_recomp_function_count);
}
