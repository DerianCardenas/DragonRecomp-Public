#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>

namespace dragon {

struct SaveStateHeader {
    char magic[4] = {'D', 'R', 'S', 'T'};   // Dragon Recomp STate
    char system[4] = {'N', 'O', 'N', 'E'};  // "NES ", "SNES", "GB  "
    uint32_t version = 1;
    uint32_t payload_size = 0;
    uint32_t checksum = 0;  // FNV-1a over the payload bytes (0 = unchecked, for v1 states)

    bool is_valid(std::string_view expected_sys, uint32_t expected_ver = 1) const noexcept {
        if (std::memcmp(magic, "DRST", 4) != 0) {
            return false;
        }
        if (expected_sys.size() == 4 && std::memcmp(system, expected_sys.data(), 4) != 0) {
            return false;
        }
        return version == expected_ver;
    }
};

// FNV-1a 32-bit checksum, used to detect truncated/corrupt save state payloads
// before they are applied to live runtime state.
inline uint32_t fnv1a32(const void* data, size_t len) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < len; ++i) {
        hash ^= bytes[i];
        hash *= 16777619U;
    }
    return hash;
}

inline std::filesystem::path slot_state_path(const std::filesystem::path& rom_path, int slot) {
    std::filesystem::path p = rom_path;
    p.replace_extension("");
    return p.string() + ".state" + std::to_string(slot);
}

}  // namespace dragon
