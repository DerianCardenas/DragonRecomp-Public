#include "ps1/cdrom.h"

#include "ps1/loader.h"

namespace dragon::ps1 {

namespace {
inline uint8_t bcd_to_bin(uint8_t b) noexcept {
    return static_cast<uint8_t>(((b >> 4U) * 10U) + (b & 0x0FU));
}

// PS1 CPU clock (33.8688 MHz) / 75 sectors-per-second at 1x CD speed.
// Reference: psx-spx "CDROM Timings".
constexpr uint32_t kCyclesPerSector1x = 451584U;
constexpr uint32_t kCyclesPerSector2x = 225792U;
}  // namespace

Ps1Cdrom::Ps1Cdrom() : data_buf_(2048U, 0U) {
    reset();
}

void Ps1Cdrom::reset() {
    index_ = 0;
    irq_enable_ = 0;
    irq_flags_ = 0;
    mode_ = 0;
    stat_ = 0x02;
    setloc_lba_ = 0;
    read_lba_ = 0;
    reading_ = false;
    param_fifo_.clear();
    resp_fifo_.clear();
    data_pos_ = data_buf_.size();
}

void Ps1Cdrom::push_response(uint8_t b) noexcept {
    if (resp_fifo_.size() < 16U)
        resp_fifo_.push_back(b);
}

void Ps1Cdrom::trigger_irq(uint8_t code) noexcept {
    irq_flags_ = (irq_flags_ & 0xE0U) | (code & 0x1FU);
}

void Ps1Cdrom::load_current_sector() noexcept {
    if (image_ && image_->has_disc()) {
        image_->read_sector_2048(read_lba_, data_buf_.data());
    } else {
        std::fill(data_buf_.begin(), data_buf_.end(), uint8_t{0});
    }
    data_pos_ = 0U;
    ++read_lba_;
}

uint8_t Ps1Cdrom::read8(uint32_t addr) noexcept {
    const uint32_t port = addr & 3U;
    if (port == 0U) {
        uint8_t status = index_ & 3U;
        if (param_fifo_.empty())
            status |= (1U << 3U);  // PRMEMPT
        if (param_fifo_.size() < 16U)
            status |= (1U << 4U);  // PRMWRDY
        if (!resp_fifo_.empty())
            status |= (1U << 5U);  // RSLRRDY
        if (data_pos_ < data_buf_.size())
            status |= (1U << 6U);  // DRQSTS
        return status;
    }
    if (port == 1U) {
        if (resp_fifo_.empty())
            return 0U;
        const uint8_t v = resp_fifo_.front();
        resp_fifo_.pop_front();
        return v;
    }
    if (port == 2U) {
        if (data_pos_ < data_buf_.size())
            return data_buf_[data_pos_++];
        return 0U;
    }
    if (port == 3U) {
        if (index_ == 0U || index_ == 2U)
            return static_cast<uint8_t>(0xE0U | irq_enable_);
        return static_cast<uint8_t>(0xE0U | (irq_flags_ & 0x1FU));
    }
    return 0U;
}

void Ps1Cdrom::write8(uint32_t addr, uint8_t val) noexcept {
    const uint32_t port = addr & 3U;
    if (port == 0U) {
        index_ = val & 3U;
        return;
    }
    if (port == 1U) {
        if (index_ == 0U)
            execute_command(val);
        return;
    }
    if (port == 2U) {
        if (index_ == 0U) {
            if (param_fifo_.size() < 16U)
                param_fifo_.push_back(val);
        } else if (index_ == 1U) {
            irq_enable_ = val & 0x1FU;
        }
        return;
    }
    if (port == 3U) {
        if (index_ == 0U) {
            if ((val & 0x80U) != 0U && reading_ && data_pos_ >= data_buf_.size()) {
                load_current_sector();
            }
        } else if (index_ == 1U) {
            irq_flags_ &= static_cast<uint8_t>(~(val & 0x1FU));
            if ((val & 0x40U) != 0U)
                param_fifo_.clear();
            // The next sector's INT1 is no longer fired synchronously on
            // ack: step() delivers it once the real per-sector cadence has
            // elapsed (Spec 007 item 3), which this ack just makes eligible
            // by clearing irq_flags_ above.
        }
    }
}

void Ps1Cdrom::step(uint32_t cycles) noexcept {
    if (!reading_)
        return;
    const uint32_t period = ((mode_ & 0x80U) != 0U) ? kCyclesPerSector2x : kCyclesPerSector1x;
    while (cycles > 0U) {
        if (sector_cycles_remaining_ == 0U)
            sector_cycles_remaining_ = period;
        if (cycles < sector_cycles_remaining_) {
            sector_cycles_remaining_ -= cycles;
            return;
        }
        cycles -= sector_cycles_remaining_;
        sector_cycles_remaining_ = 0U;
        // Only deliver the next sector once the previous one has actually
        // been consumed and its INT1 acknowledged -- otherwise keep the
        // countdown at zero so the sector is delivered as soon as the game
        // catches up, matching the pre-existing ack-driven behavior.
        if (data_pos_ >= data_buf_.size() && (irq_flags_ & 7U) == 0U) {
            load_current_sector();
            push_response(stat_);
            trigger_irq(1U);
        }
    }
}

uint32_t Ps1Cdrom::dma_read32() noexcept {
    uint32_t w = 0U;
    for (uint32_t i = 0; i < 4U; ++i) {
        const uint8_t b = (data_pos_ < data_buf_.size()) ? data_buf_[data_pos_++] : 0U;
        w |= static_cast<uint32_t>(b) << (i * 8U);
    }
    return w;
}

void Ps1Cdrom::execute_command(uint8_t cmd) noexcept {
    resp_fifo_.clear();
    switch (cmd) {
        case 0x01:  // Getstat
            push_response(stat_);
            trigger_irq(3U);
            break;
        case 0x02: {  // Setloc(mm, ss, ff) in BCD
            if (param_fifo_.size() >= 3U) {
                const uint32_t mm = bcd_to_bin(param_fifo_[0]);
                const uint32_t ss = bcd_to_bin(param_fifo_[1]);
                const uint32_t ff = bcd_to_bin(param_fifo_[2]);
                const uint32_t total = (mm * 60U + ss) * 75U + ff;
                setloc_lba_ = (total >= 150U) ? (total - 150U) : 0U;
            }
            param_fifo_.clear();
            push_response(stat_);
            trigger_irq(3U);
            break;
        }
        case 0x06:  // ReadN
        case 0x1B:  // ReadS
            read_lba_ = setloc_lba_;
            reading_ = true;
            stat_ = 0x22;  // Motor + Reading
            load_current_sector();
            push_response(stat_);
            trigger_irq(1U);
            break;
        case 0x08:  // Stop
        case 0x09:  // Pause
            reading_ = false;
            stat_ = 0x02;
            push_response(stat_);
            trigger_irq(2U);
            break;
        case 0x0A:  // Init
            reading_ = false;
            mode_ = 0;
            stat_ = 0x02;
            push_response(stat_);
            trigger_irq(2U);
            break;
        case 0x0E:  // Setmode
            if (!param_fifo_.empty()) {
                mode_ = param_fifo_.front();
                param_fifo_.pop_front();
            }
            push_response(stat_);
            trigger_irq(3U);
            break;
        case 0x15:  // SeekL
            read_lba_ = setloc_lba_;
            push_response(stat_);
            trigger_irq(2U);
            break;
        case 0x19:  // Test
            if (!param_fifo_.empty() && param_fifo_.front() == 0x20U) {
                // Version date (YY, MM, DD, Ver)
                push_response(0x95);
                push_response(0x05);
                push_response(0x16);
                push_response(0xC1);
            } else {
                push_response(stat_);
            }
            param_fifo_.clear();
            trigger_irq(3U);
            break;
        case 0x1A:  // GetID
            push_response(0x02);
            push_response(0x00);
            push_response(0x20);
            push_response(0x00);
            push_response('S');
            push_response('C');
            push_response('E');
            push_response('A');
            trigger_irq(2U);
            break;
        default:
            param_fifo_.clear();
            push_response(stat_);
            trigger_irq(3U);
            break;
    }
}

void Ps1Cdrom::save_state(dragon::StateWriter& w) const {
    w.write_u8(index_);
    w.write_u8(irq_enable_);
    w.write_u8(irq_flags_);
    w.write_u8(mode_);
    w.write_u8(stat_);
    w.write_u32(setloc_lba_);
    w.write_u32(read_lba_);
    w.write_bool(reading_);

    w.write_u32(static_cast<uint32_t>(param_fifo_.size()));
    for (uint8_t b : param_fifo_)
        w.write_u8(b);
    w.write_u32(static_cast<uint32_t>(resp_fifo_.size()));
    for (uint8_t b : resp_fifo_)
        w.write_u8(b);
    w.write_blob(data_buf_.data(), static_cast<uint32_t>(data_buf_.size()));
    w.write_u64(static_cast<uint64_t>(data_pos_));
    w.write_u32(sector_cycles_remaining_);
}

bool Ps1Cdrom::load_state(dragon::StateReader& r) {
    uint8_t index = 0, irq_enable = 0, irq_flags = 0, mode = 0, stat = 0;
    uint32_t setloc_lba = 0, read_lba = 0;
    bool reading = false;
    if (!r.read_u8(index) || !r.read_u8(irq_enable) || !r.read_u8(irq_flags) ||
        !r.read_u8(mode) || !r.read_u8(stat) || !r.read_u32(setloc_lba) ||
        !r.read_u32(read_lba) || !r.read_bool(reading))
        return false;

    uint32_t param_count = 0;
    if (!r.read_u32(param_count))
        return false;
    std::deque<uint8_t> param_fifo;
    for (uint32_t i = 0; i < param_count; ++i) {
        uint8_t b = 0;
        if (!r.read_u8(b))
            return false;
        param_fifo.push_back(b);
    }
    uint32_t resp_count = 0;
    if (!r.read_u32(resp_count))
        return false;
    std::deque<uint8_t> resp_fifo;
    for (uint32_t i = 0; i < resp_count; ++i) {
        uint8_t b = 0;
        if (!r.read_u8(b))
            return false;
        resp_fifo.push_back(b);
    }
    std::vector<uint8_t> data_buf;
    uint64_t data_pos = 0;
    if (!r.read_blob(data_buf) || !r.read_u64(data_pos))
        return false;
    uint32_t sector_cycles_remaining = 0;
    if (!r.read_u32(sector_cycles_remaining))
        return false;

    index_ = index;
    irq_enable_ = irq_enable;
    irq_flags_ = irq_flags;
    mode_ = mode;
    stat_ = stat;
    setloc_lba_ = setloc_lba;
    read_lba_ = read_lba;
    reading_ = reading;
    param_fifo_ = std::move(param_fifo);
    resp_fifo_ = std::move(resp_fifo);
    data_buf_ = std::move(data_buf);
    data_pos_ = static_cast<size_t>(data_pos);
    sector_cycles_remaining_ = sector_cycles_remaining;
    return true;
}

}  // namespace dragon::ps1
