#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "dragon/disc_file.h"

namespace dragon::ps1 {

enum class Ps1ImageFormat : uint8_t {
    Unknown = 0,
    PsExe,
    CueBin,
    Bin,
    Iso,
};

struct Ps1IsoEntry {
    std::string path;  // Uppercase normalized path (e.g. "SYSTEM.CNF", "SLUS_012.34")
    uint32_t lba = 0;
    uint32_t size = 0;
    bool is_dir = false;
};

// One track of the disc, from a .cue sheet.
struct Ps1Track {
    bool audio = false;
    uint32_t start_lba = 0;       // INDEX 01
    uint32_t file_start_lba = 0;  // disc LBA of the first sector stored in `file`
    uint32_t file_sectors = 0;    // whole sectors in `file`
    uint32_t sector_size = 2352U;
    std::filesystem::path file;
};

struct LoadedPs1Image {
    Ps1ImageFormat format = Ps1ImageFormat::Unknown;
    std::string title;
    std::string boot_id;  // e.g. SLUS_012.34
    std::string sha1_hex;

    uint32_t initial_pc = 0x80010000U;
    uint32_t initial_gp = 0U;
    uint32_t load_addr = 0x80010000U;
    uint32_t load_size = 0U;
    uint32_t sp_base = 0x801FFFF0U;
    uint32_t sp_offset = 0U;
    std::vector<uint8_t> exe_body;  // Raw program bytes loaded at load_addr

    // Backing disc image for CD-ROM / ISO9660
    std::filesystem::path source_path;
    std::filesystem::path disc_bin_path;
    uint32_t sector_size = 2048U;      // 2048 or 2352
    uint32_t sector_data_offset = 0U;  // 0 for 2048, 24 for Mode 2/2352, 16 for Mode 1/2352
    uint32_t total_sectors = 0U;
    std::vector<Ps1IsoEntry> iso_entries;
    std::vector<Ps1Track> tracks;  // empty unless loaded from a .cue

    // Track files stay open between sector reads; copies of an image share them.
    mutable std::shared_ptr<dragon::DiscFiles> disc_files;
    dragon::DiscFiles& files() const {
        if (!disc_files)
            disc_files = std::make_shared<dragon::DiscFiles>();
        return *disc_files;
    }

    bool has_disc() const noexcept { return !disc_bin_path.empty() && total_sectors > 0U; }
    bool read_sector_2048(uint32_t lba, uint8_t* dst2048) const;
    bool read_disc_file(const Ps1IsoEntry& entry, uint32_t offset, uint8_t* dst, size_t len) const;
    const Ps1IsoEntry* find_iso_entry(const std::string& path) const;
    // Full 2352-byte sector, from whichever track file holds it. Fails for
    // images that only store 2048 bytes per sector.
    bool read_raw_sector(uint32_t lba, uint8_t* dst2352) const;
    // Track numbers are 1-based; a disc without a track table has one data track.
    uint32_t track_count() const noexcept;
    uint32_t track_start(uint32_t number) const noexcept;
    uint32_t track_at(uint32_t lba) const noexcept;
    uint32_t lead_out() const noexcept;
};

// Track table of a .cue sheet. Files outside the sheet's folder are refused and
// parsing stops at the first one that cannot be used.
std::vector<Ps1Track> parse_ps1_cue_tracks(const std::filesystem::path& cue_path);

// Load a PS-X EXE, .cue, .bin, or .iso file.
bool load_ps1_image(const std::filesystem::path& path, LoadedPs1Image& out, std::string& error);

// Load a raw PS-X EXE buffer directly from memory (used by disc extraction & unit tests).
bool load_ps1_exe_buffer(const uint8_t* data, size_t size, LoadedPs1Image& out, std::string& error);

// Fast probe: returns true if a .cue/.bin/.iso/.exe/.psexe looks like a PlayStation 1 image.
bool probe_ps1_image(const std::filesystem::path& path, std::string& out_title,
                     std::string& out_boot_id, std::string& out_sha1);

}  // namespace dragon::ps1
