#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

namespace dragon {

// Incremental streaming SHA-1 hasher operating in O(1) memory.
class Sha1Hasher {
public:
    Sha1Hasher() noexcept;

    void reset() noexcept;
    void update(const uint8_t* data, size_t len) noexcept;
    void update(std::span<const uint8_t> data) noexcept { update(data.data(), data.size()); }

    // Finalizes a copy of the running state and returns the 40-char lowercase hexadecimal digest.
    std::string finalize_hex() const;

private:
    uint32_t state_[5]{};
    uint8_t buffer_[64]{};
    size_t buffer_len_ = 0;
    uint64_t total_bytes_ = 0;
};

// Computes the lowercase 40-character hexadecimal SHA-1 digest of `data`.
std::string sha1_hex(std::span<const uint8_t> data);

// Streams `path` starting at `skip_offset` in fixed 64 KiB chunks (O(1) RAM) and returns its
// 40-char lowercase hexadecimal SHA-1 digest, or an empty string if the file cannot be read.
std::string sha1_file_hex(const std::filesystem::path& path, uint64_t skip_offset = 0);

}  // namespace dragon
