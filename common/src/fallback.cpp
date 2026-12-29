#include "dragon/fallback.h"

#include <algorithm>
#include <cstdio>

namespace dragon {

namespace {

bool parse_hex(std::string_view text, uint32_t& out) noexcept {
    if (!text.empty() && text.front() == '$') {
        text.remove_prefix(1);
    }
    if (text.empty() || text.size() > 8U) {
        return false;
    }
    uint32_t value = 0;
    for (const char c : text) {
        uint32_t digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<uint32_t>(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<uint32_t>(c - 'A') + 10U;
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<uint32_t>(c - 'a') + 10U;
        } else {
            return false;
        }
        value = (value << 4U) | digit;
    }
    out = value;
    return true;
}

}  // namespace

size_t format_fallback(char* out, size_t size, const FallbackRecord& rec) noexcept {
    if (size == 0U) {
        return 0U;
    }
    int n = 0;
    if (rec.bank >= 0) {
        n = std::snprintf(out, size, "FALLBACK bank=%02X addr=$%04X from=$%04X",
                          static_cast<unsigned>(rec.bank), static_cast<unsigned>(rec.addr),
                          static_cast<unsigned>(rec.from));
    } else {
        n = std::snprintf(out, size, "FALLBACK addr=$%08X from=$%08X",
                          static_cast<unsigned>(rec.addr), static_cast<unsigned>(rec.from));
    }
    if (n < 0) {
        out[0] = '\0';
        return 0U;
    }
    size_t len = std::min(static_cast<size_t>(n), size - 1U);
    if (rec.mode >= 0 && len < size - 1U) {
        const int m =
            std::snprintf(out + len, size - len, " mode=%02X", static_cast<unsigned>(rec.mode));
        if (m > 0) {
            len = std::min(len + static_cast<size_t>(m), size - 1U);
        }
    }
    return len;
}

void print_fallback(const FallbackRecord& rec) noexcept {
    char line[kFallbackLineMax];
    format_fallback(line, sizeof(line), rec);
    std::fprintf(stderr, "%s\n", line);
    std::fflush(stderr);
}

bool parse_fallback(std::string_view line, FallbackRecord& out) noexcept {
    constexpr std::string_view kTag = "FALLBACK ";
    const size_t tag = line.find(kTag);
    if (tag == std::string_view::npos) {
        return false;
    }
    line.remove_prefix(tag + kTag.size());

    FallbackRecord rec;
    bool have_addr = false;
    while (!line.empty()) {
        const size_t end = line.find_first_of(" \r\n");
        const std::string_view token = line.substr(0, end);
        line.remove_prefix(end == std::string_view::npos ? line.size() : end + 1U);

        const size_t eq = token.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = token.substr(0, eq);
        std::string_view value = token.substr(eq + 1U);
        uint32_t number = 0;

        if (key == "addr") {
            const size_t colon = value.find(':');
            if (colon != std::string_view::npos) {
                uint32_t bank = 0;
                if (!parse_hex(value.substr(0, colon), bank) || bank > 0xFFU) {
                    return false;
                }
                rec.bank = static_cast<int32_t>(bank);
                value.remove_prefix(colon + 1U);
            }
            if (!parse_hex(value, number)) {
                return false;
            }
            rec.addr = number;
            have_addr = true;
        } else if (key == "from" || key == "bank" || key == "mode") {
            if (!parse_hex(value, number)) {
                return false;
            }
            if (key == "from") {
                rec.from = number;
            } else if (number > 0xFFU) {
                return false;
            } else if (key == "bank") {
                rec.bank = static_cast<int32_t>(number);
            } else {
                rec.mode = static_cast<int32_t>(number);
            }
        }
    }

    if (!have_addr) {
        return false;
    }
    out = rec;
    return true;
}

FallbackLog::FallbackLog() : slots_(kSlots, 0U) {}

bool FallbackLog::insert(uint32_t addr, int32_t bank, int32_t mode) noexcept {
    // Bit 63 marks an occupied slot, so the all-zero target is representable.
    const uint64_t key = (1ULL << 63U) | (static_cast<uint64_t>(addr) << 16U) |
                         (static_cast<uint64_t>(static_cast<uint8_t>(bank + 1)) << 8U) |
                         static_cast<uint64_t>(static_cast<uint8_t>(mode + 1));
    uint32_t index = static_cast<uint32_t>((key * 0x9E3779B97F4A7C15ULL) >> 32U) & (kSlots - 1U);
    while (slots_[index] != 0U) {
        if (slots_[index] == key) {
            return false;
        }
        index = (index + 1U) & (kSlots - 1U);
    }
    if (count_ >= kMaxEntries) {
        return false;
    }
    slots_[index] = key;
    ++count_;
    return true;
}

void FallbackLog::reset() noexcept {
    std::fill(slots_.begin(), slots_.end(), 0U);
    count_ = 0;
}

}  // namespace dragon
