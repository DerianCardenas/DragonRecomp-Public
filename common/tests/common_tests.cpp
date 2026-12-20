#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include "dragon/config.h"
#include "dragon/file_io.h"
#include "dragon/log.h"
#include "dragon/process.h"
#include "dragon/rom_locator.h"
#include "dragon/save_state.h"
#include "dragon/sha1.h"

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

        const auto resolved =
            dragon::resolve_rom_path(root / "non_existent_declared.rom", sha, "DRAGON_TEST_ROM_ROOT");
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

        const auto resolved = dragon::resolve_rom_path("", clean_sha, "DRAGON_TEST_ROM_ROOT",
                                                       {".sms", ".gg"});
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

}  // namespace

int main() {
    test_sha1();
    test_windows_quoting();
    test_rom_locator_all_consoles();
    test_config_parser();
    test_file_io();
    test_save_state_header();
    std::printf("dragon_common_tests: all tests passed\n");
    return 0;
}
