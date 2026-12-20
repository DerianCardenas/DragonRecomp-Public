#pragma once

// Small binary serialization helpers shared by the PSP and PS1 Save State v2
// peripheral payloads (HLE threads/sync primitives, GE/GPU registers, audio
// channels, CD-ROM/timers/IRQ state, BIOS HLE events). Kept separate from the
// per-console CPU+memory blob so a truncated/corrupt peripheral section can be
// rejected without touching live state, same guarantee as the base payload.

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace dragon {

class StateWriter {
public:
    void write_bytes(const void* data, size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        buf_.insert(buf_.end(), p, p + n);
    }

    template <typename T>
    void write_pod(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>, "write_pod requires a trivially copyable type");
        write_bytes(&v, sizeof(T));
    }

    void write_u8(uint8_t v) { write_pod(v); }
    void write_bool(bool v) { write_u8(v ? 1U : 0U); }
    void write_u32(uint32_t v) { write_pod(v); }
    void write_i32(int32_t v) { write_pod(v); }
    void write_u64(uint64_t v) { write_pod(v); }
    void write_f32(float v) { write_pod(v); }

    void write_string(const std::string& s) {
        write_u32(static_cast<uint32_t>(s.size()));
        write_bytes(s.data(), s.size());
    }

    void write_blob(const void* data, uint32_t n) {
        write_u32(n);
        write_bytes(data, n);
    }

    const std::vector<uint8_t>& data() const noexcept { return buf_; }

private:
    std::vector<uint8_t> buf_;
};

// Reads back a StateWriter payload. Every accessor is bounds-checked and
// returns false (leaving `out` unspecified) instead of reading past `len`, so
// a truncated buffer fails cleanly rather than crashing or over-reading.
class StateReader {
public:
    StateReader(const uint8_t* data, size_t len) : data_(data), len_(len) {}

    bool read_bytes(void* out, size_t n) {
        if (off_ + n > len_)
            return false;
        std::memcpy(out, data_ + off_, n);
        off_ += n;
        return true;
    }

    template <typename T>
    bool read_pod(T& v) {
        static_assert(std::is_trivially_copyable_v<T>, "read_pod requires a trivially copyable type");
        return read_bytes(&v, sizeof(T));
    }

    bool read_u8(uint8_t& v) { return read_pod(v); }
    bool read_bool(bool& v) {
        uint8_t b = 0;
        if (!read_u8(b))
            return false;
        v = (b != 0U);
        return true;
    }
    bool read_u32(uint32_t& v) { return read_pod(v); }
    bool read_i32(int32_t& v) { return read_pod(v); }
    bool read_u64(uint64_t& v) { return read_pod(v); }
    bool read_f32(float& v) { return read_pod(v); }

    bool read_string(std::string& s) {
        uint32_t n = 0;
        if (!read_u32(n))
            return false;
        if (off_ + n > len_)
            return false;
        s.assign(reinterpret_cast<const char*>(data_ + off_), n);
        off_ += n;
        return true;
    }

    bool read_blob(std::vector<uint8_t>& out) {
        uint32_t n = 0;
        if (!read_u32(n))
            return false;
        if (off_ + n > len_)
            return false;
        out.assign(data_ + off_, data_ + off_ + n);
        off_ += n;
        return true;
    }

    size_t remaining() const noexcept { return len_ - off_; }

private:
    const uint8_t* data_;
    size_t len_;
    size_t off_ = 0;
};

}  // namespace dragon
