#pragma once

// ROM resolution for ROM-gated tests and portable packages (spec 003, spec 006, ADR-007).
//
// Callers resolve the ROM at run time, in order:
//   1. The path recorded in the game's config / compile-time default, if it exists on disk.
//   2. A recursive streaming SHA-1 search (64 KiB chunks, O(1) RAM) inside `DRAGON_ROM_DIR`
//      (env var; defaults to `roms/` when unset).
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <span>
#include <string_view>

namespace dragon {

// Canonical lowercase extensions across all 10 supported consoles.
std::span<const std::string_view> all_rom_extensions() noexcept;

// Returns the resolved path to a ROM matching `expected_sha1` (case-insensitive hex),
// or an empty path if none was found. `declared_path` is tried first verbatim;
// `search_root_env` names the environment variable holding the search root for the
// SHA-1 fallback (callers pass "DRAGON_ROM_DIR"). When `extensions` is empty, all
// 10-console extensions from `all_rom_extensions()` are searched.
std::filesystem::path resolve_rom_path(
    const std::filesystem::path& declared_path, std::string_view expected_sha1,
    const char* search_root_env = "DRAGON_ROM_DIR",
    std::initializer_list<std::string_view> extensions = {});

// Recursively searches `root` for a regular file whose streaming SHA-1 digest equals
// `expected_sha1_hex` (case-insensitive). Only files whose extension matches `extensions`
// (case-insensitive, with leading dot, e.g. ".nes") are hashed. An empty `extensions`
// span/list hashes every regular file.
std::filesystem::path find_rom_by_sha1(const std::filesystem::path& root,
                                       std::string_view expected_sha1_hex,
                                       std::span<const std::string_view> extensions);

inline std::filesystem::path find_rom_by_sha1(
    const std::filesystem::path& root, std::string_view expected_sha1_hex,
    std::initializer_list<std::string_view> extensions = {}) {
    return find_rom_by_sha1(
        root, expected_sha1_hex,
        std::span<const std::string_view>(extensions.begin(), extensions.size()));
}

// True when DRAGON_REQUIRE_ROMS=1 (or any non-empty, non-"0" value) is set in
// the environment: on the self-hosted/local CI tier, a ROM that fails to
// resolve must fail the test instead of being skipped (spec 003, ADR-007).
bool roms_required() noexcept;

}  // namespace dragon
