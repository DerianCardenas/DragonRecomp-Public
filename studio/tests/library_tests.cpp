// GameLibrary tests: no ROM required (synthetic RomInfo / files), per AGENTS.md.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>

#include "dragon/sha1.h"
#include "studio/cover_manager.h"
#include "studio/library.h"
#include "studio/packager.h"

using namespace dragon::studio;

namespace {

void set_env_var(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value && value[0] != '\0') {
        setenv(name, value, 1);
    } else {
        unsetenv(name);
    }
#endif
}

constexpr const char* kShaAUpper = "AAAA000000000000000000000000000000000001";
constexpr const char* kShaALower = "aaaa000000000000000000000000000000000001";
constexpr const char* kShaB1 = "b100000000000000000000000000000000000001";
constexpr const char* kShaB2 = "b200000000000000000000000000000000000002";
constexpr const char* kShaC1 = "c100000000000000000000000000000000000001";
constexpr const char* kShaC2 = "c200000000000000000000000000000000000002";
constexpr const char* kShaC3 = "c300000000000000000000000000000000000003";
constexpr const char* kShaCover1 = "1234000000000000000000000000000000001234";
constexpr const char* kShaCover2 = "5678000000000000000000000000000000005678";

RomInfo make_rom(const std::string& sha1, const std::string& name, RomPlatform p,
                 const std::filesystem::path& path = "x.nes") {
    RomInfo r;
    r.platform = p;
    r.sha1 = sha1;
    r.clean_name = name;
    r.file_path = path;
    return r;
}

std::filesystem::path fresh_dir(const char* name) {
    const auto d = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(d);
    std::filesystem::create_directories(d);
    return d;
}

void test_add_find_remove() {
    std::cout << "[Test] library add/find/remove...\n";
    GameLibrary lib(fresh_dir("dragon_lib_t1") / "library.toml");
    assert(lib.add_rom(make_rom(kShaAUpper, "Tetris", RomPlatform::GameBoy)) != nullptr);
    assert(lib.entries().size() == 1);
    assert(lib.find(kShaALower) != nullptr);  // SHA-1 lookup is case-insensitive
    // Re-adding the same SHA-1 must not duplicate it.
    lib.add_rom(make_rom(kShaALower, "Other name", RomPlatform::GameBoy));
    assert(lib.entries().size() == 1);
    assert(lib.find(kShaALower)->title == "Tetris");
    assert(lib.add_rom(RomInfo{}) == nullptr);  // invalid ROM is rejected
    assert(lib.remove(kShaAUpper));
    assert(!lib.remove(kShaALower));
    assert(lib.entries().empty());
}

void test_roundtrip() {
    std::cout << "[Test] library save/load round-trip...\n";
    const auto file = fresh_dir("dragon_lib_t2") / "sub" / "library.toml";
    {
        GameLibrary lib(file);
        auto* e = lib.add_rom(make_rom(kShaB1, "Zelda \"ALttP\"", RomPlatform::SNES, "z.sfc"));
        assert(e);
        e->settings.crt_filter = true;
        e->settings.scale = "smooth";
        e->settings.volume = 40;
        lib.set_mode(kShaB1, GameMode::Interpreter);
        lib.set_cover(kShaB1, "covers/b1.png");
        lib.touch_played(kShaB1, 120, 1000);
        lib.add_rom(make_rom(kShaB2, "Metroid", RomPlatform::GameBoyAdvance, "m.gba"));
        assert(lib.save());
    }
    GameLibrary lib(file);
    assert(lib.load());
    assert(lib.entries().size() == 2);
    const auto* z = lib.find(kShaB1);
    assert(z);
    assert(z->title == "Zelda \"ALttP\"");
    assert(z->platform == "snes");
    assert(z->mode == GameMode::Interpreter);
    assert(z->playtime_s == 120 && z->last_played == 1000);
    assert(z->settings.crt_filter && !z->settings.fullscreen);
    assert(z->settings.scale == "smooth" && z->settings.volume == 40);
    assert(z->cover_path == std::filesystem::path("covers/b1.png"));
    assert(!std::filesystem::exists(file.string() + ".tmp"));
}

void test_missing_and_corrupt() {
    std::cout << "[Test] library missing/corrupt file...\n";
    const auto dir = fresh_dir("dragon_lib_t3");
    GameLibrary missing(dir / "nope.toml");
    assert(missing.load() && missing.entries().empty());

    const auto bad = dir / "bad.toml";
    std::ofstream(bad) << "this is [[ not toml";
    GameLibrary corrupt(bad);
    assert(!corrupt.load() && corrupt.entries().empty());
}

void test_shelves_and_last_played() {
    std::cout << "[Test] library shelves/last_played...\n";
    GameLibrary lib(fresh_dir("dragon_lib_t4") / "library.toml");
    lib.add_rom(make_rom(kShaC1, "zebra", RomPlatform::NES));
    lib.add_rom(make_rom(kShaC2, "Apple", RomPlatform::NES));
    lib.add_rom(make_rom(kShaC3, "Tetris", RomPlatform::GameBoy));
    const auto nes = lib.shelf("nes");
    assert(nes.size() == 2 && nes[0]->title == "Apple" && nes[1]->title == "zebra");
    assert(lib.shelf("gb").size() == 1 && lib.shelf("gba").empty());
    assert(lib.last_played() == nullptr);
    lib.touch_played(kShaC1, 10, 500);
    lib.touch_played(kShaC3, 10, 900);
    lib.touch_played(kShaC3, -5, 950);  // negative durations never reduce playtime
    assert(lib.last_played()->sha1 == kShaC3);
    assert(lib.find(kShaC3)->playtime_s == 10);
}

void test_relocate_by_sha1() {
    std::cout << "[Test] library relocate ROM by SHA-1...\n";
    const auto dir = fresh_dir("dragon_lib_t5");
    const auto moved = dir / "newhome" / "game.sms";
    std::filesystem::create_directories(moved.parent_path());
    const std::string content = "synthetic sms rom bytes";
    std::ofstream(moved, std::ios::binary) << content;
    const std::string sha = dragon::sha1_hex(
        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(content.data()), content.size()));

    GameLibrary lib(dir / "library.toml");
    lib.add_rom(make_rom(sha, "Moved SMS", RomPlatform::MasterSystem, dir / "oldhome" / "game.sms"));
    assert(lib.relocate_rom(sha, dir));
    assert(lib.find(sha)->rom_path == moved);
    assert(!lib.relocate_rom("ffffffffffffffffffffffffffffffffffffffff", dir));  // unknown game
}

void test_cover_manager() {
    std::cout << "[Test] cover manager helper functions & candidate lookup...\n";
    assert(CoverManager::is_image_file("cover.png"));
    assert(CoverManager::is_image_file("COVER.PNG"));
    assert(CoverManager::is_image_file("art.jpg"));
    assert(CoverManager::is_image_file("photo.jpeg"));
    assert(CoverManager::is_image_file("game.bmp"));
    assert(CoverManager::is_image_file("box.webp"));
    assert(!CoverManager::is_image_file("game.nes"));
    assert(!CoverManager::is_image_file("rom.gba"));
    assert(!CoverManager::is_image_file("doc.txt"));
    assert(!CoverManager::is_image_file(""));

    assert(CoverManager::is_valid_sha1(kShaCover1));
    assert(CoverManager::is_valid_sha1(kShaAUpper));
    assert(!CoverManager::is_valid_sha1("1234"));
    assert(!CoverManager::is_valid_sha1("../../evil_escape_0000000000000000000000"));
    assert(!CoverManager::is_valid_sha1("0123456789abcdef0123456789abcdef0123456g"));

    assert(CoverManager::get_system_name("nes") == "Nintendo - Nintendo Entertainment System");
    assert(CoverManager::get_system_name("snes") ==
           "Nintendo - Super Nintendo Entertainment System");
    assert(CoverManager::get_system_name("gb") == "Nintendo - Game Boy");
    assert(CoverManager::get_system_name("gbc") == "Nintendo - Game Boy Color");
    assert(CoverManager::get_system_name("gba") == "Nintendo - Game Boy Advance");
    assert(CoverManager::get_system_name("unknown").empty());

    GameEntry tetris;
    tetris.platform = "gb";
    tetris.title = "Tetris";
    tetris.rom_path = "roms/gb/tetris.gb";
    auto tetris_cands = CoverManager::get_candidate_names(tetris);
    assert(!tetris_cands.empty());
    bool found_tetris_rev = false;
    for (const auto& c : tetris_cands) {
        if (c.find("Tetris (World) (Rev A)") != std::string::npos) {
            found_tetris_rev = true;
            break;
        }
    }
    assert(found_tetris_rev);

    GameEntry poke;
    poke.platform = "gba";
    poke.title = "Pokemon - FireRed Version";
    auto poke_cands = CoverManager::get_candidate_names(poke);
    assert(!poke_cands.empty());

    // Manual cover assignment validation
    const auto dir = fresh_dir("dragon_cover_t1");
    const auto dummy_img = dir / "test_cover.png";
    std::ofstream(dummy_img) << "dummy png content";

    CoverManager mgr;
    assert(!mgr.is_downloading(kShaCover1));
    auto assigned = mgr.assign_manual_cover(kShaCover1, dummy_img);
    assert(!assigned.empty());
    assert(std::filesystem::exists(assigned));
    mgr.invalidate(kShaCover1);
    mgr.pump_main_thread();

    // Invalid non-image file assignment must fail
    const auto dummy_rom = dir / "test.nes";
    std::ofstream(dummy_rom) << "dummy nes content";
    assert(mgr.assign_manual_cover(kShaCover2, dummy_rom).empty());
    mgr.shutdown();
}

void test_security_path_traversal() {
    std::cout << "[Test] path traversal rejection in CoverManager and GameLibrary...\n";
    const auto root = fresh_dir("dragon_lib_sec_t1");
    const auto dummy_img = root / "valid.png";
    std::ofstream(dummy_img) << "dummy image";

    // 1. CoverManager rejects traversal / malformed SHA-1
    CoverManager mgr;
    assert(mgr.assign_manual_cover("../evil", dummy_img).empty());
    assert(mgr.assign_manual_cover("..\\evil", dummy_img).empty());
    assert(mgr.assign_manual_cover("../../0123456789abcdef0123456789abcdef01", dummy_img).empty());
    assert(!std::filesystem::exists(CoverManager::covers_dir().parent_path() / "evil.png"));

    GameEntry bad_entry;
    bad_entry.sha1 = "../evil";
    bad_entry.platform = "nes";
    bad_entry.title = "Evil";
    assert(!mgr.download_cover_async(bad_entry));
    mgr.shutdown();

    // 2. GameLibrary rejects non-hex SHA-1 in add_rom() and load(), and sanitizes add_manual_portable()
    GameLibrary lib(root / "library.toml");
    assert(lib.add_rom(make_rom("../evil", "Bad", RomPlatform::NES)) == nullptr);
    assert(lib.add_rom(make_rom("short_hex", "Bad", RomPlatform::NES)) == nullptr);

    auto* manual = lib.add_manual_portable("Safe Manual", "nes", root / "pkg", {}, {}, {},
                                           "../../traversal_hint");
    assert(manual != nullptr);
    assert(CoverManager::is_valid_sha1(manual->sha1));

    const auto poisoned_toml = root / "poisoned.toml";
    std::ofstream(poisoned_toml)
        << "[[game]]\nsha1 = \"../../outside\"\ntitle = \"Poison\"\nplatform = \"nes\"\n"
        << "[[game]]\nsha1 = \"" << kShaC1 << "\"\ntitle = \"Clean\"\nplatform = \"nes\"\n";
    GameLibrary poisoned_lib(poisoned_toml);
    assert(poisoned_lib.load());
    assert(poisoned_lib.entries().size() == 1U);
    assert(poisoned_lib.entries()[0].sha1 == kShaC1);

    // 3. scan_dir_for_executables (via inspect_portable_folder) rejects ../ escapes in run.sh & run.bat
    const auto pkg_dir = root / "nested" / "portable_pkg";
    std::filesystem::create_directories(pkg_dir);

    const auto outside_elf = root / "nested" / "outside_evil";
    {
        std::ofstream out(outside_elf, std::ios::binary);
        out << "#!/bin/sh\necho pwn\n";
    }
    const auto outside_exe = root / "nested" / "outside_evil.exe";
    {
        std::ofstream out(outside_exe, std::ios::binary);
        out << "MZ evil\n";
    }

    {
        std::ofstream sh(pkg_dir / "run.sh");
        sh << "#!/usr/bin/env bash\n"
           << "exec \"$SCRIPT_DIR/../outside_evil\" \"$@\"\n";
        std::ofstream bat(pkg_dir / "run.bat", std::ios::binary);
        bat << "@echo off\r\n"
            << "start \"\" \"%SCRIPT_DIR%..\\outside_evil.exe\" %*\r\n";
    }

    const PortableInspection insp = GameLibrary::inspect_portable_folder(pkg_dir);
    assert(insp.executable_linux.empty());
    assert(insp.executable_windows.empty());
}

void test_portable_and_import() {
    std::cout << "[Test] library portable entries, host executable resolution & import...\n";
    const auto dir = fresh_dir("dragon_lib_portable_t1");

    const auto dummy_lin_bin = dir / "dummy_game";
    {
        std::ofstream out(dummy_lin_bin, std::ios::binary);
        out << "#!/bin/sh\necho ok\n";
    }
    const auto dummy_win_bin = dir / "dummy_game.exe";
    {
        std::ofstream out(dummy_win_bin, std::ios::binary);
        out << "MZ dummy pe\n";
    }

    RomInfo rom;
    rom.clean_name = "Contra Test";
    rom.platform = RomPlatform::NES;
    rom.sha1 = "0123456789abcdef0123456789abcdef01234567";
    rom.file_size = 32768;

    PackageOptions opts;
    opts.source_binary = dummy_lin_bin;
    opts.rom_info = rom;
    opts.output_directory = dir / "exported";
    opts.target_platform = TargetPlatform::All;
    opts.include_launcher_script = true;
    opts.include_desktop_entry = true;
    opts.bundle_sdl_library = false;
    opts.bundle_standalone_cmake = true;

    PackageResult pkg_res = Packager::create_portable_package(opts);
    assert(pkg_res.success);
    assert(!pkg_res.linux_executable_path.empty());
    assert(!pkg_res.windows_executable_path.empty());

    // 1. Add portable and verify round-trip + host executable resolution
    const auto lib_file = dir / "library.toml";
    {
        GameLibrary lib(lib_file);
        auto* e = lib.add_portable(rom, pkg_res.package_path, pkg_res.linux_executable_path,
                                   pkg_res.windows_executable_path, GameMode::Native);
        assert(e != nullptr);
        assert(e->is_portable());
        const auto host_exec = GameLibrary::resolve_host_executable(*e);
        assert(!host_exec.empty());
        assert(std::filesystem::exists(host_exec));
        assert(lib.save());
    }
    {
        GameLibrary lib(lib_file);
        assert(lib.load());
        const auto* e = lib.find(rom.sha1);
        assert(e != nullptr);
        assert(e->is_portable());
        assert(e->package_dir == pkg_res.package_path);
        assert(e->executable_linux == pkg_res.linux_executable_path);
        assert(e->executable_windows == pkg_res.windows_executable_path);
    }

    // The "ready" status is cached: it only changes when the library refreshes it.
    {
        GameLibrary lib(lib_file);
        assert(lib.load());
        auto* e = lib.find(rom.sha1);
        assert(e != nullptr && e->is_ready());
        const auto binary = e->host_executable;
        const auto aside = std::filesystem::path(binary.string() + ".aside");
        std::filesystem::rename(binary, aside);
        const auto package = e->package_dir;
        e->package_dir.clear();  // no folder to fall back to
        assert(e->is_ready());
        lib.refresh_status();
        assert(!e->is_ready());
        std::filesystem::rename(aside, binary);
        e->package_dir = package;
        lib.refresh_status(rom.sha1);
        assert(e->is_ready());
    }

    // 2. Inspect portable folder WITHOUT ROM in roms/ -> has_valid_rom() must be false
    {
#if defined(_WIN32)
        const auto& host_pkg_path = pkg_res.windows_package_path;
#else
        const auto& host_pkg_path = pkg_res.linux_package_path;
#endif
        const auto insp = GameLibrary::inspect_portable_folder(host_pkg_path);
        assert(insp.has_executable());
        assert(!insp.has_valid_rom());
        assert(insp.hinted_sha1 == rom.sha1);
        assert(insp.hinted_title == "Contra Test");

        // Manual import fallback registration
        GameLibrary manual_lib(dir / "manual_lib.toml");
        auto* me = manual_lib.add_manual_portable("Contra Manual", "nes", insp.package_dir,
                                                  insp.executable_linux, insp.executable_windows,
                                                  {}, insp.hinted_sha1);
        assert(me != nullptr);
        assert(me->is_portable());
        assert(me->title == "Contra Manual");
        assert(me->platform == "nes");
        assert(me->sha1 == rom.sha1);
        assert(!GameLibrary::resolve_host_executable(*me).empty());
    }

    // 3. Place a valid synthetic iNES ROM inside `roms/` and verify automatic import inspection
    {
        std::vector<uint8_t> ines(16 + 16384, 0);
        ines[0] = 'N';
        ines[1] = 'E';
        ines[2] = 'S';
        ines[3] = 0x1A;
        ines[4] = 1;  // 16 KB PRG
#if defined(_WIN32)
        const auto& host_pkg_path = pkg_res.windows_package_path;
#else
        const auto& host_pkg_path = pkg_res.linux_package_path;
#endif
        const auto rom_in_pkg = host_pkg_path / "roms" / "contra.nes";
        std::ofstream out(rom_in_pkg, std::ios::binary);
        out.write(reinterpret_cast<const char*>(ines.data()),
                  static_cast<std::streamsize>(ines.size()));
        out.close();

        // Update CMakeLists.txt, LEEME.txt, and README.txt with the actual SHA-1 of the synthetic
        // ROM so hinted_sha1 matches
        const std::string actual_sha = dragon::sha1_hex(std::span<const uint8_t>(ines));
        std::filesystem::remove(host_pkg_path / "CMakeLists.txt");
        std::ofstream(host_pkg_path / "roms" / "LEEME.txt")
            << "Este paquete NO incluye el ROM de \"Contra Test\".\n"
            << "  " << actual_sha << "\n";
        std::ofstream(host_pkg_path / "README.txt")
            << "  Contra Test \xE2\x80\x94 Recompilacion Nativa\n"
            << "Plataforma original: NES\n"
            << "Hash SHA-1:         " << actual_sha << "\n";

        const auto insp = GameLibrary::inspect_portable_folder(host_pkg_path);
        assert(insp.has_executable());
        assert(insp.has_valid_rom());
        assert(insp.rom_info.sha1 == actual_sha);
        assert(insp.found_rom_path == rom_in_pkg);
    }
}

}  // namespace

int main() {
    const auto isolated_data = fresh_dir("dragon_lib_isolated_appdata");
    set_env_var("DRAGON_STUDIO_DATA_DIR", isolated_data.string().c_str());

    test_add_find_remove();
    test_roundtrip();
    test_missing_and_corrupt();
    test_shelves_and_last_played();
    test_relocate_by_sha1();
    test_cover_manager();
    test_security_path_traversal();
    test_portable_and_import();

    set_env_var("DRAGON_STUDIO_DATA_DIR", "");
    std::error_code ec;
    std::filesystem::remove_all(isolated_data, ec);
    std::cout << "All library tests passed.\n";
    return 0;
}
