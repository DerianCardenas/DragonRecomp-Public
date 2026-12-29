#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// windows.h debe ir primero: shellapi.h usa EXTERN_C, que define winnt.h.
#include <windows.h>

#include <shellapi.h>
#endif

#include <toml.hpp>
#include "dragon/config.h"
#include "dragon/disc_file.h"
#include "dragon/dispatch_table.h"
#include "dragon/fallback.h"
#include "dragon/file_io.h"
#include "dragon/host_options.h"
#include "dragon/input.h"
#include "dragon/input_overlay.h"
#include "dragon/log.h"
#include "dragon/process.h"
#include "dragon/report_writer.h"
#include "dragon/rom_locator.h"
#include "dragon/save_state.h"
#include "dragon/sha1.h"
#include "dragon/verify.h"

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

void test_sha1() {
    // FIPS 180-4 test vectors.
    const std::vector<uint8_t> empty;
    assert(dragon::sha1_hex(empty) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");

    const char* abc_str = "abc";
    const std::vector<uint8_t> abc(reinterpret_cast<const uint8_t*>(abc_str),
                                   reinterpret_cast<const uint8_t*>(abc_str) + 3);
    assert(dragon::sha1_hex(abc) == "a9993e364706816aba3e25717850c26c9cd0d89d");

    const char* long_str = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const std::vector<uint8_t> long_vec(
        reinterpret_cast<const uint8_t*>(long_str),
        reinterpret_cast<const uint8_t*>(long_str) + std::strlen(long_str));
    assert(dragon::sha1_hex(long_vec) == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");

    // Multi-64-KiB streaming equivalence test (~205 KiB payload across chunk boundaries).
    std::vector<uint8_t> large(205U * 1024U + 37U);
    for (size_t i = 0; i < large.size(); ++i) {
        large[i] = static_cast<uint8_t>((i * 131U + 17U) & 0xFFU);
    }
    const std::string expected = dragon::sha1_hex(large);

    // 1) Feed in 64 KiB chunks.
    {
        dragon::Sha1Hasher h;
        constexpr size_t kChunk = 64U * 1024U;
        for (size_t off = 0; off < large.size(); off += kChunk) {
            const size_t n = std::min(kChunk, large.size() - off);
            h.update(large.data() + off, n);
        }
        assert(h.finalize_hex() == expected);
        // Idempotent finalize_hex()
        assert(h.finalize_hex() == expected);
    }

    // 2) Feed in awkward prime-sized chunks (63 bytes) crossing 64-byte SHA-1 block boundaries.
    {
        dragon::Sha1Hasher h;
        constexpr size_t kChunk = 63U;
        for (size_t off = 0; off < large.size(); off += kChunk) {
            const size_t n = std::min(kChunk, large.size() - off);
            h.update(large.data() + off, n);
        }
        assert(h.finalize_hex() == expected);
    }

    // 3) File streaming via sha1_file_hex (64 KiB buffer) + skip_offset.
    const std::filesystem::path tmp_file =
        std::filesystem::temp_directory_path() / "dragon_sha1_stream_test.bin";
    assert(dragon::try_write_binary_file(tmp_file, large));
    assert(dragon::sha1_file_hex(tmp_file) == expected);

    const std::string expected_skip512 =
        dragon::sha1_hex(std::span<const uint8_t>(large.data() + 512U, large.size() - 512U));
    assert(dragon::sha1_file_hex(tmp_file, 512U) == expected_skip512);

    std::filesystem::remove(tmp_file);
    assert(dragon::sha1_file_hex(tmp_file).empty());
    assert(dragon::sha1_file_hex(std::filesystem::temp_directory_path()).empty());
}

void test_windows_quoting() {
    assert(dragon::quote_windows_arg("plain") == "plain");
    assert(dragon::quote_windows_arg("C:\\roms\\game.nes") == "C:\\roms\\game.nes");
    assert(dragon::quote_windows_arg("") == "\"\"");
    assert(dragon::quote_windows_arg("hello world") == "\"hello world\"");
    assert(dragon::quote_windows_arg("C:\\Program Files\\Dragon\\") ==
           "\"C:\\Program Files\\Dragon\\\\\"");
    assert(dragon::quote_windows_arg("a\"b") == "\"a\\\"b\"");
    assert(dragon::quote_windows_arg("a\\\"b") == "\"a\\\\\\\"b\"");
    assert(dragon::quote_windows_arg("-DDRAGON_GAME_TITLE=\"Zelda \\\"ALttP\\\"\"") ==
           "\"-DDRAGON_GAME_TITLE=\\\"Zelda \\\\\\\"ALttP\\\\\\\"\\\"\"");

#if defined(_WIN32)
    const std::vector<std::string> argv_in = {
        "C:\\Program Files\\DragonRecomp\\tool.exe",
        "",
        "simple_arg",
        "path with spaces\\trailing\\",
        "quote\"inside",
        "backslash_quote\\\"inside",
        "-DDRAGON_GAME_TITLE=\"Super Test; $100 \\\\ Edition\"",
    };
    const std::string cmd = dragon::build_windows_cmdline(argv_in);
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, nullptr, 0);
    assert(wlen > 0);
    std::wstring wcmd(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, wcmd.data(), wlen);

    int argc_out = 0;
    LPWSTR* wargv = CommandLineToArgvW(wcmd.c_str(), &argc_out);
    assert(wargv != nullptr);
    assert(static_cast<size_t>(argc_out) == argv_in.size());
    for (size_t i = 0; i < argv_in.size(); ++i) {
        const int u8_len =
            WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
        assert(u8_len > 0);
        std::string got(static_cast<size_t>(u8_len - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, got.data(), u8_len, nullptr, nullptr);
        assert(got == argv_in[i]);
    }
    LocalFree(wargv);
#endif

    // HTTPS validation in download_url_to_file must reject non-https URLs without spawning curl.
    const auto bad_dest = std::filesystem::temp_directory_path() / "dragon_should_not_exist.bin";
    assert(!dragon::download_url_to_file("http://example.com/a.png", bad_dest));
    assert(!dragon::download_url_to_file("file:///etc/passwd", bad_dest));
    assert(!dragon::download_url_to_file("-o /tmp/pwn https://example.com", bad_dest));
    assert(!dragon::download_url_to_file("https://example.com/a.png\n--evil", bad_dest));
}

void test_rom_locator_all_consoles() {
    const auto root = std::filesystem::temp_directory_path() / "dragon_test_rom_locator_10";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "nested", ec);

    struct Case {
        const char* rel_path;
        const char* payload;
    };
    const Case cases[] = {
        {"sms_release.sms", "sms-rom-payload-01"},
        {"nested/GG_UPPER.GG", "gg-rom-payload-02"},
        {"pc_engine.pce", "pce-rom-payload-03"},
        {"nested/supergrafx.SGX", "sgx-rom-payload-04"},
        {"mega_drive.md", "md-rom-payload-05"},
        {"nested/genesis_dump.GEN", "gen-rom-payload-06"},
        {"nested/interleaved.smd", "smd-rom-payload-07"},
        {"ds_cart.NDS", "nds-rom-payload-08"},
        {"umd_disc.ISO", "psp-iso-payload-09"},
        {"compressed.cso", "psp-cso-payload-10"},
        {"eboot_pkg.PBP", "psp-pbp-payload-11"},
        {"homebrew.elf", "psp-elf-payload-12"},
        {"module.PRX", "psp-prx-payload-13"},
        {"ps1_sheet.CUE", "ps1-cue-payload-14"},
        {"ps1_demo.psexe", "ps1-exe-payload-15"},
        {"nested/ps1_alt.PSX", "ps1-psx-payload-16"},
    };

    set_env_var("DRAGON_TEST_ROM_ROOT", root.string().c_str());

    for (const auto& c : cases) {
        const auto full_path = root / c.rel_path;
        const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(c.payload),
                                             std::strlen(c.payload));
        assert(dragon::try_write_binary_file(full_path, bytes));
        const std::string sha = dragon::sha1_hex(bytes);

        const auto resolved = dragon::resolve_rom_path(root / "non_existent_declared.rom", sha,
                                                       "DRAGON_TEST_ROM_ROOT");
        assert(resolved == full_path);
    }

    // Also verify 512-byte copier header stripping fallback for SMS (.sms).
    {
        std::vector<uint8_t> sms_with_hdr(512U + 16384U, 0xAAU);
        for (size_t i = 0; i < 16384U; ++i) {
            sms_with_hdr[512U + i] = static_cast<uint8_t>((i * 7U + 3U) & 0xFFU);
        }
        const std::string clean_sha =
            dragon::sha1_hex(std::span<const uint8_t>(sms_with_hdr.data() + 512U, 16384U));
        const auto hdr_path = root / "copier_headered.SMS";
        assert(dragon::try_write_binary_file(hdr_path, sms_with_hdr));

        const auto resolved =
            dragon::resolve_rom_path("", clean_sha, "DRAGON_TEST_ROM_ROOT", {".sms", ".gg"});
        assert(resolved == hdr_path);
    }

    set_env_var("DRAGON_TEST_ROM_ROOT", "");
    std::filesystem::remove_all(root, ec);
}

void test_config_parser() {
    constexpr const char* kValidToml = R"(
jump_engine = [0x8E04]
stack_tricks = [0x9123]

[game]
name = "Test Game"
platform = "nes"
rom = "test.nes"
sha1 = "EA343F4E445A9050D4B4FBAC2C77D0693B1D0922"
mapper = 0
allow_unofficial = true

[output]
dir = "out_gen"
split_every = 100

[[entry_points]]
addr = 0x8212
bank = 0
name = "GameEngine"

[[jump_tables]]
addr = 0x8E04
count = 4
format = "word"

[[data_ranges]]
start = 0x8000
end = 0x8010

[[inline_data_calls]]
target = 0x8E04
kind = "jump_engine"
)";

    dragon::GameConfig cfg = dragon::parse_game_config_str(kValidToml, "/tmp/game_dir");
    assert(cfg.name == "Test Game");
    assert(cfg.platform == "nes");
    assert(cfg.sha1 == "ea343f4e445a9050d4b4fbac2c77d0693b1d0922");
    assert(cfg.mapper == 0);
    assert(cfg.allow_unofficial == true);
    assert(cfg.split_every == 100);
    assert(cfg.entry_points.size() == 1);
    assert(cfg.entry_points[0].addr == 0x8212);
    assert(cfg.entry_points[0].name == "GameEngine");
    assert(cfg.jump_tables.size() == 1);
    assert(cfg.jump_tables[0].addr == 0x8E04);
    assert(cfg.jump_tables[0].count == 4);
    assert(cfg.data_ranges.size() == 1);
    assert(cfg.data_ranges[0].start == 0x8000);
    assert(cfg.data_ranges[0].end == 0x8010);
    assert(cfg.jump_engine.size() == 1);
    assert(cfg.jump_engine[0] == 0x8E04);
    assert(cfg.stack_tricks.size() == 1);
    assert(cfg.stack_tricks[0] == 0x9123);

    // Unknown key must throw.
    constexpr const char* kUnknownKeyToml = R"(
[game]
name = "Test"
platform = "nes"
rom = "test.nes"
sha1 = "ea343f4e445a9050d4b4fbac2c77d0693b1d0922"
typo_key = 123
)";
    bool caught = false;
    try {
        (void)dragon::parse_game_config_str(kUnknownKeyToml);
    } catch (const std::runtime_error&) {
        caught = true;
    }
    assert(caught);

    // Also test loading actual smb.toml from repo.
    dragon::GameConfig smb_cfg = dragon::load_game_config("nes/games/smb/smb.toml");
    assert(smb_cfg.name == "Super Mario Bros.");
    assert(smb_cfg.platform == "nes");
    assert(smb_cfg.mapper == 0);
}

void test_file_io() {
    const std::filesystem::path test_path =
        std::filesystem::temp_directory_path() / "dragon_test_save.bin";
    const std::vector<uint8_t> payload = {0xDE, 0xAD, 0xBE, 0xEF, 0x42};

    // try_read of non-existent file or directory returns empty vector without throwing
    std::filesystem::remove(test_path);
    auto missing = dragon::try_read_binary_file(test_path);
    assert(missing.empty());
    auto dir_read = dragon::try_read_binary_file(std::filesystem::temp_directory_path());
    assert(dir_read.empty());

    // try_write to a directory path returns false without throwing
    assert(!dragon::try_write_binary_file(std::filesystem::temp_directory_path(), payload));

    // try_write creates and writes file
    bool ok = dragon::try_write_binary_file(test_path, payload);
    assert(ok);

    // try_read reads the written data
    auto read_back = dragon::try_read_binary_file(test_path);
    assert(read_back == payload);

    std::filesystem::remove(test_path);
}

void test_save_state_header() {
    dragon::SaveStateHeader hdr;
    assert(hdr.is_valid("NONE"));
    assert(!hdr.is_valid("NES "));

    hdr.system[0] = 'N';
    hdr.system[1] = 'E';
    hdr.system[2] = 'S';
    hdr.system[3] = ' ';
    assert(hdr.is_valid("NES "));
    assert(!hdr.is_valid("SNES"));

    std::filesystem::path p = dragon::slot_state_path("/path/to/game.nes", 3);
    assert(p.string() == "/path/to/game.state3");
}

void test_resolve_state_path() {
    const std::filesystem::path rom = "/roms/game.sfc";
    const std::filesystem::path autosave = "/pkg/autosave.state";

    // Nothing on the command line: both hotkeys use the per-slot file next to the ROM.
    assert(dragon::resolve_state_path(rom, "", "", 0, 0, true).string() == "/roms/game.state0");
    assert(dragon::resolve_state_path(rom, "", "", 0, 0, false).string() == "/roms/game.state0");

    // Studio's autosave launch: --save-state only, no --load-state. F7 must read the
    // same file F5 wrote instead of falling back to <rom>.state0.
    assert(dragon::resolve_state_path(rom, autosave, "", 0, 0, true) == autosave);
    assert(dragon::resolve_state_path(rom, autosave, "", 0, 0, false) == autosave);

    // And the mirror case, --load-state only.
    assert(dragon::resolve_state_path(rom, "", autosave, 0, 0, true) == autosave);
    assert(dragon::resolve_state_path(rom, "", autosave, 0, 0, false) == autosave);

    // Each direction still prefers its own option when both are given.
    assert(dragon::resolve_state_path(rom, "/a.state", "/b.state", 0, 0, true).string() ==
           "/a.state");
    assert(dragon::resolve_state_path(rom, "/a.state", "/b.state", 0, 0, false).string() ==
           "/b.state");

    // Picking another slot never touches the autosave.
    assert(dragon::resolve_state_path(rom, autosave, "", 4, 0, true).string() ==
           "/roms/game.state4");
    assert(dragon::resolve_state_path(rom, autosave, "", 4, 0, false).string() ==
           "/roms/game.state4");

    // A non-zero --state-slot keeps the explicit path on that slot.
    assert(dragon::resolve_state_path(rom, autosave, "", 2, 2, true) == autosave);
    assert(dragon::resolve_state_path(rom, autosave, "", 0, 2, true).string() ==
           "/roms/game.state0");
}

// ---------------------------------------------------------------------------
// Spec 011: shared input layer
// ---------------------------------------------------------------------------

void test_console_button_tables() {
    const char* ids[] = {"nes", "snes", "gb", "gba", "sms", "pce", "md", "nds", "psp", "ps1"};
    for (const char* id : ids) {
        const auto* c = dragon::input::console_buttons(id);
        assert(c != nullptr);
        assert(c->count > 0U);
        // Every button must have a non-zero, unique mask and a unique id: the frontends
        // index their hardware register by that mask, and the TOML file by that id.
        for (size_t i = 0; i < c->count; ++i) {
            assert(c->buttons[i].mask != 0U);
            assert(c->buttons[i].id != nullptr && c->buttons[i].id[0] != '\0');
            assert(c->buttons[i].label != nullptr && c->buttons[i].label[0] != '\0');
            for (size_t j = i + 1; j < c->count; ++j) {
                assert(c->buttons[i].mask != c->buttons[j].mask);
                assert(std::strcmp(c->buttons[i].id, c->buttons[j].id) != 0);
            }
        }
    }
    assert(dragon::input::console_buttons("n64") == nullptr);
    assert(dragon::input::console_buttons("") == nullptr);
}

void test_console_defaults_match_hardware() {
    using namespace dragon::input;

    // The masks each frontend had wired in, so a reshuffle of the tables cannot silently
    // move a button to the wrong hardware bit.
    struct Expect {
        const char* console;
        const char* button;
        uint32_t mask;
        int key;
    };
    const Expect expects[] = {
        {"nes", "a", 1U << 0U, key::kX},       {"nes", "start", 1U << 3U, key::kReturn},
        {"snes", "b", 0x8000U, key::kZ},       {"snes", "r", 0x0010U, key::kE},
        {"snes", "up", 0x0800U, key::kUp},     {"gb", "a", 1U << 0U, key::kZ},
        {"gba", "l", 1U << 9U, key::kQ},       {"gba", "r", 1U << 8U, key::kE},
        {"md", "a", 1U << 6U, key::kZ},        {"md", "mode", 1U << 11U, key::kRShift},
        {"nds", "a", 1U << 0U, key::kX},       {"nds", "y", 1U << 11U, key::kC},
        {"psp", "cross", 0x4000U, key::kZ},    {"psp", "select", 0x0001U, key::kRShift},
        {"ps1", "square", 1U << 15U, key::kC}, {"ps1", "l2", 1U << 8U, key::k1},
    };
    for (const auto& e : expects) {
        const auto* c = console_buttons(e.console);
        assert(c != nullptr);
        bool found = false;
        for (size_t i = 0; i < c->count; ++i) {
            if (std::strcmp(c->buttons[i].id, e.button) == 0) {
                assert(c->buttons[i].mask == e.mask);
                assert(c->buttons[i].default_key == e.key);
                found = true;
                break;
            }
        }
        assert(found);
    }
}

void test_axis_dead_zone() {
    using dragon::input::axis_active;
    assert(!axis_active(0, 1, 8000));
    assert(!axis_active(7999, 1, 8000));
    assert(axis_active(8000, 1, 8000));
    assert(axis_active(32767, 1, 8000));
    assert(!axis_active(-32768, 1, 8000));
    assert(axis_active(-8000, -1, 8000));
    assert(!axis_active(-7999, -1, 8000));
    assert(!axis_active(32767, -1, 8000));
    // dir 0 means "no axis bound", whatever the stick reads.
    assert(!axis_active(32767, 0, 8000));
    // A negative dead zone is taken as its magnitude rather than inverting the test.
    assert(axis_active(9000, 1, -8000));
}

void test_input_map_poll() {
    using namespace dragon::input;
    const auto* snes = console_buttons("snes");
    assert(snes != nullptr);
    InputMap map(*snes);

    std::array<bool, 256> keys{};
    std::array<bool, 16> pad{};
    std::array<int16_t, 6> axes{};

    const auto poll = [&]() {
        DeviceState dev;
        dev.keys = keys.data();
        dev.key_count = keys.size();
        dev.pad_buttons = pad.data();
        dev.pad_button_count = pad.size();
        dev.axes = axes.data();
        dev.axis_count = axes.size();
        return map.poll(dev);
    };

    assert(poll() == 0U);

    keys[key::kRight] = true;  // arrow key
    assert(poll() == 0x0100U);
    keys[key::kRight] = false;
    keys[key::kD] = true;  // the WASD alias reaches the same bit
    assert(poll() == 0x0100U);
    keys[key::kD] = false;

    pad[pad::kSouth] = true;  // gamepad B
    assert(poll() == 0x8000U);
    pad[pad::kSouth] = false;

    axes[axis::kLeftY] = -20000;  // left stick up
    assert(poll() == 0x0800U);
    axes[axis::kLeftY] = -4000;  // inside the dead zone
    assert(poll() == 0U);
    axes[axis::kLeftY] = 0;

    // Several buttons at once, from different devices.
    keys[key::kZ] = true;
    pad[pad::kStart] = true;
    axes[axis::kLeftX] = 30000;
    assert(poll() == (0x8000U | 0x1000U | 0x0100U));

    // A null device must not be read.
    DeviceState empty;
    assert(map.poll(empty) == 0U);
}

void test_input_map_rebinding() {
    using namespace dragon::input;
    const auto* nes = console_buttons("nes");
    assert(nes != nullptr);
    InputMap map(*nes);

    size_t a = map.count(), b = map.count();
    for (size_t i = 0; i < map.count(); ++i) {
        if (std::strcmp(map.button(i).id, "a") == 0)
            a = i;
        if (std::strcmp(map.button(i).id, "b") == 0)
            b = i;
    }
    assert(a < map.count() && b < map.count());
    assert(map.binding(a).key == key::kX);
    assert(map.binding(b).key == key::kZ);

    // Binding a key already used elsewhere clears it there, so one key never drives two
    // buttons at once.
    map.bind_key(a, key::kZ);
    assert(map.binding(a).key == key::kZ);
    assert(map.binding(b).key == kUnbound);
    assert(map.binding(b).alt_key == key::kK);  // the alias is untouched

    map.bind_pad_button(b, pad::kSouth);  // was A's
    assert(map.binding(b).pad_button == pad::kSouth);
    assert(map.binding(a).pad_button == kUnbound);

    map.reset_to_defaults();
    assert(map.binding(a).key == key::kX);
    assert(map.binding(b).key == key::kZ);
    assert(map.binding(a).pad_button == pad::kSouth);
}

void test_input_map_toml_round_trip() {
    using namespace dragon::input;
    const auto* md = console_buttons("md");
    assert(md != nullptr);

    InputMap saved(*md);
    saved.bind_key(0, key::kN);
    saved.bind_axis(1, axis::kRightY, 1);
    const std::string text = saved.to_toml();

    InputMap loaded(*md);
    assert(loaded.from_toml(text));
    for (size_t i = 0; i < loaded.count(); ++i) {
        assert(loaded.binding(i) == saved.binding(i));
    }

    // Bindings written for another console are refused rather than applied to the wrong
    // button table.
    InputMap other(*console_buttons("nes"));
    assert(!other.from_toml(text));

    // Garbage is refused and leaves the map alone.
    InputMap intact(*md);
    assert(!intact.from_toml("this is = = not toml"));
    assert(intact.binding(0).key == md->buttons[0].default_key);

    // A partial file keeps the defaults for whatever it does not mention.
    InputMap partial(*md);
    assert(partial.from_toml("console = \"md\"\n\n[start]\nkey = 44\n"));
    size_t start = partial.count();
    for (size_t i = 0; i < partial.count(); ++i) {
        if (std::strcmp(partial.button(i).id, "start") == 0)
            start = i;
    }
    assert(start < partial.count());
    assert(partial.binding(start).key == key::kSpace);
    assert(partial.binding(0).key == md->buttons[0].default_key);
}

void test_input_map_file_io() {
    using namespace dragon::input;
    const auto dir = std::filesystem::temp_directory_path() / "dragon_input_test";
    std::filesystem::remove_all(dir);

    const auto rom = dir / "Some Game (USA).sfc";
    const auto expected = dir / "Some Game (USA).controls.toml";
    assert(InputMap::path_for_rom(rom) == expected);

    InputMap map(*console_buttons("snes"));
    map.bind_key(0, key::kN);
    assert(map.save(expected));  // creates the directory on the way
    assert(std::filesystem::exists(expected));

    InputMap reread(*console_buttons("snes"));
    assert(reread.load(expected));
    assert(reread.binding(0).key == key::kN);

    // A missing file is not an error the caller has to special-case: the map keeps its
    // defaults and load() just reports false.
    InputMap missing(*console_buttons("snes"));
    assert(!missing.load(dir / "nope.controls.toml"));
    assert(missing.binding(0).key == key::kUp);

    std::filesystem::remove_all(dir);
}

void test_overlay_model() {
    using namespace dragon::input;
    using Mode = OverlayModel::Mode;

    const auto dir = std::filesystem::temp_directory_path() / "dragon_overlay_test";
    std::filesystem::remove_all(dir);
    const auto path = dir / "game.controls.toml";

    InputMap map(*console_buttons("snes"));
    OverlayModel ov(map, path);

    assert(!ov.visible());
    assert(ov.mode() == Mode::kClosed);
    // Commands are ignored while closed, so a stray key press cannot rebind anything.
    ov.move(1);
    assert(ov.selection() == 0U);
    assert(!ov.capture_key(key::kN));

    ov.toggle();
    assert(ov.visible() && ov.mode() == Mode::kBrowsing);

    // Navigation wraps instead of sticking at the ends.
    ov.move(-1);
    assert(ov.selection() == map.count() - 1U);
    ov.move(1);
    assert(ov.selection() == 0U);
    ov.move(3);
    assert(ov.selection() == 3U);

    // Capturing a key.
    ov.begin_capture_key();
    assert(ov.mode() == Mode::kCaptureKey);
    assert(!ov.status().empty());
    assert(!ov.capture_pad_button(pad::kSouth));  // wrong capture kind
    assert(ov.capture_key(key::kN));
    assert(ov.mode() == Mode::kBrowsing);
    assert(map.binding(3).key == key::kN);
    assert(ov.dirty());

    // Capturing a pad button, and a stick push.
    ov.begin_capture_pad();
    assert(ov.mode() == Mode::kCapturePad);
    assert(!ov.capture_key(key::kZ));
    assert(ov.capture_pad_button(pad::kNorth));
    assert(map.binding(3).pad_button == pad::kNorth);
    ov.begin_capture_pad();
    assert(ov.capture_axis(axis::kRightX, -1));
    assert(map.binding(3).axis == axis::kRightX);
    assert(map.binding(3).axis_dir == -1);

    // Cancel leaves capture first, and only then closes the overlay.
    ov.begin_capture_key();
    ov.cancel();
    assert(ov.mode() == Mode::kBrowsing);
    ov.cancel();
    assert(!ov.visible());

    ov.open();
    ov.move(2);
    ov.clear_selected();
    assert(map.binding(2).key == kUnbound);
    assert(map.binding(2).pad_button == kUnbound);

    ov.reset_defaults();
    assert(map.binding(2).key == console_buttons("snes")->buttons[2].default_key);
    assert(map.binding(3).key == console_buttons("snes")->buttons[3].default_key);

    // Saving writes the file and clears the dirty flag.
    ov.move(1);
    ov.begin_capture_key();
    ov.capture_key(key::kN);
    assert(ov.dirty());
    assert(ov.save());
    assert(!ov.dirty());
    assert(std::filesystem::exists(path));
    assert(ov.status() == "Guardado");

    InputMap reread(*console_buttons("snes"));
    assert(reread.load(path));
    for (size_t i = 0; i < reread.count(); ++i) {
        assert(reread.binding(i) == map.binding(i));
    }

    // With nowhere to save it reports the failure rather than pretending.
    InputMap other(*console_buttons("nes"));
    OverlayModel nowhere(other, {});
    nowhere.open();
    assert(!nowhere.save());
    assert(!nowhere.status().empty());

    std::filesystem::remove_all(dir);
}

void test_fallback_line() {
    using dragon::FallbackRecord;
    char line[dragon::kFallbackLineMax];

    // Banked address space (NES, SNES, GB, SMS, PCE).
    dragon::format_fallback(line, sizeof(line), {0x8123U, 0xC456U, 0x03, -1});
    assert(std::string(line) == "FALLBACK bank=03 addr=$8123 from=$C456");
    // SNES: 24-bit caller and M/X mode.
    dragon::format_fallback(line, sizeof(line), {0x9000U, 0x80A1B2U, 0x80, 0x30});
    assert(std::string(line) == "FALLBACK bank=80 addr=$9000 from=$80A1B2 mode=30");
    // Linear address space (GBA, MD, NDS, PSP, PS1).
    dragon::format_fallback(line, sizeof(line), {0x08804000U, 0x08804100U, -1, -1});
    assert(std::string(line) == "FALLBACK addr=$08804000 from=$08804100");
    dragon::format_fallback(line, sizeof(line), {0x02001000U, 0x02000800U, -1, 1});
    assert(std::string(line) == "FALLBACK addr=$02001000 from=$02000800 mode=01");

    // Round trip, with the trailing CR a Windows pipe leaves behind.
    const FallbackRecord in{0x80010000U, 0x80010F00U, -1, -1};
    dragon::format_fallback(line, sizeof(line), in);
    FallbackRecord out;
    assert(dragon::parse_fallback(std::string(line) + "\r", out));
    assert(out.addr == in.addr && out.from == in.from && out.bank == -1 && out.mode == -1);

    // Spellings printed by game binaries built before the format was unified.
    assert(dragon::parse_fallback("FALLBACK addr=$8123 bank=$02 from=$C000", out));
    assert(out.addr == 0x8123U && out.bank == 2 && out.from == 0xC000U);
    assert(dragon::parse_fallback("FALLBACK addr=$80:9000 mode=30 from=$80A1B2", out));
    assert(out.addr == 0x9000U && out.bank == 0x80 && out.mode == 0x30);
    assert(dragon::parse_fallback("FALLBACK bank=01 addr=4120 from=0000", out));
    assert(out.addr == 0x4120U && out.bank == 1);

    assert(!dragon::parse_fallback("info: no record here", out));
    assert(!dragon::parse_fallback("FALLBACK bank=01", out));
    assert(!dragon::parse_fallback("FALLBACK addr=$XYZ", out));
    assert(!dragon::parse_fallback("FALLBACK addr=$123456789", out));
    assert(!dragon::parse_fallback("FALLBACK addr=$8000 bank=100", out));

    // Truncation never overruns the caller's buffer.
    char tiny[12];
    const size_t n = dragon::format_fallback(tiny, sizeof(tiny), {1U, 2U, 3, 4});
    assert(n == sizeof(tiny) - 1U && tiny[n] == '\0');
}

void test_fallback_log() {
    dragon::FallbackLog log;
    assert(log.count() == 0U);
    assert(log.insert(0x8000U, 1));
    assert(!log.insert(0x8000U, 1));
    assert(log.insert(0x8000U, 2));     // same address, other bank
    assert(log.insert(0x8000U, 2, 1));  // same target, other decode mode
    assert(log.insert(0U));             // the all-zero target is representable
    assert(!log.insert(0U));
    assert(log.count() == 4U);
    log.reset();
    assert(log.count() == 0U && log.insert(0x8000U, 1));

    // A full table stops reporting instead of looping or allocating.
    log.reset();
    uint32_t accepted = 0;
    for (uint32_t a = 0; a < 20000U; ++a) {
        accepted += log.insert(a * 4U) ? 1U : 0U;
    }
    assert(accepted == log.count() && accepted < 20000U);
}

void test_report_writer() {
    dragon::RecompReport report;
    report.generator = "psxrecomp";
    report.platform = "ps1";
    report.name = "Quote \" and back\\slash\tTab";
    report.sha1 = "abc123";
    report.functions = 12U;
    report.instructions = 345U;
    report.counters = {{"basic_blocks", 40U}};

    const auto dir = std::filesystem::temp_directory_path() / "dragon_report_writer_test" / "gen";
    std::filesystem::remove_all(dir.parent_path());
    dragon::write_report(dir, report);  // creates the directory

    const toml::table parsed = toml::parse(dragon::read_text_file(dir / "report.toml"));
    assert(parsed["game"]["name"].value<std::string>() == report.name);
    assert(parsed["game"]["platform"].value<std::string>() == std::string("ps1"));
    assert(parsed["game"]["sha1"].value<std::string>() == std::string("abc123"));
    assert(parsed["recompiler"]["interpreter_only"].value<bool>() == false);
    assert(parsed["recompiler"]["functions"].value<int64_t>() == 12);
    assert(parsed["recompiler"]["instructions"].value<int64_t>() == 345);
    assert(parsed["recompiler"]["basic_blocks"].value<int64_t>() == 40);
    std::filesystem::remove_all(dir.parent_path());
}

}  // namespace

namespace {

void verify_require(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "verify test failed: %s\n", what);
        std::abort();
    }
}

void test_disc_files_and_block_cache() {
    const auto path = std::filesystem::temp_directory_path() / "dragon_common_disc_test.bin";
    std::ofstream(path, std::ios::binary | std::ios::trunc) << "0123456789";

    dragon::DiscFiles files;
    char out[4] = {};
    assert(files.read(path, 6, out, 4) && std::string(out, 4) == "6789");
    assert(!files.read(path, 8, out, 4));  // short read
    assert(files.read(path, 0, out, 4) && std::string(out, 4) == "0123");
    assert(files.open_count() == 1);
    assert(!files.read(path.string() + ".missing", 0, out, 1));

    dragon::BlockCache cache;
    cache.insert(1, {1}, 2);
    cache.insert(2, {2}, 2);
    assert(cache.find(1) != nullptr);  // 1 is now newer than 2
    cache.insert(3, {3}, 2);
    assert(cache.size() == 2);
    assert(cache.find(2) == nullptr);
    assert(cache.find(1) != nullptr && cache.find(3) != nullptr);
}

void test_dispatch_table() {
    using Fn = const int*;
    static const int a = 0, b = 0, c = 0;
    dragon::DispatchTable<uint32_t, Fn> table;
    assert(table.empty() && table.find(4) == nullptr);
    table.assign({{0x80010008U, &b}, {0x80010000U, &a}, {0x80010008U, &c}});
    assert(table.size() == 2);
    for (int pass = 0; pass < 2; ++pass) {  // the second pass hits the cache
        assert(table.find(0x80010000U) == &a);
        assert(table.find(0x80010008U) == &c);  // last registration wins
        assert(table.find(0x80010004U) == nullptr);
    }
    // Far more keys than cache slots: collisions must not mix them up.
    std::vector<std::pair<uint32_t, Fn>> many;
    for (uint32_t i = 0; i < 20000U; ++i) {
        many.emplace_back(0x08800000U + i * 4U, (i % 2U) != 0U ? &a : &b);
    }
    table.assign(std::move(many));
    for (uint32_t i = 0; i < 20000U; ++i) {
        assert(table.find(0x08800000U + i * 4U) == ((i % 2U) != 0U ? &a : &b));
        assert(table.find(0x08800000U + i * 4U + 2U) == nullptr);
    }
    assert(table.find(0x80010000U) == nullptr);  // gone with the old table
}

void test_display_flags() {
    struct Full {
        bool fullscreen = false;
        bool crt_filter = false;
        bool aspect_ratio = true;
        int state_slot = 1;
        int window_scale = 3;
    } full;
    const char* argv[] = {"x",      "--fullscreen", "--scanlines", "--stretch",
                          "--slot", "42",           "--scale",     "0"};
    const int argc = 8;
    for (int i = 1; i < argc; ++i) {
        assert(dragon::parse_display_flag(argc, const_cast<char**>(argv), i, full));
    }
    assert(full.fullscreen && full.crt_filter && !full.aspect_ratio);
    assert(full.state_slot == 9 && full.window_scale == 1);

    struct Small {
        int scale = 2;
    } small;
    int i = 1;
    assert(!dragon::parse_display_flag(argc, const_cast<char**>(argv), i, small));  // no field
    i = 6;
    assert(dragon::parse_display_flag(argc, const_cast<char**>(argv), i, small));
    assert(i == 7 && small.scale == 1);
}

void test_report_verify() {
    using dragon::memory_region;
    using dragon::report_verify;
    const std::vector<uint32_t> a{1U, 2U, 3U};
    const std::vector<uint32_t> b{1U, 2U, 3U};
    const std::vector<uint32_t> c{1U, 2U, 4U};
    const auto one = memory_region("ram", a);
    verify_require(one.size == 12U, "region size is in bytes");
    verify_require(report_verify({one}, {memory_region("ram", b)}, 1, 0, 0) == 0, "equal");
    verify_require(report_verify({one}, {memory_region("ram", c)}, 1, 0, 0) == 1, "mismatch");
    verify_require(report_verify({one}, {memory_region("ram", c.data(), 2)}, 1, 0, 0) == 1, "size");
    verify_require(report_verify({}, {}, 1, 0, 0) == 1, "nothing to compare");
    verify_require(report_verify({one}, {one}, 1, 3, 2) == 1, "too many fallbacks");
    verify_require(report_verify({one}, {one}, 1, 3, 3) == 0, "fallback budget");
}

// Dead stack scratch: the bytes between the two machines' stack pointers, and
// below them down to the deepest the stack ever reached, are not comparable.
void test_report_verify_skips_dead_stack() {
    using dragon::memory_region;
    using dragon::memory_region_at;
    using dragon::report_verify;

    // Work RAM at $C000. The stack ran from $C0FF down to $C0F0 and is now at
    // $C0F8 on one machine and $C0FA on the other.
    std::vector<uint8_t> recomp(256U, 0x00U);
    std::vector<uint8_t> interp(256U, 0x00U);
    const dragon::DeadStack dead{0xC0F0U, 0xC0FAU};

    const auto mapped = [&](const std::vector<uint8_t>& v) {
        return memory_region_at(0xC000U, "WRAM", v);
    };

    // $C0F9 lies between the two stack pointers: one machine has a pending
    // frame there, the other left scratch. Not a divergence.
    interp[0xF9U] = 0xABU;
    verify_require(report_verify({mapped(recomp)}, {mapped(interp)}, 1, 0, 0, dead) == 0,
                   "byte between the two stack pointers is skipped");

    // $C0FA is live on both sides: a real divergence.
    interp[0xF9U] = 0x00U;
    interp[0xFAU] = 0xABU;
    verify_require(report_verify({mapped(recomp)}, {mapped(interp)}, 1, 0, 0, dead) == 1,
                   "byte at the live stack top still counts");

    // $C0EF is below the deepest the stack reached: game data, still compared.
    interp[0xFAU] = 0x00U;
    interp[0xEFU] = 0xABU;
    verify_require(report_verify({mapped(recomp)}, {mapped(interp)}, 1, 0, 0, dead) == 1,
                   "byte below the stack floor still counts");

    // An unmapped region (a framebuffer) is never skipped, whatever the window.
    interp[0xEFU] = 0x00U;
    interp[0xF9U] = 0xABU;
    verify_require(report_verify({memory_region("fb", recomp)}, {memory_region("fb", interp)}, 1, 0,
                                 0, dead) == 1,
                   "unmapped region ignores the stack window");

    // No window: every byte counts.
    verify_require(report_verify({mapped(recomp)}, {mapped(interp)}, 1, 0, 0) == 1,
                   "empty window compares everything");
}

}  // namespace

int main() {
    test_disc_files_and_block_cache();
    test_dispatch_table();
    test_display_flags();
    test_report_verify();
    test_report_verify_skips_dead_stack();
    test_sha1();
    test_windows_quoting();
    test_rom_locator_all_consoles();
    test_config_parser();
    test_file_io();
    test_save_state_header();
    test_resolve_state_path();
    test_console_button_tables();
    test_console_defaults_match_hardware();
    test_axis_dead_zone();
    test_input_map_poll();
    test_input_map_rebinding();
    test_input_map_toml_round_trip();
    test_input_map_file_io();
    test_overlay_model();
    test_fallback_line();
    test_fallback_log();
    test_report_writer();
    std::printf("dragon_common_tests: all tests passed\n");
    return 0;
}
