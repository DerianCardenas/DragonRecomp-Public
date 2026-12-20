#include "dragon/rom_locator.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <string>
#include <system_error>

#include "dragon/sha1.h"

namespace dragon {

namespace {

constexpr std::array<std::string_view, 24> kAllRomExtensions = {
    ".nes",  ".sfc", ".smc", ".gb",  ".gbc", ".gba",   ".agb", ".sms",
    ".gg",   ".pce", ".sgx", ".md",  ".bin", ".gen",   ".smd", ".nds",
    ".iso",  ".cso", ".pbp", ".elf", ".prx", ".cue",   ".psexe", ".psx",
};

std::string to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool extension_allowed(const std::filesystem::path& path,
                       std::span<const std::string_view> extensions, std::string& out_lower_ext) {
    out_lower_ext = to_lower(path.extension().string());
    if (extensions.empty()) {
        return true;
    }
    for (const std::string_view allowed : extensions) {
        if (out_lower_ext == to_lower(allowed)) {
            return true;
        }
    }
    return false;
}

uint64_t copier_header_skip(std::string_view lower_ext, uint64_t file_size) noexcept {
    if ((lower_ext == ".sfc" || lower_ext == ".smc") && file_size > 512ULL) {
        if ((file_size % 1024ULL) == 512ULL) {
            return 512ULL;
        }
        if (file_size >= 0x8400ULL && (file_size % 0x8000ULL) == 1024ULL) {
            return 1024ULL;
        }
    } else if ((lower_ext == ".sms" || lower_ext == ".gg") && file_size > 512ULL &&
               (file_size % 16384ULL) == 512ULL) {
        return 512ULL;
    } else if ((lower_ext == ".pce" || lower_ext == ".sgx") && file_size >= 8192ULL + 512ULL &&
               (file_size % 8192ULL) == 512ULL) {
        return 512ULL;
    }
    return 0ULL;
}

}  // namespace

std::span<const std::string_view> all_rom_extensions() noexcept {
    return std::span<const std::string_view>(kAllRomExtensions);
}

std::filesystem::path find_rom_by_sha1(const std::filesystem::path& root,
                                       std::string_view expected_sha1_hex,
                                       std::span<const std::string_view> extensions) {
    if (expected_sha1_hex.empty()) {
        return {};
    }
    std::error_code ec;
    if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
        return {};
    }

    const std::string expected_lower = to_lower(expected_sha1_hex);

    std::filesystem::recursive_directory_iterator it(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end && !ec; it.increment(ec)) {
        const std::filesystem::directory_entry& entry = *it;
        std::error_code status_ec;
        if (!entry.is_regular_file(status_ec) || status_ec) {
            continue;
        }
        const std::filesystem::path& candidate = entry.path();
        std::string lower_ext;
        if (!extension_allowed(candidate, extensions, lower_ext)) {
            continue;
        }

        const uint64_t fsize = entry.file_size(status_ec);
        if (status_ec || fsize == 0ULL) {
            continue;
        }

        const std::string full_digest = sha1_file_hex(candidate);
        if (!full_digest.empty() && full_digest == expected_lower) {
            return candidate;
        }

        const uint64_t skip = copier_header_skip(lower_ext, fsize);
        if (skip > 0ULL) {
            const std::string stripped_digest = sha1_file_hex(candidate, skip);
            if (!stripped_digest.empty() && stripped_digest == expected_lower) {
                return candidate;
            }
        }
    }
    return {};
}

std::filesystem::path resolve_rom_path(const std::filesystem::path& declared_path,
                                       std::string_view expected_sha1,
                                       const char* search_root_env,
                                       std::initializer_list<std::string_view> extensions) {
    std::error_code ec;
    if (!declared_path.empty() && std::filesystem::exists(declared_path, ec)) {
        return declared_path;
    }

    std::filesystem::path search_root = "roms";
    if (search_root_env != nullptr) {
        if (const char* env_value = std::getenv(search_root_env);
            env_value != nullptr && env_value[0] != '\0') {
            search_root = env_value;
        }
    }

    const std::span<const std::string_view> ext_span =
        (extensions.size() > 0U)
            ? std::span<const std::string_view>(extensions.begin(), extensions.size())
            : all_rom_extensions();
    return find_rom_by_sha1(search_root, expected_sha1, ext_span);
}

bool roms_required() noexcept {
    const char* value = std::getenv("DRAGON_REQUIRE_ROMS");
    if (value == nullptr || value[0] == '\0') {
        return false;
    }
    return !(value[0] == '0' && value[1] == '\0');
}

}  // namespace dragon
