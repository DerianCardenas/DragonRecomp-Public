#include "studio/platform_registry.h"

#include <algorithm>

namespace dragon::studio {

namespace {

// The table, in UI order. Designated initializers (C++20) keep every row
// readable and make a mistyped field a compile error instead of a silently
// shifted string. `manual_import_index` is filled in below from the row order
// so it can never disagree with the combo built from this table.
std::vector<PlatformDescriptor> build_registry() {
    std::vector<PlatformDescriptor> t = {
        {
            .platform = RomPlatform::NES,
            .key = "nes",
            .short_name = "NES",
            .full_name = "Nintendo NES",
            .detail_name = "NES (6502)",
            .combo_label = "Nintendo NES (nes)",
            .system_dir = "nes",
            .recomp_tool = "nesrecomp",
            .runtime_lib = "libnes_runtime.a",
            .game_main = "nes_recomp_game_main.cpp",
            .cover_system = "Nintendo - Nintendo Entertainment System",
            .badge_r = 0.75f,
            .badge_g = 0.22f,
            .badge_b = 0.17f,
            .console_tab = 0,
        },
        {
            .platform = RomPlatform::SNES,
            .key = "snes",
            .short_name = "SNES",
            .full_name = "Super Nintendo",
            .detail_name = "SNES (65816)",
            .combo_label = "Super Nintendo (snes)",
            .system_dir = "snes",
            .recomp_tool = "snesrecomp",
            .runtime_lib = "libsnes_runtime.a",
            .game_main = "snes_recomp_game_main.cpp",
            .cover_system = "Nintendo - Super Nintendo Entertainment System",
            .badge_r = 0.49f,
            .badge_g = 0.24f,
            .badge_b = 0.62f,
            .console_tab = 1,
        },
        {
            .platform = RomPlatform::GameBoy,
            .key = "gb",
            .short_name = "GB",
            .full_name = "Game Boy",
            .detail_name = "Game Boy (SM83)",
            .combo_label = "Game Boy (gb)",
            .system_dir = "gb",
            .recomp_tool = "gbrecomp",
            .runtime_lib = "libgb_runtime.a",
            .game_main = "gb_recomp_game_main.cpp",
            .cover_system = "Nintendo - Game Boy",
            .badge_r = 0.45f,
            .badge_g = 0.56f,
            .badge_b = 0.17f,
            .console_tab = 2,
        },
        {
            .platform = RomPlatform::GameBoyColor,
            .key = "gbc",
            .short_name = "GBC",
            .full_name = "Game Boy Color",
            .detail_name = "Game Boy Color (SM83)",
            .combo_label = "Game Boy Color (gbc)",
            .system_dir = "gb",
            .recomp_tool = "gbrecomp",
            .runtime_lib = "libgb_runtime.a",
            .game_main = "gb_recomp_game_main.cpp",
            .cover_system = "Nintendo - Game Boy Color",
            .badge_r = 0.10f,
            .badge_g = 0.62f,
            .badge_b = 0.55f,
            .console_tab = 2,
        },
        {
            .platform = RomPlatform::GameBoyAdvance,
            .key = "gba",
            .short_name = "GBA",
            .full_name = "Game Boy Advance",
            .detail_name = "Game Boy Advance (ARM7TDMI)",
            .combo_label = "Game Boy Advance (gba)",
            .system_dir = "gba",
            .recomp_tool = "gbarecomp",
            .runtime_lib = "libgba_runtime.a",
            .game_main = "gba_recomp_game_main.cpp",
            .cover_system = "Nintendo - Game Boy Advance",
            .badge_r = 0.17f,
            .badge_g = 0.37f,
            .badge_b = 0.70f,
            .console_tab = 3,
            .single_file_recomp = false,
        },
        {
            .platform = RomPlatform::MasterSystem,
            .key = "sms",
            .short_name = "SMS",
            .full_name = "Sega Master System",
            .detail_name = "Sega Master System (Z80)",
            .combo_label = "Sega Master System (sms)",
            .system_dir = "sms",
            .recomp_tool = "smsrecomp",
            .runtime_lib = "libsms_runtime.a",
            .game_main = "sms_recomp_game_main.cpp",
            .cover_system = "Sega - Master System - Mark III",
            .badge_r = 0.14f,
            .badge_g = 0.45f,
            .badge_b = 0.85f,
            .console_tab = 4,
        },
        {
            .platform = RomPlatform::GameGear,
            .key = "gg",
            .short_name = "GG",
            .full_name = "Sega Game Gear",
            .detail_name = "Sega Game Gear (Z80)",
            .combo_label = "Sega Game Gear (gg)",
            .system_dir = "sms",
            .recomp_tool = "smsrecomp",
            .runtime_lib = "libsms_runtime.a",
            .game_main = "sms_recomp_game_main.cpp",
            .cover_system = "Sega - Game Gear",
            .badge_r = 0.16f,
            .badge_g = 0.56f,
            .badge_b = 0.76f,
            .console_tab = 4,
        },
        {
            .platform = RomPlatform::PCEngine,
            .key = "pce",
            .short_name = "PCE",
            .full_name = "PC Engine / TG-16",
            .detail_name = "PC Engine / TG-16 (HuC6280)",
            .combo_label = "PC Engine / TG-16 (pce)",
            .system_dir = "pce",
            .recomp_tool = "pcerecomp",
            .runtime_lib = "libpce_runtime.a",
            .game_main = "pce_recomp_game_main.cpp",
            .cover_system = "NEC - PC Engine - TurboGrafx 16",
            .badge_r = 0.85f,
            .badge_g = 0.36f,
            .badge_b = 0.14f,
            .console_tab = 5,
        },
        {
            // The library/UI key stayed "genesis" while the repository
            // subdirectory and the tools are "md"; both live here now.
            .platform = RomPlatform::Genesis,
            .key = "genesis",
            .short_name = "MD",
            .full_name = "Sega Genesis / Mega Drive",
            .detail_name = "Sega Genesis / Mega Drive (68000)",
            .combo_label = "Sega Genesis / MD (genesis)",
            .system_dir = "md",
            .recomp_tool = "mdrecomp",
            .runtime_lib = "libmd_runtime.a",
            .game_main = "md_recomp_game_main.cpp",
            .cover_system = "Sega - Mega Drive - Genesis",
            .badge_r = 0.11f,
            .badge_g = 0.36f,
            .badge_b = 0.80f,
            .console_tab = 6,
            .needs_sms_psg = true,
        },
        {
            .platform = RomPlatform::NintendoDS,
            .key = "nds",
            .short_name = "NDS",
            .full_name = "Nintendo DS",
            .detail_name = "Nintendo DS (ARM9/ARM7)",
            .combo_label = "Nintendo DS (nds)",
            .system_dir = "nds",
            .recomp_tool = "ndsrecomp",
            .runtime_lib = "libnds_runtime.a",
            .game_main = "nds_recomp_game_main.cpp",
            .cover_system = "Nintendo - Nintendo DS",
            .badge_r = 0.63f,
            .badge_g = 0.18f,
            .badge_b = 0.30f,
            .console_tab = 7,
            .single_file_recomp = false,
            .needs_gpu3d = true,
            .honours_interpreter_only = false,
        },
        {
            .platform = RomPlatform::PSP,
            .key = "psp",
            .short_name = "PSP",
            .full_name = "PlayStation Portable",
            .detail_name = "PlayStation Portable (Allegrex)",
            .combo_label = "PlayStation Portable (psp)",
            .system_dir = "psp",
            .recomp_tool = "psprecomp",
            .runtime_lib = "libpsp_runtime.a",
            .game_main = "psp_recomp_game_main.cpp",
            .cover_system = "Sony - PlayStation Portable",
            .badge_r = 0.16f,
            .badge_g = 0.34f,
            .badge_b = 0.52f,
            .console_tab = 8,
            .single_file_recomp = false,
            .needs_gpu3d = true,
            .needs_mips = true,
            .needs_zlib = true,
            .honours_interpreter_only = false,
        },
        {
            // PS1 keeps its own software rasteriser (ps1/runtime/src/gpu.cpp),
            // so it does not link common/gpu3d.
            .platform = RomPlatform::PS1,
            .key = "ps1",
            .short_name = "PS1",
            .full_name = "PlayStation 1",
            .detail_name = "PlayStation 1 (R3000A + GTE)",
            .combo_label = "PlayStation 1 (ps1)",
            .system_dir = "ps1",
            .recomp_tool = "psxrecomp",
            .runtime_lib = "libps1_runtime.a",
            .game_main = "ps1_recomp_game_main.cpp",
            .cover_system = "Sony - PlayStation",
            .badge_r = 0.55f,
            .badge_g = 0.52f,
            .badge_b = 0.50f,
            .console_tab = 9,
            .single_file_recomp = false,
            .needs_mips = true,
            .honours_interpreter_only = false,
        },
    };

    for (size_t i = 0; i < t.size(); ++i) {
        t[i].manual_import_index = static_cast<int>(i);
    }
    return t;
}

}  // namespace

const std::vector<PlatformDescriptor>& platform_registry() {
    static const std::vector<PlatformDescriptor> kRegistry = build_registry();
    return kRegistry;
}

const PlatformDescriptor* find_platform(RomPlatform platform) {
    if (platform == RomPlatform::Unknown) {
        return nullptr;
    }
    const auto& reg = platform_registry();
    const auto it = std::find_if(reg.begin(), reg.end(), [platform](const PlatformDescriptor& d) {
        return d.platform == platform;
    });
    return it == reg.end() ? nullptr : &*it;
}

const PlatformDescriptor* find_platform(std::string_view key) {
    if (key.empty()) {
        return nullptr;
    }
    const auto& reg = platform_registry();
    const auto it = std::find_if(reg.begin(), reg.end(),
                                 [key](const PlatformDescriptor& d) { return d.key == key; });
    return it == reg.end() ? nullptr : &*it;
}

const char* platform_short_name(std::string_view key) {
    const auto* d = find_platform(key);
    return d != nullptr ? d->short_name : "?";
}

const char* platform_full_name(std::string_view key) {
    const auto* d = find_platform(key);
    return d != nullptr ? d->full_name : "Desconocida";
}

namespace {

// Default control schemes, moved verbatim from studio_views.cpp (Spec 008,
// task 1.2) so the README of an exported package can print the real scheme
// instead of the hardcoded NES/SNES one it printed for every console.
constexpr PlatformControl kControlsNes[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Boton A", "X / J"},
    {"Boton B", "Z / K"},
    {"Start / Select", "Enter / Tab o Shift"},
};
constexpr PlatformControl kControlsSnes[] = {
    {"Cruceta", "Flechas / WASD"},
    {"B / A", "Z / X (J / K)"},
    {"Y / X", "C / V (L / I)"},
    {"L / R", "Q / E"},
    {"Start / Select", "Enter / Tab o Shift"},
};
constexpr PlatformControl kControlsGb[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Boton A / B", "Z / X (J / K)"},
    {"Start / Select", "Enter / Backspace o Shift"},
};
constexpr PlatformControl kControlsGba[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Boton A / B", "Z / X (J / K)"},
    {"L / R", "Q / E (U / I)"},
    {"Start / Select", "Enter / Backspace o Shift"},
};
constexpr PlatformControl kControlsSms[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Boton 1", "Z / J"},
    {"Boton 2", "X / K"},
    {"Pause (NMI)", "Enter / Espacio"},
};
constexpr PlatformControl kControlsGg[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Boton 1", "Z / J"},
    {"Boton 2", "X / K"},
    {"Start", "Enter / Espacio"},
};
constexpr PlatformControl kControlsPce[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Boton I", "Z / J"},
    {"Boton II", "X / K"},
    {"Run / Select", "Enter / Shift o Tab"},
};
constexpr PlatformControl kControlsGenesis[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Botones A / B / C", "Z / X / C  (o J / K / L)"},
    {"Botones X / Y / Z", "Q / E / R  (o U / I / O)"},
    {"Start / Mode", "Enter / Shift o Retroceso"},
};
constexpr PlatformControl kControlsNds[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Botones A / B / X / Y", "X / Z / V / C  (o J / K / I / L)"},
    {"Gatillos L / R", "Q / E  (o U / O)"},
    {"Start / Select", "Enter / Shift o Retroceso"},
    {"Pantalla Tactil", "Clic / arrastrar en pantalla inferior"},
};
constexpr PlatformControl kControlsPsp[] = {
    {"Cruceta", "Flechas"},
    {"Stick Analogico", "T / F / G / H  (o mando)"},
    {"Botones X / O / [] / /\\", "Z / X / A / S  (o J / K / U / I)"},
    {"Gatillos L / R", "Q / E"},
    {"Start / Select", "Enter / Shift o Retroceso"},
};
constexpr PlatformControl kControlsPs1[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Botones X / O / [] / /\\", "Z / X / C / V  (o J / K / U / I)"},
    {"Gatillos L1 / R1", "Q / E"},
    {"Gatillos L2 / R2", "1 / 3"},
    {"Start / Select", "Enter / Shift o Retroceso"},
};
constexpr PlatformControl kControlsGeneric[] = {
    {"Cruceta", "Flechas / WASD"},
    {"Botones", "Z / X"},
    {"Start", "Enter"},
};

}  // namespace

std::span<const PlatformControl> platform_controls(RomPlatform platform) {
    switch (platform) {
        case RomPlatform::NES:
            return kControlsNes;
        case RomPlatform::SNES:
            return kControlsSnes;
        case RomPlatform::GameBoy:
        case RomPlatform::GameBoyColor:
            return kControlsGb;
        case RomPlatform::GameBoyAdvance:
            return kControlsGba;
        case RomPlatform::MasterSystem:
            return kControlsSms;
        case RomPlatform::GameGear:
            return kControlsGg;
        case RomPlatform::PCEngine:
            return kControlsPce;
        case RomPlatform::Genesis:
            return kControlsGenesis;
        case RomPlatform::NintendoDS:
            return kControlsNds;
        case RomPlatform::PSP:
            return kControlsPsp;
        case RomPlatform::PS1:
            return kControlsPs1;
        default:
            return kControlsGeneric;
    }
}

int platform_console_tab_count() {
    int max_tab = -1;
    for (const auto& d : platform_registry()) {
        max_tab = std::max(max_tab, d.console_tab);
    }
    return max_tab + 1;
}

}  // namespace dragon::studio
