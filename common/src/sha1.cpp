#include "dragon/sha1.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>

namespace dragon {

namespace {

constexpr uint32_t rotl32(uint32_t value, unsigned int count) {
    return (value << count) | (value >> (32U - count));
}

void process_block(const uint8_t block[64], uint32_t state[5]) noexcept {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24U) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16U) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8U) |
               (static_cast<uint32_t>(block[i * 4 + 3]));
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1U);
    }

    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];

    for (int i = 0; i < 80; ++i) {
        uint32_t f = 0;
        uint32_t k = 0;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999U;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1U;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCU;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6U;
        }
        uint32_t temp = rotl32(a, 5U) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30U);
        b = a;
        a = temp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

}  // namespace

Sha1Hasher::Sha1Hasher() noexcept {
    reset();
}

void Sha1Hasher::reset() noexcept {
    state_[0] = 0x67452301U;
    state_[1] = 0xEFCDAB89U;
    state_[2] = 0x98BADCFEU;
    state_[3] = 0x10325476U;
    state_[4] = 0xC3D2E1F0U;
    std::memset(buffer_, 0, sizeof(buffer_));
    buffer_len_ = 0;
    total_bytes_ = 0;
}

void Sha1Hasher::update(const uint8_t* data, size_t len) noexcept {
    if (!data || len == 0U) {
        return;
    }
    total_bytes_ += static_cast<uint64_t>(len);
    size_t offset = 0;

    if (buffer_len_ > 0U) {
        const size_t take = std::min<size_t>(64U - buffer_len_, len);
        std::memcpy(buffer_ + buffer_len_, data, take);
        buffer_len_ += take;
        offset += take;
        if (buffer_len_ == 64U) {
            process_block(buffer_, state_);
            buffer_len_ = 0;
        }
    }

    while (offset + 64U <= len) {
        process_block(data + offset, state_);
        offset += 64U;
    }

    const size_t rem = len - offset;
    if (rem > 0U) {
        std::memcpy(buffer_, data + offset, rem);
        buffer_len_ = rem;
    }
}

std::string Sha1Hasher::finalize_hex() const {
    uint32_t final_state[5] = {
        state_[0], state_[1], state_[2], state_[3], state_[4],
    };

    uint8_t tail[128];
    std::memset(tail, 0, sizeof(tail));
    if (buffer_len_ > 0U) {
        std::memcpy(tail, buffer_, buffer_len_);
    }
    tail[buffer_len_] = 0x80U;

    const size_t pad_blocks = (buffer_len_ >= 56U) ? 2U : 1U;
    const uint64_t bit_len = total_bytes_ * 8ULL;
    const size_t len_offset = pad_blocks * 64U - 8U;
    for (int i = 0; i < 8; ++i) {
        tail[len_offset + static_cast<size_t>(i)] =
            static_cast<uint8_t>((bit_len >> ((7 - i) * 8)) & 0xFFU);
    }

    process_block(tail, final_state);
    if (pad_blocks == 2U) {
        process_block(tail + 64, final_state);
    }

    char hex[41];
    std::snprintf(hex, sizeof(hex), "%08x%08x%08x%08x%08x", final_state[0], final_state[1],
                  final_state[2], final_state[3], final_state[4]);
    return std::string(hex, 40);
}

std::string sha1_hex(std::span<const uint8_t> data) {
    Sha1Hasher hasher;
    hasher.update(data);
    return hasher.finalize_hex();
}

std::string sha1_file_hex(const std::filesystem::path& path, uint64_t skip_offset) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec) || ec) {
        return {};
    }
    const uint64_t fsize = std::filesystem::file_size(path, ec);
    if (ec || skip_offset > fsize) {
        return {};
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    if (skip_offset > 0U) {
        file.seekg(static_cast<std::streamoff>(skip_offset), std::ios::beg);
        if (!file) {
            return {};
        }
    }

    static constexpr size_t kChunkSize = 64U * 1024U;
    std::array<uint8_t, kChunkSize> chunk{};
    Sha1Hasher hasher;
    while (file) {
        file.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        const std::streamsize got = file.gcount();
        if (got > 0) {
            hasher.update(chunk.data(), static_cast<size_t>(got));
        }
    }
    if (!file.eof() && file.bad()) {
        return {};
    }
    return hasher.finalize_hex();
}

}  // namespace dragon
