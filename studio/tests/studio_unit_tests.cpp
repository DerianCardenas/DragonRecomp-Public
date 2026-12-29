#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "dragon/config.h"
#include "dragon/fallback.h"
#include "dragon/process.h"
#include "studio/cover_manager.h"
#include "studio/library.h"
#include "studio/packager.h"
#include "studio/pipeline.h"
#include "studio/platform_registry.h"
#include "studio/rom_detector.h"
#include "studio/settings.h"

using namespace dragon::studio;

namespace {

std::filesystem::path g_test_build_root = "build";

std::string resolve_recomp_tool(const char* subdir, const char* tool_name) {
#if defined(_WIN32)
    const std::string bin = std::string(tool_name) + ".exe";
#else
    const std::string bin = tool_name;
#endif
    const auto cand1 = g_test_build_root / subdir / "recompiler" / bin;
    if (std::filesystem::exists(cand1)) {
        return cand1.string();
    }
    const auto cand2 = std::filesystem::path("build") / subdir / "recompiler" / bin;
    if (std::filesystem::exists(cand2)) {
        return cand2.string();
    }
    return (g_test_build_root / subdir / "recompiler" / tool_name).string();
}

// ---------------------------------------------------------------------------
// Spec 008, task 1.1 — PlatformDescriptor / PlatformRegistry
// ---------------------------------------------------------------------------

void test_platform_registry_covers_every_platform() {
    std::cout << "[Test] platform_registry covers every RomPlatform...\n";
    const auto& reg = platform_registry();
    assert(reg.size() == 12);

    // Every enumerator except Unknown must have exactly one row. Unknown must
    // have none, so callers get nullptr instead of silently getting NES.
    const RomPlatform all[] = {
        RomPlatform::NES,
        RomPlatform::SNES,
        RomPlatform::GameBoy,
        RomPlatform::GameBoyColor,
        RomPlatform::GameBoyAdvance,
        RomPlatform::MasterSystem,
        RomPlatform::GameGear,
        RomPlatform::PCEngine,
        RomPlatform::Genesis,
        RomPlatform::NintendoDS,
        RomPlatform::PSP,
        RomPlatform::PS1,
    };
    for (RomPlatform p : all) {
        const auto* d = find_platform(p);
        assert(d != nullptr);
        assert(d->platform == p);
        // No row may be left with a placeholder in a field that is always used.
        assert(!d->key.empty());
        assert(std::strcmp(d->short_name, "?") != 0);
        assert(std::strcmp(d->full_name, "Desconocida") != 0);
        assert(std::strcmp(d->detail_name, "Desconocida") != 0);
        assert(d->combo_label[0] != '\0');
        assert(d->system_dir[0] != '\0');
        assert(d->recomp_tool[0] != '\0');
        assert(d->runtime_lib[0] != '\0');
        assert(d->game_main[0] != '\0');
        assert(d->cover_system[0] != '\0');
        // Round-trip through the string key.
        assert(find_platform(d->key) == d);
    }
    assert(find_platform(RomPlatform::Unknown) == nullptr);
    assert(find_platform(std::string_view("")) == nullptr);
    assert(find_platform(std::string_view("megadrive")) == nullptr);

    // Keys are unique and the combo index is the row index.
    for (size_t i = 0; i < reg.size(); ++i) {
        assert(reg[i].manual_import_index == static_cast<int>(i));
        for (size_t j = i + 1; j < reg.size(); ++j) {
            assert(reg[i].key != reg[j].key);
            assert(reg[i].platform != reg[j].platform);
        }
    }
    std::cout << "  OK (12 platforms, unique keys, index == row)\n";
}

void test_platform_registry_console_tabs() {
    std::cout << "[Test] platform_registry console tabs...\n";
    // 12 platforms share 10 tabs: gb+gbc and sms+gg are grouped.
    assert(platform_console_tab_count() == 10);
    assert(find_platform(RomPlatform::GameBoy)->console_tab ==
           find_platform(RomPlatform::GameBoyColor)->console_tab);
    assert(find_platform(RomPlatform::MasterSystem)->console_tab ==
           find_platform(RomPlatform::GameGear)->console_tab);

    // Every tab index in [0, count) must be claimed by at least one platform,
    // otherwise the library would draw an empty tab.
    for (int tab = 0; tab < platform_console_tab_count(); ++tab) {
        bool found = false;
        for (const auto& d : platform_registry()) {
            if (d.console_tab == tab) {
                found = true;
                break;
            }
        }
        assert(found);
    }

    // The regression this table fixes: NDS/PSP/PS1 used to land on the NES tab
    // and render with the grey "?" badge.
    assert(find_platform(RomPlatform::NintendoDS)->console_tab == 7);
    assert(find_platform(RomPlatform::PSP)->console_tab == 8);
    assert(find_platform(RomPlatform::PS1)->console_tab == 9);
    assert(std::strcmp(platform_short_name("nds"), "NDS") == 0);
    assert(std::strcmp(platform_short_name("psp"), "PSP") == 0);
    assert(std::strcmp(platform_short_name("ps1"), "PS1") == 0);
    assert(std::strcmp(platform_short_name("desconocido"), "?") == 0);
    assert(std::strcmp(platform_full_name("desconocido"), "Desconocida") == 0);
    std::cout << "  OK (10 tabs, NDS/PSP/PS1 no longer fall back to NES)\n";
}

void test_platform_registry_toolchain_fields() {
    std::cout << "[Test] platform_registry toolchain fields...\n";
    // The library/UI key and the repository subdirectory differ for Genesis;
    // both must be what the rest of the tree already uses.
    const auto* md = find_platform(RomPlatform::Genesis);
    assert(md->key == "genesis");
    assert(std::strcmp(md->system_dir, "md") == 0);
    assert(std::strcmp(md->recomp_tool, "mdrecomp") == 0);
    assert(md->needs_sms_psg);

    // gb/gbc and sms/gg share one runtime and one recompiler.
    assert(std::strcmp(find_platform(RomPlatform::GameBoyColor)->system_dir, "gb") == 0);
    assert(std::strcmp(find_platform(RomPlatform::GameGear)->recomp_tool, "smsrecomp") == 0);

    // `runtime_lib` and `game_main` must match `system_dir` for every row;
    // these three strings used to be set by three separate if/else chains.
    for (const auto& d : platform_registry()) {
        assert(d.runtime_lib == std::string("lib") + d.system_dir + "_runtime.a");
        assert(d.game_main == std::string(d.system_dir) + "_recomp_game_main.cpp");
    }

    // Build switches: only the four platforms that genuinely need them.
    assert(find_platform(RomPlatform::NintendoDS)->needs_gpu3d);
    assert(find_platform(RomPlatform::PSP)->needs_gpu3d);
    assert(!find_platform(RomPlatform::PS1)->needs_gpu3d);  // own software GPU
    assert(find_platform(RomPlatform::PSP)->needs_mips);
    assert(find_platform(RomPlatform::PS1)->needs_mips);
    assert(find_platform(RomPlatform::PSP)->needs_zlib);
    assert(!find_platform(RomPlatform::PS1)->needs_zlib);

    // `--single-file` is passed to everything except GBA/NDS/PSP/PS1.
    for (const auto& d : platform_registry()) {
        const bool expect_single = d.platform != RomPlatform::GameBoyAdvance &&
                                   d.platform != RomPlatform::NintendoDS &&
                                   d.platform != RomPlatform::PSP && d.platform != RomPlatform::PS1;
        assert(d.single_file_recomp == expect_single);
    }
    std::cout << "  OK (dirs, tools, archives and build switches consistent)\n";
}

void test_platform_registry_matches_library_and_rominfo() {
    std::cout << "[Test] platform_registry agrees with platform_key/platform_name...\n";
    // `platform_key()` (library.cpp) and `RomInfo::platform_name()` now read the
    // registry; check they still produce the values stored in library.toml.
    assert(platform_key(RomPlatform::NES) == "nes");
    assert(platform_key(RomPlatform::Genesis) == "genesis");
    assert(platform_key(RomPlatform::PS1) == "ps1");
    assert(platform_key(RomPlatform::Unknown) == "unknown");
    for (const auto& d : platform_registry()) {
        assert(platform_key(d.platform) == std::string(d.key));
        RomInfo info;
        info.platform = d.platform;
        assert(info.platform_name() == std::string(d.detail_name));
    }
    RomInfo unknown;
    assert(unknown.platform_name() == "Desconocida");

    // Cover system names feed libretro-thumbnails URLs.
    assert(CoverManager::get_system_name("ps1") == "Sony - PlayStation");
    assert(CoverManager::get_system_name("genesis") == "Sega - Mega Drive - Genesis");
    assert(CoverManager::get_system_name("desconocido").empty());
    std::cout << "  OK (library keys, detail names and cover systems unchanged)\n";
}

void test_platform_controls_every_console() {
    std::cout << "[Test] platform_controls for every console...\n";
    // Every platform must have a scheme with a d-pad row and at least one
    // action button; Genesis, NDS and PSP used to be missing entirely and the
    // exported README printed the NES/SNES layout for all of them.
    for (const auto& d : platform_registry()) {
        const auto rows = platform_controls(d.platform);
        assert(rows.size() >= 3);
        bool has_dpad = false;
        for (const auto& r : rows) {
            assert(r.action != nullptr && r.action[0] != '\0');
            assert(r.keys != nullptr && r.keys[0] != '\0');
            if (std::strstr(r.action, "Cruceta") != nullptr) {
                has_dpad = true;
            }
        }
        assert(has_dpad);
    }

    // Schemes are actually per console, not one shared default.
    const auto ps1 = platform_controls(RomPlatform::PS1);
    const auto nes = platform_controls(RomPlatform::NES);
    assert(ps1.size() != nes.size() || std::strcmp(ps1[1].action, nes[1].action) != 0);
    // PS1/PSP get shoulder buttons, NDS gets the touch screen, Genesis gets
    // its 6-button row.
    const auto has_action = [](std::span<const PlatformControl> rows, const char* needle) {
        for (const auto& r : rows) {
            if (std::strstr(r.action, needle) != nullptr) {
                return true;
            }
        }
        return false;
    };
    assert(has_action(ps1, "Gatillos L2"));
    assert(has_action(platform_controls(RomPlatform::PSP), "Stick"));
    assert(has_action(platform_controls(RomPlatform::NintendoDS), "Tactil"));
    assert(has_action(platform_controls(RomPlatform::Genesis), "X / Y / Z"));
    assert(!has_action(platform_controls(RomPlatform::NES), "Gatillos"));

    // gb/gbc share a scheme, as they share a runtime.
    assert(platform_controls(RomPlatform::GameBoy).data() ==
           platform_controls(RomPlatform::GameBoyColor).data());
    // Unknown falls back to the short generic scheme rather than nothing.
    assert(platform_controls(RomPlatform::Unknown).size() == 3);
    std::cout << "  OK (12 schemes, each with its own buttons)\n";
}

void test_platform_interpreter_only_support() {
    std::cout << "[Test] honours_interpreter_only matches the recompilers...\n";
    // Studio's auto-repair writes `interpreter_only` only where the flag has an
    // effect; since Spec 008 task 2.4 that is every console.
    for (const auto& d : platform_registry()) {
        assert(d.honours_interpreter_only);
    }
    // SMS/GG, PCE and Genesis were excluded before even though they honour it.
    assert(find_platform(RomPlatform::MasterSystem)->honours_interpreter_only);
    assert(find_platform(RomPlatform::GameGear)->honours_interpreter_only);
    assert(find_platform(RomPlatform::PCEngine)->honours_interpreter_only);
    assert(find_platform(RomPlatform::Genesis)->honours_interpreter_only);
    std::cout << "  OK (all 12 platforms eligible for the interpreter fallback)\n";
}

void test_portable_binary_rejects_roms() {
    std::cout << "[Test] portable executable detection rejects ROM extensions...\n";
    // A ROM is never the portable game binary. PSP .elf/.prx are real ELF
    // files, so without the extension check they passed the magic test and
    // were imported as the executable (Spec 008, task 1.2).
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / "dragon_portable_exts_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    const auto write_elf = [](const fs::path& p) {
        std::ofstream out(p, std::ios::binary);
        const unsigned char elf[] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0};
        out.write(reinterpret_cast<const char*>(elf), sizeof(elf));
    };

    // A PSP package: the real binary has no extension, and the ISO/PRX next to
    // it are ROMs. Only the binary may be reported as the executable.
    write_elf(dir / "mi-juego");
    write_elf(dir / "EBOOT.PRX");
    write_elf(dir / "game.iso");
    PortableInspection insp = GameLibrary::inspect_portable_folder(dir);
    assert(insp.executable_linux.filename() == "mi-juego");

    // With only ROMs present, nothing may be reported as the executable.
    fs::remove(dir / "mi-juego", ec);
    insp = GameLibrary::inspect_portable_folder(dir);
    if (!insp.executable_linux.empty()) {
        std::cerr << "  FAIL: " << insp.executable_linux.filename().string()
                  << " was taken for the portable executable\n";
        assert(false);
    }

    // Same for every other console's ROM extensions, ELF magic or not.
    for (const char* rom : {"game.nes", "game.sfc", "game.gb", "game.gba", "game.sms", "game.gg",
                            "game.pce", "game.md", "game.bin", "game.nds", "game.cso", "game.pbp",
                            "game.elf", "game.cue", "game.psexe"}) {
        write_elf(dir / rom);
    }
    insp = GameLibrary::inspect_portable_folder(dir);
    if (!insp.executable_linux.empty()) {
        std::cerr << "  FAIL: " << insp.executable_linux.filename().string()
                  << " was taken for the portable executable\n";
        assert(false);
    }

    fs::remove_all(dir, ec);
    std::cout << "  OK (ROMs never taken for the executable; the real binary still is)\n";
}

void test_detect_rom_nes() {
    std::cout << "[Test] detect_rom NES...\n";
    const std::filesystem::path nes_path = "roms/nes/smb.nes";
    if (!std::filesystem::exists(nes_path)) {
        std::cout << "  (skipped: roms/nes/smb.nes not present)\n";
        return;
    }

    RomInfo info = detect_rom(nes_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::NES);
    assert(info.mapper == 0);
    assert(info.prg_size_kb == 32);
    assert(info.chr_size_kb == 8);
    assert(!info.sha1.empty());
    std::cout << "  NES detection passed: " << info.clean_name << " (SHA-1: " << info.sha1 << ")\n";
}

void test_detect_rom_snes() {
    std::cout << "[Test] detect_rom SNES...\n";
    const std::filesystem::path snes_path = "roms/snes/smb_snes.sfc";
    if (!std::filesystem::exists(snes_path)) {
        std::cout << "  (skipped: roms/snes/smb_snes.sfc not present)\n";
        return;
    }

    RomInfo info = detect_rom(snes_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::SNES);
    assert(info.map_mode_str == "hirom");
    assert(info.internal_title == "SUPER MARIO BROS.SNES");
    assert(!info.sha1.empty());
    std::cout << "  SNES detection passed: " << info.clean_name << " (SHA-1: " << info.sha1
              << ")\n";
}

void test_detect_rom_gb_and_gbc() {
    std::cout << "[Test] detect_rom GB and GBC...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_gb_detect";
    std::filesystem::create_directories(temp_dir);

    // 1. Synthetic DMG Game Boy ROM
    const auto dmg_path = temp_dir / "tetris_test.gb";
    {
        std::vector<uint8_t> data(32768, 0);
        static constexpr uint8_t kLogo[48] = {
            0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83,
            0x00, 0x0C, 0x00, 0x0D, 0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
            0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99, 0xBB, 0xBB, 0x67, 0x63,
            0x6E, 0x0E, 0xEC, 0xCC, 0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E};
        std::memcpy(data.data() + 0x0104, kLogo, sizeof(kLogo));
        const char title[] = "TETRIS";
        std::memcpy(data.data() + 0x0134, title, sizeof(title) - 1);
        data[0x0143] = 0x00;  // DMG only
        data[0x0147] = 0x01;  // MBC1
        data[0x0148] = 0x01;  // 64 KiB
        data[0x0149] = 0x02;  // 8 KiB RAM

        // Checksum
        uint8_t csum = 0;
        for (size_t i = 0x0134; i <= 0x014C; ++i) {
            csum = static_cast<uint8_t>(csum - data[i] - 1U);
        }
        data[0x014D] = csum;

        std::ofstream out(dmg_path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }

    RomInfo dmg_info = detect_rom(dmg_path);
    assert(dmg_info.is_valid());
    assert(dmg_info.platform == RomPlatform::GameBoy);
    assert(dmg_info.clean_name == "TETRIS");
    assert(dmg_info.mbc_type_str == "MBC1");
    assert(dmg_info.rom_size_kb == 64);
    assert(dmg_info.ram_size_kb == 8);

    // 2. Synthetic Game Boy Color ROM
    const auto gbc_path = temp_dir / "pkmn_gold.gbc";
    {
        std::vector<uint8_t> data(65536, 0);
        static constexpr uint8_t kLogo[48] = {
            0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83,
            0x00, 0x0C, 0x00, 0x0D, 0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
            0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99, 0xBB, 0xBB, 0x67, 0x63,
            0x6E, 0x0E, 0xEC, 0xCC, 0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E};
        std::memcpy(data.data() + 0x0104, kLogo, sizeof(kLogo));
        const char title[] = "POKEMON GOLD";
        std::memcpy(data.data() + 0x0134, title, sizeof(title) - 1);
        data[0x0143] = 0x80;  // CGB supported
        data[0x0147] = 0x10;  // MBC3+TIMER+RAM+BATTERY
        data[0x0148] = 0x02;  // 128 KiB
        data[0x0149] = 0x03;  // 32 KiB RAM

        uint8_t csum = 0;
        for (size_t i = 0x0134; i <= 0x014C; ++i) {
            csum = static_cast<uint8_t>(csum - data[i] - 1U);
        }
        data[0x014D] = csum;

        std::ofstream out(gbc_path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }

    RomInfo gbc_info = detect_rom(gbc_path);
    assert(gbc_info.is_valid());
    assert(gbc_info.platform == RomPlatform::GameBoyColor);
    assert(gbc_info.cgb_flag == true);
    assert(gbc_info.battery == true);
    assert(gbc_info.mbc_type_str == "MBC3+TIMER+RAM+BATTERY");

    std::filesystem::remove_all(temp_dir);
    std::cout << "  GB and GBC detection tests passed!\n";
}

void test_detect_rom_gba() {
    std::cout << "[Test] detect_rom GBA...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_gba_detect";
    std::filesystem::create_directories(temp_dir);

    const auto gba_path = temp_dir / "emerald_test.gba";
    {
        std::vector<uint8_t> data(0x2000, 0);
        // ARM branch at 0x00: B 0x080000C0
        data[0x00] = 0x2E;
        data[0x01] = 0x00;
        data[0x02] = 0x00;
        data[0x03] = 0xEA;
        const char title[] = "POKEMON EMER";
        std::memcpy(data.data() + 0xA0, title, 12);
        const char code[] = "BPEE";
        std::memcpy(data.data() + 0xAC, code, 4);
        data[0xB2] = 0x96;
        uint8_t chk = 0;
        for (size_t i = 0xA0; i <= 0xBC; ++i) {
            chk = static_cast<uint8_t>(chk - data[i]);
        }
        data[0xBD] = static_cast<uint8_t>(chk - 0x19U);
        const char sig[] = "FLASH1M_V103";
        std::memcpy(data.data() + 0x1000, sig, sizeof(sig) - 1);

        std::ofstream out(gba_path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }

    RomInfo gba_info = detect_rom(gba_path);
    assert(gba_info.is_valid());
    assert(gba_info.platform == RomPlatform::GameBoyAdvance);
    assert(gba_info.clean_name == "POKEMON EMER");
    assert(gba_info.game_code == "BPEE");
    assert(gba_info.save_type_str == "FLASH 128K");
    assert(gba_info.battery == true);

    std::filesystem::remove_all(temp_dir);
    std::cout << "  GBA detection tests passed!\n";
}

void test_detect_rom_invalid() {
    std::cout << "[Test] detect_rom invalid...\n";
    RomInfo info = detect_rom("non_existent_file.xyz");
    assert(!info.is_valid());
    assert(info.platform == RomPlatform::Unknown);
    std::cout << "  Invalid ROM detection passed.\n";
}

void test_packager() {
    std::cout << "[Test] packager create_portable_package...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_packager";
    std::filesystem::create_directories(temp_dir);

    const auto dummy_bin = temp_dir / "dummy_game";
    {
        std::ofstream out(dummy_bin);
        out << "#!/bin/sh\necho hello\n";
    }

    RomInfo dummy_rom;
    dummy_rom.clean_name = "Super Test Bros";
    dummy_rom.platform = RomPlatform::NES;
    dummy_rom.sha1 = "1234567890abcdef";
    dummy_rom.file_size = 32768;

    PackageOptions opts;
    opts.source_binary = dummy_bin;
    opts.rom_info = dummy_rom;
    opts.output_directory = temp_dir / "exported";
    opts.include_launcher_script = true;
    opts.include_desktop_entry = true;
    opts.bundle_sdl_library = false;

    PackageResult res = Packager::create_portable_package(opts);
    assert(res.success);
    assert(std::filesystem::exists(res.package_path));
    assert(std::filesystem::exists(res.executable_path));
    assert(std::filesystem::exists(res.package_path / "run.sh"));
    assert(std::filesystem::exists(res.package_path / "Super_Test_Bros.desktop"));
    assert(std::filesystem::exists(res.package_path / "README.txt"));
    assert(res.total_bytes > 0);

    // Verify run.sh contents (cd "$SCRIPT_DIR" and clean LD_LIBRARY_PATH)
    {
        std::ifstream in(res.package_path / "run.sh");
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        assert(content.find("cd \"$SCRIPT_DIR\"") != std::string::npos);
        assert(content.find("export LD_LIBRARY_PATH=\"$SCRIPT_DIR/lib\"") != std::string::npos);
    }

    // Spec 008, task 1.2: the README documents THIS console's controls. It used
    // to print the same NES/SNES list for every platform.
    {
        std::ifstream in(res.package_path / "README.txt");
        const std::string readme((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
        assert(readme.find("NES (6502)") != std::string::npos);
        assert(readme.find("Boton A") != std::string::npos);
        // No SNES-only bindings in a NES package.
        assert(readme.find("Boton Y (SNES)") == std::string::npos);
        assert(readme.find("Gatillos") == std::string::npos);

        // Re-package the same binary as a PSP title and check the README
        // follows the console rather than the hardcoded list.
        PackageOptions psp_opts = opts;
        psp_opts.rom_info.platform = RomPlatform::PSP;
        psp_opts.output_directory = temp_dir / "exported_psp";
        const PackageResult psp_res = Packager::create_portable_package(psp_opts);
        assert(psp_res.success);
        std::ifstream psp_in(psp_res.package_path / "README.txt");
        const std::string psp_readme((std::istreambuf_iterator<char>(psp_in)),
                                     std::istreambuf_iterator<char>());
        assert(psp_readme.find("PlayStation Portable (Allegrex)") != std::string::npos);
        assert(psp_readme.find("Stick Analogico") != std::string::npos);
        assert(psp_readme.find("Gatillos L / R") != std::string::npos);
        assert(psp_readme.find("Boton A") == std::string::npos);
    }

    // Verify .desktop contents (absolute Exec and Path)
    {
        std::ifstream in(res.package_path / "Super_Test_Bros.desktop");
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        assert(content.find("Path=" + std::filesystem::absolute(res.package_path).string()) !=
               std::string::npos);
        assert(content.find("Exec=\"" +
                            std::filesystem::absolute(res.package_path / "run.sh").string()) !=
               std::string::npos);
    }

    std::filesystem::remove_all(temp_dir);
    std::cout << "  Packager tests passed: created valid standalone Linux package structure.\n";
}

void test_packager_windows() {
    std::cout << "[Test] packager create_portable_package (Windows)...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_packager_win";
    std::filesystem::create_directories(temp_dir);

    const auto dummy_bin = temp_dir / "dummy_game.exe";
    {
        std::ofstream out(dummy_bin);
        out << "MZ dummy pe header\n";
    }

    RomInfo dummy_rom;
    dummy_rom.clean_name = "Super Test Bros";
    dummy_rom.platform = RomPlatform::NES;
    dummy_rom.sha1 = "1234567890abcdef";
    dummy_rom.file_size = 32768;

    PackageOptions opts;
    opts.source_binary = dummy_bin;
    opts.rom_info = dummy_rom;
    opts.output_directory = temp_dir / "exported";
    opts.target_platform = TargetPlatform::Windows;
    opts.include_launcher_script = true;
    opts.bundle_standalone_cmake = true;
    opts.bundle_sdl_library = true;

    PackageResult res = Packager::create_portable_package(opts);
    assert(res.success);
    assert(std::filesystem::exists(res.package_path));
    assert(std::filesystem::exists(res.package_path / "Super_Test_Bros.exe"));
    assert(std::filesystem::exists(res.package_path / "run.bat"));
    assert(std::filesystem::exists(res.package_path / "build_windows.bat"));
    assert(std::filesystem::exists(res.package_path / "CMakeLists.txt"));
    assert(std::filesystem::exists(res.package_path / "README.txt"));
    assert(std::filesystem::exists(res.package_path / "src" / "game_main.cpp"));
    assert(std::filesystem::exists(res.package_path / "include" / "nes" / "cpu_state.h"));
    assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "dynlib.h"));
    assert(res.total_bytes > 0);

    // Also test packaging when source_binary has NO .exe extension (e.g. game_binary)
    {
        const auto dummy_bin_no_ext = temp_dir / "game_binary";
        {
            std::ofstream out(dummy_bin_no_ext);
            out << "MZ dummy pe header without ext\n";
        }
        PackageOptions opts_no_ext = opts;
        opts_no_ext.source_binary = dummy_bin_no_ext;
        opts_no_ext.output_directory = temp_dir / "exported_no_ext";
        opts_no_ext.target_platform = TargetPlatform::Windows;
        PackageResult res_no_ext = Packager::create_portable_package(opts_no_ext);
        assert(res_no_ext.success);
        assert(std::filesystem::exists(res_no_ext.package_path / "Super_Test_Bros.exe"));
        assert(std::filesystem::exists(res_no_ext.package_path / "run.bat"));
    }

    // Also test TargetPlatform::All
    opts.target_platform = TargetPlatform::All;
    PackageResult res_all = Packager::create_portable_package(opts);
    assert(res_all.success);
    assert(std::filesystem::exists(temp_dir / "exported" / "Super_Test_Bros_Linux"));
    assert(std::filesystem::exists(temp_dir / "exported" / "Super_Test_Bros_Windows"));

    std::filesystem::remove_all(temp_dir);
    std::cout << "  Packager Windows & Multiplatform tests passed: created valid standalone "
                 "Windows project structure.\n";
}

void test_pipeline_toml_generation() {
    std::cout << "[Test] pipeline generate_initial_toml...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_pipeline_toml";
    std::filesystem::create_directories(temp_dir);

    // Test NES SMB ROM
    const std::filesystem::path nes_path = "roms/nes/smb.nes";
    if (std::filesystem::exists(nes_path)) {
        RomInfo info = detect_rom(nes_path);
        assert(info.is_valid());

        Pipeline pipeline;
        const auto toml_path = temp_dir / "game_nes.toml";
        bool ok = pipeline.generate_initial_toml(info, toml_path);
        assert(ok);
        assert(std::filesystem::exists(toml_path));

        // Must load cleanly with strict TOML validator (no unknown keys in [output])
        dragon::GameConfig cfg = dragon::load_game_config(toml_path);
        assert(cfg.platform == "nes");
        assert(cfg.sha1 == info.sha1);
        std::cout << "  NES TOML generation and validation passed!\n";
    }

    // Test SNES SMB ROM
    const std::filesystem::path snes_path = "roms/snes/smb_snes.sfc";
    if (std::filesystem::exists(snes_path)) {
        RomInfo info = detect_rom(snes_path);
        assert(info.is_valid());

        Pipeline pipeline;
        const auto toml_path = temp_dir / "game_snes.toml";
        bool ok = pipeline.generate_initial_toml(info, toml_path);
        assert(ok);
        assert(std::filesystem::exists(toml_path));

        dragon::GameConfig cfg = dragon::load_game_config(toml_path);
        assert(cfg.platform == "snes");
        assert(cfg.sha1 == info.sha1);
        std::cout << "  SNES TOML generation and validation passed!\n";
    }

    // Test GB TOML Generation
    {
        RomInfo gb_info;
        gb_info.platform = RomPlatform::GameBoy;
        gb_info.clean_name = "Tetris";
        gb_info.file_path = "roms/gb/tetris.gb";
        gb_info.sha1 = "a1b2c3d4e5f60718293a4b5c6d7e8f9012345678";
        gb_info.mbc_type_str = "ROM ONLY";

        Pipeline pipeline;
        const auto toml_path = temp_dir / "game_gb.toml";
        bool ok = pipeline.generate_initial_toml(gb_info, toml_path);
        assert(ok);
        assert(std::filesystem::exists(toml_path));

        dragon::GameConfig cfg = dragon::load_game_config(toml_path);
        assert(cfg.platform == "gb");
        assert(cfg.sha1 == gb_info.sha1);
        assert(cfg.entry_points.size() >= 5);
        std::cout << "  GB TOML generation and validation passed!\n";
    }

    // Test GBA TOML Generation
    {
        RomInfo gba_info;
        gba_info.platform = RomPlatform::GameBoyAdvance;
        gba_info.clean_name = "Some Other GBA Game";
        gba_info.file_path = "roms/gba/game.gba";
        gba_info.sha1 = "f1e2d3c4b5a69788796a5b4c3d2e1f0987654321";
        gba_info.save_type_str = "FLASH 128K";

        Pipeline pipeline;
        const auto toml_path = temp_dir / "game_gba.toml";
        bool ok = pipeline.generate_initial_toml(gba_info, toml_path);
        assert(ok);
        assert(std::filesystem::exists(toml_path));

        dragon::GameConfig cfg = dragon::load_game_config(toml_path);
        assert(cfg.platform == "gba");
        assert(cfg.sha1 == gba_info.sha1);
        assert(cfg.entry_points.size() >= 1);
        assert(cfg.entry_points[0].addr == 0x08000000U);
        assert(!cfg.interpreter_only);
        std::cout << "  GBA TOML generation and validation passed!\n";
    }

    // Test GBA TOML Generation: Pokemon Emerald auto-falls-back to interpreter_only.
    // Its VBlank handler calls into the m4a sound-engine mixer, whose recompiled code
    // never returns (see docs/GBA_SPEC.md §6.1), freezing the title screen. Matched by
    // SHA-1 (robust) or by clean_name (covers a re-dumped/retitled copy of the ROM).
    {
        RomInfo emerald_info;
        emerald_info.platform = RomPlatform::GameBoyAdvance;
        emerald_info.clean_name = "Pokemon - Edicion Esmeralda (Spain)";
        emerald_info.file_path = "roms/gba/emerald.gba";
        emerald_info.sha1 = "fe1558a3dcb0360ab558969e09b690888b846dd9";
        emerald_info.save_type_str = "FLASH 128K";

        Pipeline pipeline;
        const auto toml_path = temp_dir / "game_gba_emerald.toml";
        bool ok = pipeline.generate_initial_toml(emerald_info, toml_path);
        assert(ok);

        dragon::GameConfig cfg = dragon::load_game_config(toml_path);
        assert(cfg.platform == "gba");
        assert(cfg.interpreter_only);
        std::cout << "  GBA Pokemon Emerald interpreter_only auto-fallback passed!\n";
    }

    std::filesystem::remove_all(temp_dir);
}

// Only changed sources are rewritten, so the other objects stay up to date.
void test_incremental_generated_sources() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / "dragon_studio_incremental";
    fs::remove_all(root);
    const auto gen = root / "generated";
    const auto staging = root / "generated.staging";
    const auto write = [](const fs::path& p, const std::string& text) {
        std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
    };
    const auto emit = [&](const std::vector<std::pair<std::string, std::string>>& files) {
        fs::create_directories(staging);
        for (const auto& [name, text] : files) {
            write(staging / name, text);
        }
    };

    emit({{"a.c", "int a;"}, {"b.c", "int b;"}, {"gone.c", "int g;"}, {"r.h", "//"}});
    assert(Pipeline::sync_generated_sources(staging, gen) == 4);
    assert(!fs::exists(staging));
    for (const char* obj : {"a.o", "b.o", "gone.o"}) {
        write(gen / obj, "obj");
    }
    const auto old_time = fs::last_write_time(gen / "a.c") - std::chrono::hours(1);
    fs::last_write_time(gen / "a.c", old_time);

    emit({{"a.c", "int a;"}, {"b.c", "int b2;"}, {"r.h", "//"}});
    assert(Pipeline::sync_generated_sources(staging, gen) == 1);
    assert(fs::last_write_time(gen / "a.c") == old_time);  // untouched
    assert(fs::file_size(gen / "b.c") == 7);
    assert(!fs::exists(gen / "gone.c") && !fs::exists(gen / "gone.o"));
    assert(fs::exists(gen / "a.o") && fs::exists(gen / "b.o"));

    // Objects survive only while the compiler command and runtime headers do.
    const auto inc = root / "include";
    fs::create_directories(inc);
    write(inc / "cpu.h", "struct Cpu {};");
    Pipeline::discard_objects_if_build_changed(gen, "cc -O1", {inc});
    assert(!fs::exists(gen / "a.o"));  // no record of how it was built
    write(gen / "a.o", "obj");
    Pipeline::discard_objects_if_build_changed(gen, "cc -O1", {inc});
    assert(fs::exists(gen / "a.o"));
    Pipeline::discard_objects_if_build_changed(gen, "cc -O2", {inc});
    assert(!fs::exists(gen / "a.o"));
    write(gen / "a.o", "obj");
    write(inc / "cpu.h", "struct Cpu { int x; };");
    Pipeline::discard_objects_if_build_changed(gen, "cc -O2", {inc});
    assert(!fs::exists(gen / "a.o"));
    fs::remove_all(root);
}

void test_pipeline_compile_nes() {
    std::cout << "[Test] pipeline compile_c_to_binary NES...\n";
    const std::filesystem::path nes_path = "roms/nes/smb.nes";
    if (!std::filesystem::exists(nes_path)) {
        std::cout << "  (skipped: roms/nes/smb.nes not present)\n";
        return;
    }

    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile";
    std::filesystem::create_directories(temp_dir);

    RomInfo info = detect_rom(nes_path);
    Pipeline pipeline;
    const auto toml_path = temp_dir / "game.toml";
    assert(pipeline.generate_initial_toml(info, toml_path));

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    // Run nesrecomp without invoking a shell
    const dragon::ProcessResult recomp_res =
        dragon::run_process({resolve_recomp_tool("nes", "nesrecomp"), toml_path.string(), "--rom",
                             nes_path.string(), "--out", gen_dir.string(), "--single-file"});
    assert(recomp_res.spawned && recomp_res.exit_code == 0);

    const auto out_bin = temp_dir / "game_bin";
    bool compiled = pipeline.compile_c_to_binary(info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));
    std::cout << "  NES native compilation passed: generated " << out_bin << "\n";

    std::filesystem::remove_all(temp_dir);
}

void test_pipeline_compile_snes() {
    std::cout << "[Test] pipeline compile_c_to_binary SNES...\n";
    const std::filesystem::path snes_path = "roms/snes/smb_snes.sfc";
    if (!std::filesystem::exists(snes_path)) {
        std::cout << "  (skipped: roms/snes/smb_snes.sfc not present)\n";
        return;
    }

    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile_snes";
    std::filesystem::create_directories(temp_dir);

    RomInfo info = detect_rom(snes_path);
    Pipeline pipeline;
    const auto toml_path = temp_dir / "game.toml";
    assert(pipeline.generate_initial_toml(info, toml_path));

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    // Run snesrecomp without invoking a shell
    const dragon::ProcessResult recomp_res =
        dragon::run_process({resolve_recomp_tool("snes", "snesrecomp"), toml_path.string(), "--rom",
                             snes_path.string(), "--out", gen_dir.string(), "--single-file"});
    assert(recomp_res.spawned && recomp_res.exit_code == 0);

    const auto out_bin = temp_dir / "game_bin";
    bool compiled = pipeline.compile_c_to_binary(info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));
    std::cout << "  SNES native compilation passed: generated " << out_bin << "\n";

    std::filesystem::remove_all(temp_dir);
}

void test_pipeline_compile_gb() {
    std::cout << "[Test] pipeline compile_c_to_binary GB...\n";
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile_gb";
    std::filesystem::create_directories(temp_dir);

    RomInfo gb_info;
    gb_info.platform = RomPlatform::GameBoy;
    gb_info.clean_name = "Tetris Recomp";
    gb_info.file_path = "roms/gb/tetris.gb";
    gb_info.sha1 = "a1b2c3d4e5f60718293a4b5c6d7e8f9012345678";
    gb_info.mbc_type_str = "ROM ONLY";

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    // Mock generated C file and header matching gb_recomp_game_main expectations
    {
        std::ofstream h(gen_dir / "recomp_functions.h");
        h << "#pragma once\n"
          << "#include <stddef.h>\n"
          << "#include \"gb/cpu_state.h\"\n"
          << "#ifdef __cplusplus\n"
          << "extern \"C\" {\n"
          << "#endif\n"
          << "void func_00_0100(CpuState* cpu);\n"
          << "extern const RecompFuncEntry kRecompDispatchTable[];\n"
          << "extern const size_t kRecompDispatchTableCount;\n"
          << "#ifdef __cplusplus\n"
          << "}\n"
          << "#endif\n";

        std::ofstream c(gen_dir / "game.c");
        c << "#include \"recomp_functions.h\"\n"
          << "void func_00_0100(CpuState* cpu) {\n"
          << "    if (cpu) cpu->halted = 1;\n"
          << "}\n"
          << "const RecompFuncEntry kRecompDispatchTable[] = {\n"
          << "    { 0x0100U, 0U, func_00_0100 }\n"
          << "};\n"
          << "const size_t kRecompDispatchTableCount = 1;\n";
    }

    Pipeline pipeline;
    const auto out_bin = temp_dir / "game_bin";
    bool compiled = pipeline.compile_c_to_binary(gb_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "GB Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));
    std::cout << "  GB native compilation passed: generated " << out_bin << "\n";

    // Test packager with GB binary
    PackageOptions opts;
    opts.source_binary = out_bin;
    opts.generated_dir = gen_dir;
    opts.rom_info = gb_info;
    opts.output_directory = temp_dir / "exported";
    opts.include_launcher_script = true;
    opts.include_desktop_entry = true;
    opts.bundle_standalone_cmake = true;

    PackageResult res = Packager::create_portable_package(opts);
    assert(res.success);
    assert(std::filesystem::exists(res.package_path / "run.sh"));
    assert(std::filesystem::exists(res.package_path / "CMakeLists.txt"));
    assert(std::filesystem::exists(res.package_path / "include" / "gb" / "bus.h"));
    std::cout << "  GB standalone package bundle passed!\n";

    std::filesystem::remove_all(temp_dir);
}

void test_pipeline_compile_gba() {
    std::cout << "[Test] pipeline compile_c_to_binary GBA...\n";
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile_gba";
    std::filesystem::create_directories(temp_dir);

    RomInfo gba_info;
    gba_info.platform = RomPlatform::GameBoyAdvance;
    gba_info.clean_name = "Emerald Recomp";
    gba_info.file_path = "roms/gba/emerald.gba";
    gba_info.sha1 = "f1e2d3c4b5a69788796a5b4c3d2e1f0987654321";
    gba_info.save_type_str = "FLASH 128K";

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    {
        std::ofstream h(gen_dir / "recomp_functions.h");
        h << "#pragma once\n"
          << "#include <stddef.h>\n"
          << "#include \"gba/cpu_state.h\"\n"
          << "#ifdef __cplusplus\n"
          << "extern \"C\" {\n"
          << "#endif\n"
          << "void func_08000000_arm(CpuState* cpu);\n"
          << "extern const RecompFuncEntry kRecompDispatchTable[];\n"
          << "extern const size_t kRecompDispatchTableCount;\n"
          << "#ifdef __cplusplus\n"
          << "}\n"
          << "#endif\n";

        std::ofstream c(gen_dir / "recomp_000.c");
        c << "#include \"recomp_functions.h\"\n"
          << "void func_08000000_arm(CpuState* cpu) {\n"
          << "    if (cpu) cpu->halted = 1;\n"
          << "}\n"
          << "const RecompFuncEntry kRecompDispatchTable[] = {\n"
          << "    { 0x08000000U, 0U, &func_08000000_arm },\n"
          << "    { 0U, 0U, (RecompFunc)0 }\n"
          << "};\n"
          << "const size_t kRecompDispatchTableCount = 1U;\n";
    }

    Pipeline pipeline;
    const auto out_bin = temp_dir / "game_bin";
    bool compiled = pipeline.compile_c_to_binary(gba_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "GBA Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));
    std::cout << "  GBA native compilation passed: generated " << out_bin << "\n";

    PackageOptions opts;
    opts.source_binary = out_bin;
    opts.generated_dir = gen_dir;
    opts.rom_info = gba_info;
    opts.output_directory = temp_dir / "exported";
    opts.include_launcher_script = true;
    opts.include_desktop_entry = true;
    opts.bundle_standalone_cmake = true;

    PackageResult res = Packager::create_portable_package(opts);
    assert(res.success);
    assert(std::filesystem::exists(res.package_path / "run.sh"));
    assert(std::filesystem::exists(res.package_path / "CMakeLists.txt"));
    assert(std::filesystem::exists(res.package_path / "include" / "gba" / "bus.h"));
    std::cout << "  GBA standalone package bundle passed!\n";

    std::filesystem::remove_all(temp_dir);
}

void test_diagnose_and_repair() {
    std::cout << "[Test] pipeline diagnose_and_repair (honest contract)...\n";
    Pipeline pipeline;

    // No active ROM: must fail honestly.
    auto res_empty = pipeline.diagnose_and_repair(DiagnosticSymptom::GrayScreen);
    assert(!res_empty.success);
    assert(!res_empty.summary.empty());

    const std::filesystem::path nes_path = "roms/nes/smb.nes";
    if (std::filesystem::exists(nes_path)) {
        RomInfo info = detect_rom(nes_path);
        assert(info.is_valid());
        // start_pipeline sets the active ROM (and kicks off a background
        // recompile that the Pipeline destructor will join).
        pipeline.start_pipeline(info);

        // Honest contract: symptoms with no safe automatic repair report
        // success == false with an explanatory, non-empty summary — they must
        // NOT claim a fictional hardware fix.
        const DiagnosticSymptom no_autofix[] = {
            DiagnosticSymptom::GrayScreen,  // no pending learned fallbacks => nothing to do
            DiagnosticSymptom::BlueScreen,
            DiagnosticSymptom::CorruptGraphics,
            DiagnosticSymptom::ControlsUnresponsive,
            DiagnosticSymptom::AbnormalSpeed,
            DiagnosticSymptom::NoSound,
        };
        for (DiagnosticSymptom s : no_autofix) {
            auto res = pipeline.diagnose_and_repair(s);
            assert(!res.success);
            assert(!res.summary.empty());
        }

        pipeline.cancel();
    }

    assert(std::filesystem::exists("knowledge/nes.toml"));
    assert(std::filesystem::exists("knowledge/snes.toml"));
    std::cout << "  Diagnostic honest-contract test passed!\n";
}

void test_pipeline_compile_settings() {
    std::cout << "[Test] pipeline compile threads & optimization defaults...\n";
    Pipeline pipeline;
    assert(pipeline.max_compile_threads() == 2U);
    assert(pipeline.compile_opt_level() == CompileOptLevel::Fast);

    pipeline.set_max_compile_threads(0U);
    assert(pipeline.max_compile_threads() == 1U);

    pipeline.set_max_compile_threads(2U);
    assert(pipeline.max_compile_threads() == 2U);

    pipeline.set_compile_opt_level(CompileOptLevel::Balanced);
    assert(pipeline.compile_opt_level() == CompileOptLevel::Balanced);

    pipeline.set_compile_opt_level(CompileOptLevel::None);
    assert(pipeline.compile_opt_level() == CompileOptLevel::None);

    pipeline.set_compile_opt_level(CompileOptLevel::Aggressive);
    assert(pipeline.compile_opt_level() == CompileOptLevel::Aggressive);

    assert(pipeline.compile_log().empty());
    std::cout << "  Pipeline compile settings test passed!\n";
}

void test_studio_settings() {
    std::cout << "[Test] studio settings persistence & defaults...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_settings";
    std::filesystem::create_directories(temp_dir);
    const auto cfg_path = temp_dir / "settings.toml";

    StudioSettings def = SettingsStore::defaults();
    assert(def.max_compile_threads == Pipeline::kDefaultCompileThreads);
    assert(def.opt_level == CompileOptLevel::Fast);
    assert(def.dark_mode == true);
    assert(def.accent_color == AccentColor::Orange);
    assert(def.auto_save_state == true);
    assert(def.default_crt_filter == false);
    assert(!def.export_directory.empty());
    // Spec 008 task 1.3: Studio opens maximized, never forced fullscreen, and
    // with no stored size it falls back to the one main() asks for (width 0).
    assert(def.window_maximized == true);
    assert(def.window_fullscreen == false);
    assert(def.window_width == 0);
    assert(def.window_height == 0);

    assert(std::string(opt_level_flag(CompileOptLevel::None)) == "-O0");
    assert(std::string(opt_level_flag(CompileOptLevel::Fast)) == "-O1");
    assert(std::string(opt_level_flag(CompileOptLevel::Balanced)) == "-O2");
    assert(std::string(opt_level_flag(CompileOptLevel::Aggressive)) == "-O3");
    assert(opt_level_from_flag("-O0") == CompileOptLevel::None);
    assert(opt_level_from_flag("-O2") == CompileOptLevel::Balanced);
    assert(opt_level_from_flag("-O3") == CompileOptLevel::Aggressive);

    assert(accent_color_from_key(accent_color_key(AccentColor::Cyan)) == AccentColor::Cyan);
    assert(accent_color_from_key(accent_color_key(AccentColor::Purple)) == AccentColor::Purple);
    assert(accent_color_from_key(accent_color_key(AccentColor::Green)) == AccentColor::Green);

    StudioSettings custom;
    custom.max_compile_threads = 8;
    custom.opt_level = CompileOptLevel::Aggressive;
    custom.export_directory = temp_dir / "MyExports";
    custom.dark_mode = false;
    custom.accent_color = AccentColor::Purple;
    custom.auto_save_state = false;
    custom.default_crt_filter = true;
    custom.window_width = 1600;
    custom.window_height = 900;
    custom.window_maximized = false;
    custom.window_fullscreen = true;

    assert(SettingsStore::save(custom, cfg_path));
    assert(std::filesystem::exists(cfg_path));

    StudioSettings loaded;
    assert(SettingsStore::load(loaded, cfg_path));
    assert(loaded.max_compile_threads == 8);
    assert(loaded.opt_level == CompileOptLevel::Aggressive);
    assert(loaded.export_directory == custom.export_directory);
    assert(loaded.dark_mode == false);
    assert(loaded.accent_color == AccentColor::Purple);
    assert(loaded.auto_save_state == false);
    assert(loaded.default_crt_filter == true);
    assert(loaded.window_width == 1600);
    assert(loaded.window_height == 900);
    assert(loaded.window_maximized == false);
    assert(loaded.window_fullscreen == true);

    std::filesystem::remove_all(temp_dir);
    std::cout << "  Studio settings test passed!\n";
}

void test_studio_window_settings() {
    std::cout << "[Test] Studio window mode restored from settings.toml...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_window_settings";
    std::filesystem::remove_all(temp_dir);
    std::filesystem::create_directories(temp_dir);
    const auto cfg_path = temp_dir / "settings.toml";

    // An absent settings.toml must still yield the maximized, non-fullscreen
    // default: before Spec 008 task 1.3 StudioApp::init() called
    // SDL_SetWindowFullscreen(window_, true) unconditionally, so Studio always
    // grabbed the whole screen whatever the user had chosen last time.
    StudioSettings fresh;
    assert(SettingsStore::load(fresh, cfg_path));
    assert(fresh.window_maximized == true);
    assert(fresh.window_fullscreen == false);
    assert(fresh.window_width == 0 && fresh.window_height == 0);

    // A windowed geometry survives a save/load round trip, including the
    // [window] table landing in the file as TOML (not as a stray key).
    StudioSettings windowed = SettingsStore::defaults();
    windowed.window_width = 1280;
    windowed.window_height = 720;
    windowed.window_maximized = false;
    windowed.window_fullscreen = false;
    assert(SettingsStore::save(windowed, cfg_path));

    std::ifstream in(cfg_path, std::ios::binary);
    assert(in.is_open());
    std::stringstream buf;
    buf << in.rdbuf();
    const std::string text = buf.str();
    assert(text.find("[window]") != std::string::npos);
    assert(text.find("width") != std::string::npos);
    assert(text.find("fullscreen") != std::string::npos);

    StudioSettings restored;
    assert(SettingsStore::load(restored, cfg_path));
    assert(restored.window_width == 1280);
    assert(restored.window_height == 720);
    assert(restored.window_maximized == false);
    assert(restored.window_fullscreen == false);

    // A hostile or corrupt size is clamped instead of reaching SDL_CreateWindow.
    {
        std::ofstream out(cfg_path, std::ios::binary | std::ios::trunc);
        assert(out.is_open());
        out << "[window]\nwidth = 99999999\nheight = -4096\nmaximized = false\n"
            << "fullscreen = false\n";
    }
    StudioSettings clamped;
    assert(SettingsStore::load(clamped, cfg_path));
    assert(clamped.window_width == 16384);
    assert(clamped.window_height == 0);

    std::filesystem::remove_all(temp_dir);
    std::cout << "  Studio window settings test passed!\n";
}

void test_detect_rom_sms_and_gg() {
    std::cout << "[Test] detect_rom Sega Master System & Game Gear...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_detect_sms";
    std::filesystem::create_directories(temp_dir);

    // Synthetic 32 KiB SMS ROM with "TMR SEGA" header (Export region = 4)
    {
        std::vector<uint8_t> sms(32768, 0x00U);
        std::memcpy(sms.data() + 0x7FF0, "TMR SEGA", 8);
        sms[0x7FFF] = 0x4CU;  // Region 4 = SMS Export
        const auto sms_path = temp_dir / "Sonic_Test.sms";
        std::ofstream out(sms_path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(sms.data()),
                  static_cast<std::streamsize>(sms.size()));
        out.close();

        const RomInfo info = detect_rom(sms_path);
        assert(info.is_valid());
        assert(info.platform == RomPlatform::MasterSystem);
        assert(info.rom_size_kb == 32U);
        assert(!info.sha1.empty());
    }

    // Synthetic 32 KiB Game Gear ROM (Region 6 = GG Export)
    {
        std::vector<uint8_t> gg(32768, 0x00U);
        std::memcpy(gg.data() + 0x7FF0, "TMR SEGA", 8);
        gg[0x7FFF] = 0x6CU;  // Region 6 = GG Export
        const auto gg_path = temp_dir / "Shinobi_Test.gg";
        std::ofstream out(gg_path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(gg.data()),
                  static_cast<std::streamsize>(gg.size()));
        out.close();

        const RomInfo info = detect_rom(gg_path);
        assert(info.is_valid());
        assert(info.platform == RomPlatform::GameGear);
        assert(info.rom_size_kb == 32U);
    }

    std::filesystem::remove_all(temp_dir);
    std::cout << "  SMS & Game Gear ROM detection passed!\n";
}

void test_pipeline_compile_sms() {
    std::cout << "[Test] pipeline compile_c_to_binary SMS/GG...\n";
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile_sms";
    std::filesystem::remove_all(temp_dir);
    std::filesystem::create_directories(temp_dir);

    RomInfo sms_info;
    sms_info.platform = RomPlatform::MasterSystem;
    sms_info.clean_name = "Sonic SMS Test";
    sms_info.file_path = "roms/sms/sonic.sms";
    sms_info.sha1 = "1234567890abcdef1234567890abcdef12345678";
    sms_info.rom_size_kb = 128;

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    {
        std::ofstream h(gen_dir / "recomp_functions.h");
        h << "#pragma once\n"
          << "#include <stddef.h>\n"
          << "#include \"sms/cpu_state.h\"\n"
          << "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
          << "void func_00_0000(SmsCpuState* cpu);\n"
          << "extern const SmsRecompFuncEntry kRecompDispatchTable[];\n"
          << "extern const size_t kRecompDispatchTableCount;\n"
          << "#ifdef __cplusplus\n}\n#endif\n";
    }
    {
        std::ofstream c(gen_dir / "recomp_all.c");
        c << "#include \"recomp_functions.h\"\n"
          << "void func_00_0000(SmsCpuState* cpu) { cpu->a = 0x42U; cpu->cycles += 7U; }\n"
          << "const SmsRecompFuncEntry kRecompDispatchTable[] = {\n"
          << "    { 0x0000U, 0x00U, func_00_0000 }\n"
          << "};\n"
          << "const size_t kRecompDispatchTableCount = 1U;\n";
    }

    Pipeline pipeline;
    const auto toml_path = temp_dir / "game_sms.toml";
    assert(pipeline.generate_initial_toml(sms_info, toml_path));
    assert(std::filesystem::exists(toml_path));

    const auto out_bin = temp_dir / "game_sms_bin";
    bool compiled = pipeline.compile_c_to_binary(sms_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "SMS Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));

    PackageOptions opts;
    opts.source_binary = out_bin;
    opts.generated_dir = gen_dir;
    opts.rom_info = sms_info;
    opts.output_directory = temp_dir / "exported";
    opts.include_launcher_script = true;
    opts.include_desktop_entry = true;
    opts.bundle_standalone_cmake = true;

    PackageResult res = Packager::create_portable_package(opts);
    assert(res.success);
    assert(std::filesystem::exists(res.package_path / "CMakeLists.txt"));
    assert(std::filesystem::exists(res.package_path / "include" / "sms" / "bus.h"));
    std::cout << "  SMS native compilation & portable package passed!\n";

    std::filesystem::remove_all(temp_dir);
}

void test_detect_rom_pce() {
    std::cout << "[Test] detect_rom PC Engine / TG-16...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_detect_pce";
    std::filesystem::remove_all(temp_dir);
    std::filesystem::create_directories(temp_dir);

    const auto pce_path = temp_dir / "Bonks_Adventure_Test.pce";
    std::vector<uint8_t> pce_rom(512 + 32768, 0xEAU);  // With 512-byte copier header
    pce_rom[512 + 0x1FFE] = 0x00U;
    pce_rom[512 + 0x1FFF] = 0xE0U;
    {
        std::ofstream f(pce_path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(pce_rom.data()),
                static_cast<std::streamsize>(pce_rom.size()));
    }
    const RomInfo info = detect_rom(pce_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::PCEngine);
    assert(info.smc_header);
    assert(info.rom_size_kb == 32U);
    assert(info.sha1.size() == 40U);

    std::filesystem::remove_all(temp_dir);
    std::cout << "  PC Engine ROM detection passed!\n";
}

void test_pipeline_compile_pce() {
    std::cout << "[Test] pipeline compile_c_to_binary PCE...\n";
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile_pce";
    std::filesystem::remove_all(temp_dir);
    std::filesystem::create_directories(temp_dir);

    RomInfo pce_info;
    pce_info.platform = RomPlatform::PCEngine;
    pce_info.clean_name = "Bonk PCE Test";
    pce_info.file_path = "roms/pce/bonk.pce";
    pce_info.sha1 = "abcdef1234567890abcdef1234567890abcdef12";
    pce_info.rom_size_kb = 256;

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    {
        std::ofstream h(gen_dir / "recomp_functions.h");
        h << "#pragma once\n"
          << "#include <stddef.h>\n"
          << "#include \"pce/cpu_state.h\"\n"
          << "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
          << "void func_00_E000(PceCpuState* cpu);\n"
          << "extern const PceRecompFuncEntry kRecompDispatchTable[];\n"
          << "extern const size_t kRecompDispatchTableCount;\n"
          << "#ifdef __cplusplus\n}\n#endif\n";
    }
    {
        std::ofstream c(gen_dir / "recomp_all.c");
        c << "#include \"recomp_functions.h\"\n"
          << "void func_00_E000(PceCpuState* cpu) { cpu->a = 0x42U; pce_add_cycles(cpu, 2U); }\n"
          << "const PceRecompFuncEntry kRecompDispatchTable[] = {\n"
          << "    { 0xE000U, 0x00U, func_00_E000 }\n"
          << "};\n"
          << "const size_t kRecompDispatchTableCount = 1U;\n";
    }

    Pipeline pipeline;
    const auto toml_path = temp_dir / "game_pce.toml";
    assert(pipeline.generate_initial_toml(pce_info, toml_path));
    assert(std::filesystem::exists(toml_path));

    const auto out_bin = temp_dir / "game_pce_bin";
    const bool compiled = pipeline.compile_c_to_binary(pce_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "PCE Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));

    PackageOptions opts;
    opts.source_binary = out_bin;
    opts.generated_dir = gen_dir;
    opts.rom_info = pce_info;
    opts.output_directory = temp_dir / "exported";
    opts.include_launcher_script = true;
    opts.include_desktop_entry = true;
    opts.bundle_standalone_cmake = true;

    const PackageResult res = Packager::create_portable_package(opts);
    assert(res.success);
    assert(std::filesystem::exists(res.package_path / "CMakeLists.txt"));
    assert(std::filesystem::exists(res.package_path / "include" / "pce" / "bus.h"));
    std::cout << "  PCE native compilation & portable package passed!\n";

    std::filesystem::remove_all(temp_dir);
}

void test_detect_rom_genesis() {
    std::cout << "[Test] detect_rom Sega Genesis / Mega Drive...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_test_detect_md";
    std::filesystem::remove_all(temp_dir);
    std::filesystem::create_directories(temp_dir);

    const auto md_path = temp_dir / "Sonic_Test.md";
    std::vector<uint8_t> rom(65536, 0);
    std::memcpy(&rom[0x100], "SEGA GENESIS    ", 16);
    std::memcpy(&rom[0x150], "SONIC TEST", 10);
    {
        std::ofstream f(md_path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(rom.data()),
                static_cast<std::streamsize>(rom.size()));
    }
    const RomInfo info = detect_rom(md_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::Genesis);
    assert(info.rom_size_kb == 64U);
    assert(info.internal_title == "SONIC TEST");
    assert(info.sha1.size() == 40U);

    std::filesystem::remove_all(temp_dir);
    std::cout << "  Genesis ROM detection passed!\n";
}

void test_pipeline_compile_genesis() {
    std::cout << "[Test] pipeline compile_c_to_binary Genesis...\n";
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_test_pipeline_compile_md";
    std::filesystem::remove_all(temp_dir);
    std::filesystem::create_directories(temp_dir);

    RomInfo md_info;
    md_info.platform = RomPlatform::Genesis;
    md_info.clean_name = "Sonic MD Test";
    md_info.file_path = "roms/md/sonic.md";
    md_info.sha1 = "1234567890abcdef1234567890abcdef12345678";
    md_info.rom_size_kb = 512;

    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    {
        std::ofstream h(gen_dir / "recomp_decls.h");
        h << "#pragma once\n#include \"md/cpu_state.h\"\n"
          << "void func_000200(MdCpuState* cpu);\n";
    }
    {
        std::ofstream c(gen_dir / "recomp_dispatch.c");
        c << "#include \"recomp_decls.h\"\n"
          << "const char* md_recomp_default_rom_path = \"\";\n"
          << "const char* md_recomp_expected_sha1 = \"\";\n"
          << "void func_000200(MdCpuState* cpu) { cpu->d[0] = 42U; cpu->stopped = 2U; }\n"
          << "const MdRecompFuncEntry md_recomp_functions[] = { { 0x000200U, func_000200 }, { 0U, "
             "NULL } };\n"
          << "const size_t md_recomp_function_count = 1U;\n";
    }

    Pipeline pipeline;
    const auto toml_path = temp_dir / "game_md.toml";
    assert(pipeline.generate_initial_toml(md_info, toml_path));
    assert(std::filesystem::exists(toml_path));

    const auto out_bin = temp_dir / "game_md_bin";
    const bool compiled = pipeline.compile_c_to_binary(md_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "Genesis Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));

    std::filesystem::remove_all(temp_dir);
    std::cout << "  Genesis native compilation passed!\n";
}

void test_detect_rom_nds() {
    std::cout << "[Test] detect_rom Nintendo DS...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_nds_detect";
    std::filesystem::create_directories(temp_dir);
    const auto rom_path = temp_dir / "TestDS.nds";

    std::vector<uint8_t> rom(0x8000U, 0U);
    std::memcpy(&rom[0x000], "DRAGON_DS", 9);
    std::memcpy(&rom[0x00C], "DRGE", 4);
    auto wr32 = [&](size_t o, uint32_t v) {
        rom[o] = static_cast<uint8_t>(v & 0xFFU);
        rom[o + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
        rom[o + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
        rom[o + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
    };
    wr32(0x020, 0x4000U);
    wr32(0x024, 0x02000000U);
    wr32(0x028, 0x02000000U);
    wr32(0x02C, 0x100U);
    wr32(0x030, 0x5000U);
    wr32(0x034, 0x02380000U);
    wr32(0x038, 0x02380000U);
    wr32(0x03C, 0x100U);

    {
        std::ofstream f(rom_path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(rom.data()),
                static_cast<std::streamsize>(rom.size()));
    }

    const RomInfo info = detect_rom(rom_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::NintendoDS);
    assert(info.internal_title == "DRAGON_DS");
    assert(info.game_code == "DRGE");
    assert(info.rom_size_kb == 32U);

    std::filesystem::remove_all(temp_dir);
    std::cout << "  NDS ROM detection passed!\n";
}

void test_pipeline_compile_nds() {
    std::cout << "[Test] pipeline compile_c_to_binary Nintendo DS...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_nds_compile";
    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    RomInfo nds_info{};
    nds_info.platform = RomPlatform::NintendoDS;
    nds_info.clean_name = "TestNDS";
    nds_info.internal_title = "TESTNDS";
    nds_info.game_code = "TNDE";
    nds_info.file_path = temp_dir / "test.nds";
    nds_info.sha1 = "0123456789abcdef0123456789abcdef01234567";

    {
        std::ofstream h(gen_dir / "recomp_funcs.h");
        h << "#pragma once\n#include \"nds/cpu_state.h\"\n"
          << "void func_02000000_arm(NdsCpuState* cpu);\n";
        std::ofstream c(gen_dir / "recomp_dispatch.c");
        c << "#include \"recomp_funcs.h\"\n"
          << "const char* g_nds_expected_rom_sha1 = \"\";\n"
          << "const char* g_nds_default_rom_path = \"\";\n"
          << "void func_02000000_arm(NdsCpuState* cpu) { cpu->r[0] = 42U; cpu->halted = 2U; }\n"
          << "const NdsRecompFuncEntry g_nds_recomp_functions[] = { { 0x02000000U, 0U, "
             "func_02000000_arm } };\n"
          << "const size_t g_nds_recomp_function_count = 1U;\n";
    }

    Pipeline pipeline;
    const auto toml_path = temp_dir / "game_nds.toml";
    assert(pipeline.generate_initial_toml(nds_info, toml_path));
    assert(std::filesystem::exists(toml_path));

    const auto out_bin = temp_dir / "game_nds_bin";
    const bool compiled = pipeline.compile_c_to_binary(nds_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "NDS Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));

    std::filesystem::remove_all(temp_dir);
    std::cout << "  NDS native compilation passed!\n";
}

void test_detect_rom_psp() {
    std::cout << "[Test] detect_rom PlayStation Portable...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_psp_detect";
    std::filesystem::create_directories(temp_dir);
    const auto rom_path = temp_dir / "HomebrewTest.elf";

    // Build minimal valid MIPS32 ELF32 binary
    std::vector<uint8_t> elf(0x110, 0U);
    auto put16 = [&](size_t o, uint16_t v) {
        elf[o] = static_cast<uint8_t>(v & 0xFFU);
        elf[o + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    };
    auto put32 = [&](size_t o, uint32_t v) {
        elf[o] = static_cast<uint8_t>(v & 0xFFU);
        elf[o + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
        elf[o + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
        elf[o + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
    };
    elf[0] = 0x7F;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    elf[4] = 1;
    elf[5] = 1;
    elf[6] = 1;
    put16(16, 2);
    put16(18, 8);
    put32(20, 1);
    put32(24, 0x08804000U);
    put32(28, 52);
    put16(40, 52);
    put16(42, 32);
    put16(44, 1);
    put32(52 + 0, 1);
    put32(52 + 4, 0x100);
    put32(52 + 8, 0x08804000U);
    put32(52 + 12, 0x08804000U);
    put32(52 + 16, 16);
    put32(52 + 20, 16);
    put32(52 + 24, 5);

    {
        std::ofstream f(rom_path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(elf.data()),
                static_cast<std::streamsize>(elf.size()));
    }

    const RomInfo info = detect_rom(rom_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::PSP);
    assert(!info.sha1.empty());
    std::filesystem::remove_all(temp_dir);
    std::cout << "  PSP ROM detection passed!\n";
}

void test_pipeline_compile_psp() {
    std::cout << "[Test] pipeline compile_c_to_binary PlayStation Portable...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_psp_compile";
    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    RomInfo psp_info{};
    psp_info.platform = RomPlatform::PSP;
    psp_info.clean_name = "TestPSP";
    psp_info.internal_title = "TESTPSP";
    psp_info.game_code = "ULUS00001";
    psp_info.file_path = temp_dir / "test.elf";
    psp_info.sha1 = "0123456789abcdef0123456789abcdef01234567";

    {
        std::ofstream h(gen_dir / "psp_recomp.h");
        h << "#pragma once\n#include \"psp/cpu_state.h\"\n"
          << "void func_08804000(PspCpuState* cpu);\n";
        std::ofstream c(gen_dir / "psp_dispatch.c");
        c << "#include \"psp_recomp.h\"\n"
          << "const char* g_psp_expected_rom_sha1 = \"\";\n"
          << "const char* g_psp_default_rom_path = \"\";\n"
          << "void func_08804000(PspCpuState* cpu) { cpu->gpr[2] = 42U; cpu->halted = 1U; }\n"
          << "const PspRecompFuncEntry g_psp_recomp_functions[] = { { 0x08804000U, func_08804000 } "
             "};\n"
          << "const size_t g_psp_recomp_function_count = 1U;\n";
    }

    Pipeline pipeline;
    const auto toml_path = temp_dir / "game_psp.toml";
    assert(pipeline.generate_initial_toml(psp_info, toml_path));
    assert(std::filesystem::exists(toml_path));

    const auto out_bin = temp_dir / "game_psp_bin";
    const bool compiled = pipeline.compile_c_to_binary(psp_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "PSP Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));

    std::filesystem::remove_all(temp_dir);
    std::cout << "  PSP native compilation passed!\n";
}

void test_detect_rom_ps1() {
    std::cout << "[Test] detect_rom PlayStation 1...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_ps1_detect";
    std::filesystem::create_directories(temp_dir);
    const auto rom_path = temp_dir / "DemoPS1.psexe";

    std::vector<uint8_t> exe(2048U + 16U, 0U);
    std::memcpy(exe.data(), "PS-X EXE", 8);
    auto put32 = [&](size_t o, uint32_t v) {
        exe[o] = static_cast<uint8_t>(v & 0xFFU);
        exe[o + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
        exe[o + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
        exe[o + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
    };
    put32(0x10U, 0x80010000U);
    put32(0x18U, 0x80010000U);
    put32(0x1CU, 16U);

    {
        std::ofstream f(rom_path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(exe.data()),
                static_cast<std::streamsize>(exe.size()));
    }

    const RomInfo info = detect_rom(rom_path);
    assert(info.is_valid());
    assert(info.platform == RomPlatform::PS1);
    assert(!info.sha1.empty());
    std::filesystem::remove_all(temp_dir);
    std::cout << "  PS1 ROM detection passed!\n";
}

void test_pipeline_compile_ps1() {
    std::cout << "[Test] pipeline compile_c_to_binary PlayStation 1...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_ps1_compile";
    const auto gen_dir = temp_dir / "generated";
    std::filesystem::create_directories(gen_dir);

    RomInfo ps1_info{};
    ps1_info.platform = RomPlatform::PS1;
    ps1_info.clean_name = "TestPS1";
    ps1_info.internal_title = "TESTPS1";
    ps1_info.game_code = "SLUS_000.01";
    ps1_info.file_path = temp_dir / "test.psexe";
    ps1_info.sha1 = "0123456789abcdef0123456789abcdef01234567";

    {
        std::ofstream h(gen_dir / "ps1_recomp.h");
        h << "#pragma once\n#include \"ps1/cpu_state.h\"\n"
          << "void func_80010000(Ps1CpuState* cpu);\n";
        std::ofstream c(gen_dir / "ps1_dispatch.c");
        c << "#include \"ps1_recomp.h\"\n"
          << "const char* g_ps1_expected_rom_sha1 = \"\";\n"
          << "const char* g_ps1_default_rom_path = \"\";\n"
          << "void func_80010000(Ps1CpuState* cpu) { cpu->gpr[2] = 42U; cpu->halted = 1U; }\n"
          << "const Ps1RecompFuncEntry g_ps1_recomp_functions[] = { { 0x80010000U, func_80010000 } "
             "};\n"
          << "const size_t g_ps1_recomp_function_count = 1U;\n";
    }

    Pipeline pipeline;
    const auto toml_path = temp_dir / "game_ps1.toml";
    assert(pipeline.generate_initial_toml(ps1_info, toml_path));
    assert(std::filesystem::exists(toml_path));

    const auto out_bin = temp_dir / "game_ps1_bin";
    const bool compiled = pipeline.compile_c_to_binary(ps1_info, gen_dir, out_bin);
    if (!compiled) {
        std::cerr << "PS1 Compilation failed: " << pipeline.error_message() << "\n";
    }
    assert(compiled);
    assert(std::filesystem::exists(out_bin));

    std::filesystem::remove_all(temp_dir);
    std::cout << "  PS1 native compilation passed!\n";
}

void test_diagnose_and_repair_regressions() {
    std::cout
        << "[Test] diagnose_and_repair GBA FreezeOnBoot no-deadlock & GB WrongColors TOML...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_diag_regressions";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    // 1. GBA FreezeOnBoot with Learned_* entry points must NOT self-deadlock on Pipeline::mutex_
    {
        const auto gba_ws = temp_dir / "gba_ws";
        std::filesystem::create_directories(gba_ws, ec);

        RomInfo gba_rom{};
        gba_rom.platform = RomPlatform::GameBoyAdvance;
        gba_rom.clean_name = "GBA Freeze Test";
        gba_rom.file_path = gba_ws / "missing_dummy.gba";
        gba_rom.sha1 = "1111222233334444555566667777888899990000";
        gba_rom.save_type_str = "SRAM 64K";

        Pipeline pipeline;
        assert(pipeline.generate_initial_toml(gba_rom, gba_ws / "game.toml"));
        {
            std::ofstream append_ep(gba_ws / "game.toml", std::ios::app);
            append_ep << "[[entry_points]]\n"
                      << "addr = 0x08000100\n"
                      << "thumb = true\n"
                      << "name = \"Learned_08000100_thumb\"\n\n";
        }

        pipeline.set_active_rom_for_testing(gba_rom, gba_ws);
        const DiagnosticResult diag = pipeline.diagnose_and_repair(DiagnosticSymptom::FreezeOnBoot);
        assert(!diag.summary.empty());
        // Verify stats() returns by value safely while background worker may be active
        const RecompStats snap = pipeline.stats();
        (void)snap;
        pipeline.cancel();

        std::ifstream in(gba_ws / "game.toml");
        const std::string after((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
        assert(after.find("Learned_08000100_thumb") == std::string::npos);
        const dragon::GameConfig parsed = dragon::load_game_config(gba_ws / "game.toml");
        assert(parsed.platform == "gba");
    }

    // 2. GB WrongColors must insert `classic_palette = true` under [game] (accepted by
    // load_game_config)
    {
        const auto gb_ws = temp_dir / "gb_ws";
        std::filesystem::create_directories(gb_ws, ec);

        RomInfo gb_rom{};
        gb_rom.platform = RomPlatform::GameBoy;
        gb_rom.clean_name = "Tetris Palette Test";
        gb_rom.file_path = gb_ws / "missing_tetris.gb";
        gb_rom.sha1 = "aaaabbbbccccddddeeeeffff0000111122223333";
        gb_rom.mbc_type_str = "ROM ONLY";

        Pipeline pipeline;
        assert(pipeline.generate_initial_toml(gb_rom, gb_ws / "game.toml"));
        pipeline.set_active_rom_for_testing(gb_rom, gb_ws);

        const DiagnosticResult d1 = pipeline.diagnose_and_repair(DiagnosticSymptom::WrongColors);
        assert(!d1.summary.empty());
        pipeline.cancel();

        const dragon::GameConfig cfg1 = dragon::load_game_config(gb_ws / "game.toml");
        assert(cfg1.platform == "gb");
        assert(cfg1.classic_palette == true);

        // Wait for worker from first repair to settle by starting a fresh Pipeline instance for
        // toggle
        Pipeline pipeline2;
        pipeline2.set_active_rom_for_testing(gb_rom, gb_ws);
        const DiagnosticResult d2 = pipeline2.diagnose_and_repair(DiagnosticSymptom::WrongColors);
        assert(!d2.summary.empty());
        pipeline2.cancel();

        const dragon::GameConfig cfg2 = dragon::load_game_config(gb_ws / "game.toml");
        assert(cfg2.classic_palette == false);
    }

    std::filesystem::remove_all(temp_dir, ec);
    std::cout << "  diagnose_and_repair deadlock & WrongColors regression tests passed!\n";
}

void test_packager_standalone_cmake_3d_and_escaping() {
    std::cout
        << "[Test] Packager standalone CMake for NDS/PSP/PS1 & special character escaping...\n";
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "dragon_studio_packager_3d_cmake";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    const auto dummy_bin = temp_dir / "dummy.exe";
    {
        std::ofstream out(dummy_bin, std::ios::binary);
        out << "MZ dummy";
    }

    auto read_all = [](const std::filesystem::path& p) {
        std::ifstream f(p);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };

    // 1. NDS standalone CMake: must bundle common/gpu3d + escape $, ;, ", \ in title/path
    {
        RomInfo nds{};
        nds.platform = RomPlatform::NintendoDS;
        nds.clean_name = "DS $Title; \"Special\" \\ Ed";
        nds.file_path = "C:/roms/$nds;dir/\"game\".nds";
        nds.sha1 = "0123456789abcdef0123456789abcdef01234567";
        nds.file_size = 65536;

        PackageOptions opts;
        opts.source_binary = dummy_bin;
        opts.rom_info = nds;
        opts.output_directory = temp_dir / "nds_out";
        opts.target_platform = TargetPlatform::Windows;
        opts.bundle_standalone_cmake = true;

        const PackageResult res = Packager::create_portable_package(opts);
        assert(res.success);
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "gpu3d.h"));
        assert(std::filesystem::exists(res.package_path / "src" / "gpu3d" / "soft_gpu3d.cpp"));
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "process.h"));
        assert(std::filesystem::exists(res.package_path / "src" / "common" / "process.cpp"));

        // Spec 011: every runtime's frontend.cpp now includes dragon/frontend/host_input.h,
        // so a package that does not ship the shared frontend cannot build itself.
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "frontend" /
                                       "host_input.h"));
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "frontend" /
                                       "gamepad.h"));
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "frontend" /
                                       "overlay.h"));
        assert(std::filesystem::exists(res.package_path / "src" / "frontend" / "host_input.cpp"));
        assert(std::filesystem::exists(res.package_path / "src" / "frontend" / "gamepad.cpp"));
        assert(std::filesystem::exists(res.package_path / "src" / "frontend" / "overlay.cpp"));

        const std::string cmake = read_all(res.package_path / "CMakeLists.txt");
        assert(cmake.find("\"src/frontend/*.cpp\"") != std::string::npos);
        assert(cmake.find("\"src/gpu3d/*.cpp\"") != std::string::npos);
        assert(cmake.find("\\$Title") != std::string::npos);
        assert(cmake.find("\\\\;") != std::string::npos);
        assert(cmake.find("\\\\\\\"Special\\\\\\\"") != std::string::npos);

        // GameLibrary::inspect_portable_folder must round-trip the escaped title and SHA-1 cleanly
        const PortableInspection insp = GameLibrary::inspect_portable_folder(res.package_path);
        assert(insp.hinted_title == nds.clean_name);
        assert(insp.hinted_sha1 == nds.sha1);
    }

    // 2. PSP standalone CMake: must bundle common/gpu3d, common/mips, and ZLIB support
    {
        RomInfo psp{};
        psp.platform = RomPlatform::PSP;
        psp.clean_name = "PSP_Test";
        psp.file_path = "roms/psp/test.iso";
        psp.sha1 = "89abcdef0123456789abcdef0123456789abcdef";
        psp.file_size = 131072;

        PackageOptions opts;
        opts.source_binary = dummy_bin;
        opts.rom_info = psp;
        opts.output_directory = temp_dir / "psp_out";
        opts.target_platform = TargetPlatform::Windows;
        opts.bundle_standalone_cmake = true;

        const PackageResult res = Packager::create_portable_package(opts);
        assert(res.success);
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "gpu3d.h"));
        assert(std::filesystem::exists(res.package_path / "src" / "gpu3d" / "soft_gpu3d.cpp"));
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "mips.h"));
        assert(std::filesystem::exists(res.package_path / "src" / "mips" / "decoder.cpp"));

        const std::string cmake = read_all(res.package_path / "CMakeLists.txt");
        assert(cmake.find("find_package(ZLIB QUIET)") != std::string::npos);
        assert(cmake.find("DRAGON_HAVE_ZLIB=1") != std::string::npos);
        assert(cmake.find("ZLIB::ZLIB") != std::string::npos);
        assert(cmake.find("\"src/gpu3d/*.cpp\"") != std::string::npos);
        assert(cmake.find("\"src/mips/*.cpp\"") != std::string::npos);
    }

    // 3. PS1 standalone CMake: must bundle common/mips
    {
        RomInfo ps1{};
        ps1.platform = RomPlatform::PS1;
        ps1.clean_name = "PS1_Test";
        ps1.file_path = "roms/ps1/test.cue";
        ps1.sha1 = "fedcba9876543210fedcba9876543210fedcba98";
        ps1.file_size = 131072;

        PackageOptions opts;
        opts.source_binary = dummy_bin;
        opts.rom_info = ps1;
        opts.output_directory = temp_dir / "ps1_out";
        opts.target_platform = TargetPlatform::Windows;
        opts.bundle_standalone_cmake = true;

        const PackageResult res = Packager::create_portable_package(opts);
        assert(res.success);
        assert(std::filesystem::exists(res.package_path / "include" / "dragon" / "mips.h"));
        assert(std::filesystem::exists(res.package_path / "src" / "mips" / "decoder.cpp"));

        const std::string cmake = read_all(res.package_path / "CMakeLists.txt");
        assert(cmake.find("\"src/mips/*.cpp\"") != std::string::npos);
    }

    std::filesystem::remove_all(temp_dir, ec);
    std::cout << "  Packager standalone CMake 3D & escaping tests passed!\n";
}

void test_detect_rom_bounded_probe() {
    std::cout << "[Test] detect_rom bounded probe on unrecognized .iso and .bin...\n";
    const auto temp_dir = std::filesystem::temp_directory_path() / "dragon_studio_bounded_probe";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    const auto fake_iso = temp_dir / "unrecognized_data.iso";
    {
        std::vector<uint8_t> buf(128U * 1024U, 0x5AU);
        std::ofstream out(fake_iso, std::ios::binary);
        out.write(reinterpret_cast<const char*>(buf.data()),
                  static_cast<std::streamsize>(buf.size()));
    }
    assert(!detect_rom(fake_iso).is_valid());

    const auto fake_bin = temp_dir / "raw_audio_track.bin";
    {
        std::vector<uint8_t> buf(256U * 1024U, 0x77U);
        std::ofstream out(fake_bin, std::ios::binary);
        out.write(reinterpret_cast<const char*>(buf.data()),
                  static_cast<std::streamsize>(buf.size()));
    }
    assert(!detect_rom(fake_bin).is_valid());

    std::filesystem::remove_all(temp_dir, ec);
    std::cout << "  detect_rom bounded probe test passed!\n";
}

// Spec 008, task 2.1: every runtime prints the same record and Studio turns it
// into a config entry its recompiler accepts.
void test_fallback_parsing_and_learning() {
    std::cout << "[Test] FALLBACK parsing and learned entries...\n";
    struct Case {
        RomPlatform platform;
        dragon::FallbackRecord record;
        bool learnable;
    };
    const Case cases[] = {
        {RomPlatform::NES, {0x8123U, 0xC000U, 0, -1}, true},
        {RomPlatform::NES, {0x0300U, 0xC000U, 0, -1}, false},  // RAM
        {RomPlatform::SNES, {0x9000U, 0x01A1B2U, 0x01, 0x30}, true},
        {RomPlatform::SNES, {0x2000U, 0x00A1B2U, 0x7E, 0x30}, false},  // WRAM
        {RomPlatform::GameBoy, {0x4120U, 0x0150U, 1, -1}, true},
        {RomPlatform::GameBoyAdvance, {0x08000200U, 0x08000100U, -1, 1}, true},
        {RomPlatform::MasterSystem, {0x4000U, 0x0100U, 1, -1}, true},
        {RomPlatform::GameGear, {0xC100U, 0x0100U, 0xFF, -1}, false},  // RAM
        {RomPlatform::PCEngine, {0xE000U, 0xE100U, 0, -1}, true},
        {RomPlatform::Genesis, {0x00000400U, 0x00000200U, -1, -1}, true},
        {RomPlatform::NintendoDS, {0x02001000U, 0x02000800U, -1, 1}, true},
        {RomPlatform::NintendoDS, {0x01FF8000U, 0x02000800U, -1, 0}, false},  // ITCM
        {RomPlatform::PSP, {0x08804000U, 0x08804100U, -1, -1}, true},
        {RomPlatform::PSP, {0x08804002U, 0x08804100U, -1, -1}, false},  // unaligned
        {RomPlatform::PS1, {0x80010000U, 0x80010F00U, -1, -1}, true},
        {RomPlatform::PS1, {0x800000A0U, 0x80010F00U, -1, -1}, false},  // BIOS RAM
    };

    for (const Case& c : cases) {
        char line[dragon::kFallbackLineMax];
        dragon::format_fallback(line, sizeof(line), c.record);
        const auto ev = Pipeline::parse_fallback_line(line);
        assert(ev.has_value());
        assert(ev->addr == c.record.addr && ev->from_addr == c.record.from);
        assert(ev->bank == (c.record.bank < 0 ? 0 : c.record.bank));
        assert(ev->mode == (c.record.mode < 0 ? 0 : c.record.mode));

        RomInfo rom;
        rom.platform = c.platform;
        if (Pipeline::is_learnable_fallback(rom, *ev) != c.learnable) {
            std::cerr << "platform " << static_cast<int>(c.platform) << " addr " << ev->addr
                      << "\n";
            assert(false);
        }
        if (!c.learnable) {
            continue;
        }

        const std::string toml =
            std::string(
                "[game]\nname = \"t\"\nplatform = \"nes\"\nrom = \"t.bin\"\nsha1 = \"0\"\n\n") +
            Pipeline::format_learned_entry(c.platform, *ev);
        const auto cfg = dragon::parse_game_config_str(toml);
        assert(cfg.entry_points.size() == 1U);
        assert(cfg.entry_points[0].addr == ev->addr);
        if (c.platform == RomPlatform::GameBoyAdvance || c.platform == RomPlatform::NintendoDS) {
            assert(cfg.entry_points[0].has_thumb);
            assert(cfg.entry_points[0].thumb == (ev->mode != 0U));
        }
    }
    assert(!Pipeline::parse_fallback_line("[INFO] nothing to learn").has_value());
    std::cout << "  OK\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 0 && argv && argv[0]) {
        std::error_code argv_ec;
        const auto exe_p = std::filesystem::weakly_canonical(argv[0], argv_ec);
        if (!argv_ec && exe_p.has_parent_path() && exe_p.parent_path().has_parent_path()) {
            g_test_build_root = exe_p.parent_path().parent_path();
        }
    }
    const auto isolated_dir =
        std::filesystem::temp_directory_path() / "dragon_studio_unit_isolated_env";
    std::error_code ec;
    std::filesystem::remove_all(isolated_dir, ec);
    std::filesystem::create_directories(isolated_dir, ec);
#if defined(_WIN32)
    _putenv_s("DRAGON_USER_KNOWLEDGE_DIR", (isolated_dir / "knowledge").string().c_str());
    _putenv_s("DRAGON_STUDIO_DATA_DIR", (isolated_dir / "data").string().c_str());
#else
    setenv("DRAGON_USER_KNOWLEDGE_DIR", (isolated_dir / "knowledge").string().c_str(), 1);
    setenv("DRAGON_STUDIO_DATA_DIR", (isolated_dir / "data").string().c_str(), 1);
#endif

    test_platform_registry_covers_every_platform();
    test_platform_registry_console_tabs();
    test_platform_registry_toolchain_fields();
    test_platform_registry_matches_library_and_rominfo();
    test_platform_controls_every_console();
    test_platform_interpreter_only_support();
    test_fallback_parsing_and_learning();
    test_portable_binary_rejects_roms();
    test_detect_rom_nes();
    test_detect_rom_snes();
    test_detect_rom_gb_and_gbc();
    test_detect_rom_gba();
    test_detect_rom_sms_and_gg();
    test_detect_rom_pce();
    test_detect_rom_genesis();
    test_detect_rom_nds();
    test_detect_rom_psp();
    test_detect_rom_ps1();
    test_detect_rom_invalid();
    test_detect_rom_bounded_probe();
    test_packager();
    test_packager_windows();
    test_packager_standalone_cmake_3d_and_escaping();
    test_pipeline_toml_generation();
    test_pipeline_compile_settings();
    test_studio_settings();
    test_studio_window_settings();
    test_incremental_generated_sources();
    test_pipeline_compile_nes();
    test_pipeline_compile_snes();
    test_pipeline_compile_gb();
    test_pipeline_compile_gba();
    test_pipeline_compile_sms();
    test_pipeline_compile_pce();
    test_pipeline_compile_genesis();
    test_pipeline_compile_nds();
    test_pipeline_compile_psp();
    test_pipeline_compile_ps1();
    test_diagnose_and_repair();
    test_diagnose_and_repair_regressions();

    std::filesystem::remove_all(isolated_dir, ec);
    std::cout << "All studio unit tests passed!\n";
    return 0;
}
