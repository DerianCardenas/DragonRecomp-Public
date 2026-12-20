#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "dragon/rom_locator.h"
#include "md/cartridge.h"
#include "md/cpu_state.h"
#include "md/frontend.h"

#ifndef DRAGON_GAME_TITLE
#define DRAGON_GAME_TITLE "DragonRecomp Sega Genesis / Mega Drive Game"
#endif

#ifndef DRAGON_DEFAULT_ROM_PATH
#define DRAGON_DEFAULT_ROM_PATH ""
#endif

#ifndef DRAGON_DEFAULT_ROM_SHA1
#define DRAGON_DEFAULT_ROM_SHA1 ""
#endif

extern "C" {
extern const MdRecompFuncEntry md_recomp_functions[];
extern const size_t md_recomp_function_count;
extern const char* md_recomp_default_rom_path;
extern const char* md_recomp_expected_sha1;
}

namespace {

std::string to_lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::filesystem::path find_smd_by_deinterleaved_sha1(const std::filesystem::path& root,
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
        if (ext != ".smd" && ext != ".md" && ext != ".bin" && ext != ".gen") {
            continue;
        }
        dragon::md::Cartridge cart;
        if (cart.load_from_file(it->path(), nullptr) && to_lower_str(cart.sha1()) == exp) {
            return it->path();
        }
    }
    return {};
}

}  // namespace

int main(int argc, char** argv) {
    dragon::md::RunnerOptions opts;
    opts.window_title = DRAGON_GAME_TITLE;
    opts.mode = dragon::md::RunMode::Recompiled;

    const std::string macro_rom = DRAGON_DEFAULT_ROM_PATH;
    if (!macro_rom.empty()) {
        opts.rom_path = macro_rom;
    } else if (md_recomp_default_rom_path && md_recomp_default_rom_path[0] != '\0') {
        opts.rom_path = md_recomp_default_rom_path;
    }

    const std::string macro_sha1 = DRAGON_DEFAULT_ROM_SHA1;
    if (!macro_sha1.empty()) {
        opts.expected_sha1 = macro_sha1;
    } else if (md_recomp_expected_sha1 && md_recomp_expected_sha1[0] != '\0') {
        opts.expected_sha1 = md_recomp_expected_sha1;
    }

    opts.recomp_table = md_recomp_functions;
    opts.recomp_table_count = md_recomp_function_count;

    int exit_code = 0;
    if (!dragon::md::parse_runner_args(argc, argv, opts, exit_code)) {
        return exit_code;
    }

    std::filesystem::path resolved_rom = dragon::resolve_rom_path(
        opts.rom_path, opts.expected_sha1, "DRAGON_ROM_DIR", {".md", ".bin", ".gen", ".smd"});
    if (resolved_rom.empty() && !opts.expected_sha1.empty()) {
        std::filesystem::path search_root = "roms";
        if (const char* env_val = std::getenv("DRAGON_ROM_DIR"); env_val && env_val[0] != '\0') {
            search_root = env_val;
        }
        resolved_rom = find_smd_by_deinterleaved_sha1(search_root, opts.expected_sha1);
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

    return dragon::md::run_md_app(opts);
}
