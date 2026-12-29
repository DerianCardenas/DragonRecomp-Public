#pragma once

// Persistent game library for DragonRecomp Studio (plan: plan-studio-library-ui).
//
// Stores one entry per ROM, keyed by SHA-1, in a single `library.toml`. It holds
// only metadata (title, platform, mode, playtime, cover *path*, per-game
// settings). It never stores ROM bytes nor cover images: covers live as files
// in the user's own profile directory and are never distributed with the
// project.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "studio/rom_detector.h"

namespace dragon::studio {

enum class GameMode { Unknown, Native, Interpreter };

struct GameSettings {
    bool fullscreen = false;
    bool crt_filter = false;
    std::string scale = "int";  // "int" | "smooth"
    int volume = 100;           // 0..100
};

struct GameEntry {
    std::string sha1;
    std::string title;
    std::string platform;  // "nes" | "snes" | "gb" | "gbc" | "gba"
    std::filesystem::path rom_path;
    std::filesystem::path package_dir;
    std::filesystem::path executable_linux;
    std::filesystem::path executable_windows;
    GameMode mode = GameMode::Unknown;
    int64_t playtime_s = 0;
    int64_t last_played = 0;  // unix seconds, 0 = never
    std::filesystem::path cover_path;
    GameSettings settings;
    // Runtime-only cache of resolve_host_executable(), empty when there is no
    // binary for this host; not saved. See GameLibrary::refresh_status().
    std::filesystem::path host_executable;

    bool is_ready() const noexcept { return !host_executable.empty(); }
    bool is_portable() const noexcept {
        return !package_dir.empty() || !executable_linux.empty() || !executable_windows.empty();
    }
};

struct PortableInspection {
    std::filesystem::path package_dir;
    std::filesystem::path executable_linux;
    std::filesystem::path executable_windows;
    std::filesystem::path found_rom_path;
    RomInfo rom_info;
    std::string hinted_sha1;
    std::string hinted_title;
    RomPlatform hinted_platform = RomPlatform::Unknown;

    bool has_executable() const noexcept {
        return !executable_linux.empty() || !executable_windows.empty();
    }
    bool has_valid_rom() const noexcept { return rom_info.is_valid(); }
};

// Platform <-> string used in library.toml and for shelf grouping.
std::string platform_key(RomPlatform p);
const char* game_mode_key(GameMode m);
GameMode game_mode_from_key(const std::string& s);

class GameLibrary {
public:
    explicit GameLibrary(std::filesystem::path file) : file_(std::move(file)) {}

    // %APPDATA%/DragonRecomp/library.toml (Windows) or the XDG equivalent.
    static std::filesystem::path default_path();

    // Loads the file if present. A missing file is not an error (empty library);
    // a malformed one returns false and leaves the library empty.
    bool load();
    bool save() const;

    // Adds (or refreshes the path/title of) the game identified by `info.sha1`.
    // Returns nullptr if `info` is not a valid ROM.
    GameEntry* add_rom(const RomInfo& info);

    // Registers or updates an exported/imported portable game package.
    GameEntry* add_portable(const RomInfo& info, const std::filesystem::path& package_dir,
                            const std::filesystem::path& exec_linux,
                            const std::filesystem::path& exec_windows,
                            GameMode mode = GameMode::Native);

    // Registers a manually configured portable game when no ROM was found in `roms/`.
    GameEntry* add_manual_portable(const std::string& title, const std::string& platform_str,
                                   const std::filesystem::path& package_dir,
                                   const std::filesystem::path& exec_linux,
                                   const std::filesystem::path& exec_windows,
                                   const std::filesystem::path& rom_path = {},
                                   const std::string& sha1_hint = {});

    // Inspects a portable folder for executables, metadata hints, and `roms/` contents.
    static PortableInspection inspect_portable_folder(const std::filesystem::path& folder_path);

    // Resolves the executable path appropriate for the current host OS (Linux or Windows).
    static std::filesystem::path resolve_host_executable(const GameEntry& entry);

    // Looks on disk for every entry's host executable. load() and the add_*
    // functions do it themselves; call it when files may have changed outside.
    void refresh_status();
    void refresh_status(const std::string& sha1);

    bool remove(const std::string& sha1);
    GameEntry* find(const std::string& sha1);
    const GameEntry* find(const std::string& sha1) const;

    void touch_played(const std::string& sha1, int64_t seconds_played, int64_t now_unix);
    void set_mode(const std::string& sha1, GameMode mode);
    void set_cover(const std::string& sha1, const std::filesystem::path& cover);

    // If the stored ROM path no longer exists, searches `search_root` for a file
    // with the same SHA-1 and updates the entry. Returns true if the ROM is
    // reachable afterwards.
    bool relocate_rom(const std::string& sha1, const std::filesystem::path& search_root);

    const std::vector<GameEntry>& entries() const noexcept { return entries_; }

    // Entries of one platform key, sorted by title (case-insensitive) for shelves.
    std::vector<const GameEntry*> shelf(const std::string& platform) const;
    // Most recently played entry, or nullptr when nothing was ever played.
    const GameEntry* last_played() const;

    const std::filesystem::path& file() const noexcept { return file_; }

private:
    std::filesystem::path file_;
    std::vector<GameEntry> entries_;
};

}  // namespace dragon::studio
