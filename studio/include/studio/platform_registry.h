#pragma once

// Single declarative registry of every console DragonRecomp Studio supports
// (Spec 008, task 1.1).
//
// Before this table the same per-platform facts (UI label, badge colour, repo
// subdirectory, recompiler tool, runtime archive, cover system name, library
// tab index, ...) were spelled out in more than a dozen `if/else if` chains
// across `app.cpp`, `library.cpp`, `library_view.cpp`, `studio_views.cpp`,
// `pipeline.cpp`, `packager.cpp`, `cover_manager.cpp` and `rom_detector.cpp`.
// Every chain had to be edited to add a console, and several of them silently
// fell through to NES for NDS/PSP/PS1.
//
// Rules for this file:
//   - It is the ONLY place that enumerates platforms. Adding a console means
//     adding one row to `platform_registry()` and nothing else here.
//   - It stays free of ImGui and SDL types so the table can be unit-tested in
//     a headless build; `badge_r/g/b` are plain floats that the UI converts.

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "studio/rom_detector.h"

namespace dragon::studio {

// Everything Studio needs to know about one console.
struct PlatformDescriptor {
    RomPlatform platform = RomPlatform::Unknown;

    // --- identity ---------------------------------------------------------
    // Every text field points at a string literal, so it is safe to hand the
    // `const char*` ones straight to ImGui/printf. `key` is a string_view
    // because it is only ever compared.
    std::string_view key;                     // library/UI key ("nes", "genesis", "ps1", ...)
    const char* short_name = "?";             // badge text ("NES", "MD", "PS1")
    const char* full_name = "Desconocida";    // "Nintendo NES"
    const char* detail_name = "Desconocida";  // "NES (6502)" — includes the CPU
    const char* combo_label = "";             // "Nintendo NES (nes)" for the import combo

    // --- repository / toolchain layout -------------------------------------
    const char* system_dir = "";   // repo + build subdirectory ("nes", "md", ...)
    const char* recomp_tool = "";  // "nesrecomp" ... "psxrecomp"
    const char* runtime_lib = "";  // "libnes_runtime.a"
    const char* game_main = "";    // "nes_recomp_game_main.cpp"

    // --- integrations -------------------------------------------------------
    const char* cover_system = "";  // libretro-thumbnails system name ("" = none)

    // --- presentation -------------------------------------------------------
    float badge_r = 0.35f;
    float badge_g = 0.38f;
    float badge_b = 0.45f;

    // --- indices shared between views ---------------------------------------
    // Library console tab. Platforms that share a tab (gb/gbc, sms/gg) share
    // the index; it must stay in sync with the tab list in `library_view.cpp`,
    // which is itself built from this table.
    int console_tab = 0;
    // Index of this platform in the manual-import combo, i.e. its position in
    // `platform_registry()`.
    int manual_import_index = 0;

    // --- build switches -----------------------------------------------------
    bool single_file_recomp = true;  // pass `--single-file` to the recompiler
    bool needs_gpu3d = false;        // link common/gpu3d
    bool needs_mips = false;         // link common/mips
    bool needs_zlib = false;         // link zlib (PSP CSO)
    bool needs_sms_psg = false;      // bundle the extra SN76489 PSG sources

    // Whether this platform's recompiler/runtime actually honours
    // `interpreter_only` in the game TOML. Studio's auto-repair only offers the
    // interpreter fallback where the flag has an effect; writing it for a
    // platform that ignores it would be a repair that silently does nothing.
    // NDS/PSP/PS1 flip to true in Spec 008 task 2.4.
    bool honours_interpreter_only = true;
};

// The table itself, in UI order. Index == `manual_import_index`.
const std::vector<PlatformDescriptor>& platform_registry();

// Lookups. Both return nullptr when the platform is unknown, so callers decide
// what the fallback is instead of silently getting NES.
const PlatformDescriptor* find_platform(RomPlatform platform);
const PlatformDescriptor* find_platform(std::string_view key);

// Convenience wrappers for the common "label or placeholder" call sites.
// They never return nullptr: unknown keys give "?" and "Desconocida".
const char* platform_short_name(std::string_view key);
const char* platform_full_name(std::string_view key);

// Number of distinct library console tabs (highest `console_tab` + 1).
int platform_console_tab_count();

// One line of the default control scheme: what it does and which keys do it.
struct PlatformControl {
    const char* action = "";
    const char* keys = "";
};

// Default controls for a console, read both by the Studio controls card and by
// the README of an exported package, so the two can never disagree (Spec 008,
// task 1.2). An unknown platform gets a short generic scheme rather than an
// empty list.
std::span<const PlatformControl> platform_controls(RomPlatform platform);

}  // namespace dragon::studio
