#include "ps1/cdrom.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "ps1/loader.h"
#include "ps1/spu.h"

namespace dragon::ps1 {

namespace {

inline uint8_t bcd_to_bin(uint8_t b) noexcept {
    return static_cast<uint8_t>(((b >> 4U) * 10U) + (b & 0x0FU));
}

inline uint8_t bin_to_bcd(uint32_t v) noexcept {
    return static_cast<uint8_t>((((v / 10U) % 10U) << 4U) | (v % 10U));
}

struct Msf {
    uint8_t mm, ss, ff;  // BCD
};

// Frame counts as BCD minutes/seconds/frames. Absolute disc positions add the
// two-second lead-in, so LBA 0 is 00:02:00.
inline Msf to_msf(uint32_t frames) noexcept {
    return {bin_to_bcd(frames / 4500U), bin_to_bcd((frames / 75U) % 60U), bin_to_bcd(frames % 75U)};
}

// Status bits
constexpr uint8_t kStatMotor = 0x02;
constexpr uint8_t kStatRead = 0x20;
constexpr uint8_t kStatPlay = 0x80;

// Setmode bits
constexpr uint8_t kModeAutoPause = 0x02;
constexpr uint8_t kModeReport = 0x04;
constexpr uint8_t kModeXaFilter = 0x08;
constexpr uint8_t kModeWholeSector = 0x20;
constexpr uint8_t kModeXaAdpcm = 0x40;
constexpr uint8_t kModeDoubleSpeed = 0x80;

// Second-response delays in CPU cycles, from the averages in psx-spx.
constexpr uint32_t kDelayShort = 7000U;
constexpr uint32_t kDelayInit = 81000U;
constexpr uint32_t kDelayGetId = 18900U;
constexpr uint32_t kDelaySeek = 200000U;
constexpr uint32_t kDelayPause1x = 2168860U;
constexpr uint32_t kDelayPause2x = 1097107U;
constexpr uint32_t kDelayStop = 13830000U;

constexpr size_t kRawSector = 2352U;
constexpr size_t kWholeSector = 2340U;  // everything after the 12-byte sync
constexpr size_t kCddaFrames = kRawSector / 4U;

}  // namespace

Ps1Cdrom::Ps1Cdrom() : data_buf_(2048U, 0U) {
    reset();
}

void Ps1Cdrom::reset() {
    index_ = 0;
    irq_enable_ = 0;
    irq_flags_ = 0;
    mode_ = 0;
    stat_ = kStatMotor;
    setloc_lba_ = 0;
    setloc_pending_ = false;
    read_lba_ = 0;
    reading_ = false;
    playing_ = false;
    muted_ = false;
    filter_file_ = 0;
    filter_channel_ = 0;
    play_track_end_ = 0;
    last_header_ = {};
    volume_ = {0x80, 0x00, 0x80, 0x00};
    volume_pending_ = volume_;
    xa_history_ = {};
    xa_phase_ = 0;
    pending_.clear();
    param_fifo_.clear();
    resp_fifo_.clear();
    data_buf_.assign(2048U, 0U);
    data_pos_ = data_buf_.size();
    sector_cycles_remaining_ = 0;
}

void Ps1Cdrom::push_response(uint8_t b) noexcept {
    if (resp_fifo_.size() < 16U)
        resp_fifo_.push_back(b);
}

void Ps1Cdrom::trigger_irq(uint8_t code) noexcept {
    irq_flags_ = (irq_flags_ & 0xE0U) | (code & 0x1FU);
}

void Ps1Cdrom::acknowledge(std::initializer_list<uint8_t> bytes) noexcept {
    for (uint8_t b : bytes)
        push_response(b);
    trigger_irq(3U);
}

void Ps1Cdrom::queue_response(uint8_t irq, std::initializer_list<uint8_t> bytes,
                              uint32_t delay) noexcept {
    Response r;
    r.irq = irq;
    r.delay = delay;
    for (uint8_t b : bytes) {
        if (r.length < r.bytes.size())
            r.bytes[r.length++] = b;
    }
    pending_.push_back(r);
}

void Ps1Cdrom::fail(uint8_t error) noexcept {
    push_response(static_cast<uint8_t>(stat_ | 0x01U));
    push_response(error);
    trigger_irq(5U);
}

uint32_t Ps1Cdrom::sector_period() const noexcept {
    // CD-DA always plays at single speed here, so the audio is not sped up.
    return (!playing_ && (mode_ & kModeDoubleSpeed) != 0U) ? kCyclesPerSector2x
                                                           : kCyclesPerSector1x;
}

void Ps1Cdrom::stop_drive() noexcept {
    reading_ = false;
    playing_ = false;
    stat_ = kStatMotor;
    sector_cycles_remaining_ = 0;
}

void Ps1Cdrom::send_audio(int16_t* stereo, size_t frames) noexcept {
    if (spu_ == nullptr || muted_) {
        return;
    }
    for (size_t i = 0; i < frames; ++i) {
        const int32_t l = stereo[i * 2U];
        const int32_t r = stereo[i * 2U + 1U];
        const int32_t out_l = (l * volume_[0] + r * volume_[3]) >> 7;
        const int32_t out_r = (r * volume_[2] + l * volume_[1]) >> 7;
        stereo[i * 2U] = static_cast<int16_t>(std::clamp(out_l, -32768, 32767));
        stereo[i * 2U + 1U] = static_cast<int16_t>(std::clamp(out_r, -32768, 32767));
    }
    spu_->push_cd_audio(stereo, frames);
}

void Ps1Cdrom::play_cdda_sector() noexcept {
    std::array<uint8_t, kRawSector> raw{};
    if (image_ == nullptr || !image_->read_raw_sector(read_lba_, raw.data())) {
        stop_drive();
        queue_response(4U, {stat_}, 0U);  // end of disc
        return;
    }
    audio_out_.resize(kCddaFrames * 2U);
    int32_t peak = 0;
    for (size_t i = 0; i < kCddaFrames * 2U; ++i) {
        const auto sample = static_cast<int16_t>(raw[i * 2U] | (raw[i * 2U + 1U] << 8U));
        audio_out_[i] = sample;
        peak = std::max(peak, std::min(32767, std::abs(static_cast<int32_t>(sample))));
    }
    send_audio(audio_out_.data(), kCddaFrames);

    const uint32_t absolute = read_lba_ + 150U;
    ++read_lba_;
    if ((mode_ & kModeAutoPause) != 0U && play_track_end_ != 0U && read_lba_ >= play_track_end_) {
        stop_drive();
        queue_response(4U, {stat_}, 0U);
        return;
    }
    // Report every 10 frames: absolute position and track-relative in turn.
    if ((mode_ & kModeReport) != 0U && (absolute % 75U) % 10U == 0U) {
        const uint32_t track = image_->track_at(absolute - 150U);
        const bool relative = ((absolute % 75U) / 10U) % 2U == 1U;
        const Msf at = to_msf(relative ? absolute - 150U - image_->track_start(track) : absolute);
        const uint8_t seconds = relative ? static_cast<uint8_t>(at.ss | 0x80U) : at.ss;
        queue_response(1U,
                       {stat_, bin_to_bcd(track), 0x01U, at.mm, seconds, at.ff,
                        static_cast<uint8_t>(peak & 0xFF), static_cast<uint8_t>(peak >> 8)},
                       0U);
    }
}

// CD-XA ADPCM: 18 sound groups of 128 bytes, each with 16 header bytes and 28
// words of samples. https://psx-spx.consoledev.net/cdromformat/
void Ps1Cdrom::play_xa_sector(const uint8_t* raw) noexcept {
    const uint8_t coding = raw[19];
    const bool stereo = (coding & 0x03U) == 1U;
    const bool half_rate = (coding & 0x04U) != 0U;  // 18900 instead of 37800 Hz
    const bool wide = (coding & 0x30U) == 0x10U;    // 8-bit samples
    const uint32_t units = wide ? 4U : 8U;
    static constexpr int32_t kPos[4] = {0, 60, 115, 98};
    static constexpr int32_t kNeg[4] = {0, 0, -52, -55};

    // Decoded samples per channel, interleaved L/R (mono is duplicated).
    xa_pcm_.clear();
    std::array<std::array<int16_t, 28>, 2> unit_pcm{};
    for (uint32_t g = 0; g < 18U; ++g) {
        const uint8_t* group = raw + 24U + g * 128U;
        for (uint32_t unit = 0; unit < units; ++unit) {
            const uint32_t channel = stereo ? (unit & 1U) : 0U;
            const uint8_t header = group[4U + unit];
            const uint32_t range = header & 0x0FU;
            const uint32_t filter = (header >> 4U) & 0x03U;
            auto& history = xa_history_[channel];
            for (uint32_t i = 0; i < 28U; ++i) {
                int32_t sample = 0;
                if (wide) {
                    const auto t = static_cast<int8_t>(group[16U + i * 4U + unit]);
                    sample = static_cast<int32_t>(t) * (1 << (8U - std::min(range, 8U)));
                } else {
                    const uint8_t byte = group[16U + i * 4U + unit / 2U];
                    int32_t t = (unit & 1U) != 0U ? (byte >> 4U) : (byte & 0x0FU);
                    if (t >= 8)
                        t -= 16;
                    sample = t * (1 << (12U - (range > 12U ? 9U : range)));
                }
                sample += (history[0] * kPos[filter] + history[1] * kNeg[filter] + 32) / 64;
                sample = std::clamp(sample, -32768, 32767);
                history[1] = history[0];
                history[0] = sample;
                unit_pcm[channel][i] = static_cast<int16_t>(sample);
            }
            // Stereo units come in L/R pairs; emit once the right half is done.
            if (!stereo || channel == 1U) {
                for (uint32_t i = 0; i < 28U; ++i) {
                    xa_pcm_.push_back(unit_pcm[0][i]);
                    xa_pcm_.push_back(unit_pcm[stereo ? 1U : 0U][i]);
                }
            }
        }
    }

    // Linear resampling to 44100 Hz (the hardware uses a zigzag filter).
    const uint32_t step = half_rate ? 3U : 6U;  // input samples per output, in sevenths
    const size_t frames = xa_pcm_.size() / 2U;
    audio_out_.clear();
    for (; xa_phase_ / 7U < frames; xa_phase_ += step) {
        const size_t i = xa_phase_ / 7U;
        const size_t next = std::min(i + 1U, frames - 1U);
        const int32_t frac = static_cast<int32_t>(xa_phase_ % 7U);
        for (size_t c = 0; c < 2U; ++c) {
            const int32_t a = xa_pcm_[i * 2U + c];
            const int32_t b = xa_pcm_[next * 2U + c];
            audio_out_.push_back(static_cast<int16_t>(a + (b - a) * frac / 7));
        }
    }
    xa_phase_ -= static_cast<uint32_t>(frames) * 7U;
    send_audio(audio_out_.data(), audio_out_.size() / 2U);
}

// One sector period elapsed while reading.
void Ps1Cdrom::deliver_sector() noexcept {
    std::array<uint8_t, kRawSector> raw{};
    const bool have_raw = image_ != nullptr && image_->read_raw_sector(read_lba_, raw.data());
    if (have_raw && (mode_ & kModeXaAdpcm) != 0U && (raw[18] & 0x44U) == 0x44U) {
        // Real-time audio goes to the SPU and never reaches the CPU.
        const bool wanted = (mode_ & kModeXaFilter) == 0U ||
                            (raw[16] == filter_file_ && raw[17] == filter_channel_);
        if (wanted) {
            std::memcpy(last_header_.data(), raw.data() + 12U, last_header_.size());
            play_xa_sector(raw.data());
        }
        ++read_lba_;
        return;
    }

    // A data sector waits for the previous interrupt to be acknowledged. Unread
    // bytes of the previous sector are then overwritten, as on the drive.
    if ((irq_flags_ & 7U) != 0U) {
        return;
    }
    if (have_raw) {
        std::memcpy(last_header_.data(), raw.data() + 12U, last_header_.size());
    }
    if ((mode_ & kModeWholeSector) != 0U && have_raw) {
        data_buf_.assign(raw.begin() + 12, raw.begin() + 12 + kWholeSector);
    } else {
        data_buf_.assign(2048U, 0U);
        if (image_ != nullptr && image_->has_disc()) {
            image_->read_sector_2048(read_lba_, data_buf_.data());
        }
    }
    data_pos_ = 0U;
    ++read_lba_;
    resp_fifo_.clear();
    push_response(stat_);
    trigger_irq(1U);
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
        else if (index_ == 3U)
            volume_pending_[2] = val;  // R->R
        return;
    }
    if (port == 2U) {
        if (index_ == 0U) {
            if (param_fifo_.size() < 16U)
                param_fifo_.push_back(val);
        } else if (index_ == 1U) {
            irq_enable_ = val & 0x1FU;
        } else if (index_ == 2U) {
            volume_pending_[0] = val;  // L->L
        } else {
            volume_pending_[3] = val;  // R->L
        }
        return;
    }
    if (index_ == 1U) {
        irq_flags_ &= static_cast<uint8_t>(~(val & 0x1FU));
        if ((val & 0x40U) != 0U)
            param_fifo_.clear();
    } else if (index_ == 2U) {
        volume_pending_[1] = val;  // L->R
    } else if (index_ == 3U && (val & 0x20U) != 0U) {
        volume_ = volume_pending_;
    }
}

void Ps1Cdrom::step(uint32_t cycles) noexcept {
    // Queued second responses and play reports.
    if (!pending_.empty()) {
        Response& next = pending_.front();
        next.delay -= std::min(next.delay, cycles);
        if (next.delay == 0U && (irq_flags_ & 7U) == 0U) {
            resp_fifo_.clear();
            for (uint8_t i = 0; i < next.length; ++i)
                push_response(next.bytes[i]);
            trigger_irq(next.irq);
            pending_.pop_front();
        }
        if (!drive_active())
            return;
    }

    while (cycles > 0U && drive_active()) {
        if (sector_cycles_remaining_ == 0U)
            sector_cycles_remaining_ = sector_period();
        if (cycles < sector_cycles_remaining_) {
            sector_cycles_remaining_ -= cycles;
            return;
        }
        cycles -= sector_cycles_remaining_;
        sector_cycles_remaining_ = 0U;
        if (playing_) {
            play_cdda_sector();
            // A report nobody acknowledged is replaced by the next one.
            while (pending_.size() > 4U)
                pending_.pop_front();
        } else {
            deliver_sector();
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
    pending_.clear();
    const auto param = [this](size_t i) noexcept -> uint8_t {
        return i < param_fifo_.size() ? param_fifo_[i] : 0U;
    };

    switch (cmd) {
        case 0x01:  // Getstat
            acknowledge({stat_});
            break;
        case 0x02: {  // Setloc(mm, ss, ff) in BCD
            if (param_fifo_.size() >= 3U) {
                const uint32_t mm = bcd_to_bin(param(0));
                const uint32_t ss = bcd_to_bin(param(1));
                const uint32_t ff = bcd_to_bin(param(2));
                const uint32_t total = (mm * 60U + ss) * 75U + ff;
                setloc_lba_ = (total >= 150U) ? (total - 150U) : 0U;
                setloc_pending_ = true;
            }
            acknowledge({stat_});
            break;
        }
        case 0x03: {  // Play(track)
            const uint32_t track = bcd_to_bin(param(0));
            if (image_ != nullptr && track > 0U && track <= image_->track_count()) {
                read_lba_ = image_->track_start(track);
            } else if (setloc_pending_) {
                read_lba_ = setloc_lba_;
            }
            setloc_pending_ = false;
            reading_ = false;
            playing_ = true;
            sector_cycles_remaining_ = 0;
            stat_ = kStatMotor | kStatPlay;
            play_track_end_ = 0;
            if (image_ != nullptr) {
                const uint32_t current = image_->track_at(read_lba_);
                play_track_end_ =
                    current < image_->track_count() ? image_->track_start(current + 1U) : 0U;
            }
            acknowledge({stat_});
            break;
        }
        case 0x06:  // ReadN
        case 0x1B:  // ReadS
            // Without a new Setloc the drive carries on from where it was.
            if (setloc_pending_) {
                read_lba_ = setloc_lba_;
                setloc_pending_ = false;
            }
            playing_ = false;
            reading_ = true;
            stat_ = kStatMotor | kStatRead;
            sector_cycles_remaining_ = 0;
            data_pos_ = data_buf_.size();
            xa_history_ = {};
            xa_phase_ = 0;
            acknowledge({stat_});
            break;
        case 0x07:  // MotorOn
            stat_ |= kStatMotor;
            acknowledge({stat_});
            queue_response(2U, {stat_}, kCyclesPerSector1x);
            break;
        case 0x08: {  // Stop
            acknowledge({stat_});
            const bool was_active = drive_active();
            stop_drive();
            stat_ = 0U;  // motor off
            queue_response(2U, {stat_}, was_active ? kDelayStop : kDelayShort);
            break;
        }
        case 0x09: {  // Pause
            acknowledge({stat_});
            const bool was_active = drive_active();
            const uint32_t delay =
                !was_active ? kDelayShort
                            : ((mode_ & kModeDoubleSpeed) != 0U ? kDelayPause2x : kDelayPause1x);
            stop_drive();
            queue_response(2U, {stat_}, delay);
            break;
        }
        case 0x0A:  // Init
            acknowledge({stat_});
            stop_drive();
            mode_ = 0;
            muted_ = false;
            queue_response(2U, {stat_}, kDelayInit);
            break;
        case 0x0B:  // Mute
        case 0x0C:  // Demute
            muted_ = cmd == 0x0B;
            acknowledge({stat_});
            break;
        case 0x0D:  // Setfilter(file, channel)
            filter_file_ = param(0);
            filter_channel_ = param(1);
            acknowledge({stat_});
            break;
        case 0x0E:  // Setmode
            if (!param_fifo_.empty())
                mode_ = param(0);
            acknowledge({stat_});
            break;
        case 0x0F:  // Getparam
            acknowledge({stat_, mode_, 0U, filter_file_, filter_channel_});
            break;
        case 0x10:  // GetlocL: header and subheader of the last sector read
            for (uint8_t b : last_header_)
                push_response(b);
            trigger_irq(3U);
            break;
        case 0x11: {  // GetlocP
            const uint32_t lba = read_lba_ > 0U ? read_lba_ - 1U : 0U;
            const uint32_t track = image_ != nullptr ? image_->track_at(lba) : 1U;
            const uint32_t start = image_ != nullptr ? image_->track_start(track) : 0U;
            const Msf rel = to_msf(lba >= start ? lba - start : 0U);
            const Msf abs = to_msf(lba + 150U);
            acknowledge({bin_to_bcd(track), 0x01U, rel.mm, rel.ss, rel.ff, abs.mm, abs.ss, abs.ff});
            break;
        }
        case 0x13: {  // GetTN: first and last track
            const uint32_t last = image_ != nullptr ? std::max(1U, image_->track_count()) : 1U;
            acknowledge({stat_, 0x01U, bin_to_bcd(last)});
            break;
        }
        case 0x14: {  // GetTD(track): start in mm:ss, track 0 is the lead-out
            const uint32_t track = bcd_to_bin(param(0));
            const uint32_t count = image_ != nullptr ? image_->track_count() : 0U;
            if (track > count) {
                fail(0x10U);
                break;
            }
            const uint32_t lba =
                image_ == nullptr ? 0U
                                  : (track == 0U ? image_->lead_out() : image_->track_start(track));
            const Msf at = to_msf(lba + 150U);
            acknowledge({stat_, at.mm, at.ss});
            break;
        }
        case 0x15:  // SeekL
        case 0x16:  // SeekP
            acknowledge({stat_});
            stop_drive();
            read_lba_ = setloc_lba_;
            setloc_pending_ = false;
            queue_response(2U, {stat_}, kDelaySeek);
            break;
        case 0x19:  // Test
            if (param(0) == 0x20U) {
                acknowledge({0x95U, 0x05U, 0x16U, 0xC1U});  // controller date and version
            } else {
                acknowledge({stat_});
            }
            break;
        case 0x1A:  // GetID
            acknowledge({stat_});
            if (image_ != nullptr && image_->has_disc()) {
                queue_response(2U, {0x02U, 0x00U, 0x20U, 0x00U, 'S', 'C', 'E', 'A'}, kDelayGetId);
            } else {
                queue_response(5U, {0x08U, 0x40U, 0x00U, 0x00U, 0U, 0U, 0U, 0U}, kDelayGetId);
            }
            break;
        case 0x1E:  // ReadTOC
            acknowledge({stat_});
            queue_response(2U, {stat_}, kCyclesPerSector1x * 2U);
            break;
        default:
            acknowledge({stat_});
            break;
    }
    param_fifo_.clear();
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
    // Overwritten by load_extended_state when the state carries it.
    pending_.clear();
    playing_ = false;
    setloc_pending_ = false;
    return true;
}

void Ps1Cdrom::save_extended_state(dragon::StateWriter& w) const {
    w.write_bool(setloc_pending_);
    w.write_bool(playing_);
    w.write_bool(muted_);
    w.write_u8(filter_file_);
    w.write_u8(filter_channel_);
    w.write_u32(play_track_end_);
    w.write_bytes(last_header_.data(), last_header_.size());
    w.write_bytes(volume_.data(), volume_.size());
    w.write_bytes(volume_pending_.data(), volume_pending_.size());
    w.write_u32(static_cast<uint32_t>(pending_.size()));
    for (const auto& p : pending_) {
        w.write_u8(p.irq);
        w.write_u8(p.length);
        w.write_bytes(p.bytes.data(), p.bytes.size());
        w.write_u32(p.delay);
    }
}

bool Ps1Cdrom::load_extended_state(dragon::StateReader& r) {
    bool setloc_pending = false, playing = false, muted = false;
    uint8_t file = 0, channel = 0;
    uint32_t track_end = 0, count = 0;
    std::array<uint8_t, 8> header{};
    std::array<uint8_t, 4> volume{}, volume_pending{};
    if (!r.read_bool(setloc_pending) || !r.read_bool(playing) || !r.read_bool(muted) ||
        !r.read_u8(file) || !r.read_u8(channel) || !r.read_u32(track_end) ||
        !r.read_bytes(header.data(), header.size()) ||
        !r.read_bytes(volume.data(), volume.size()) ||
        !r.read_bytes(volume_pending.data(), volume_pending.size()) || !r.read_u32(count) ||
        count > 16U)
        return false;
    std::deque<Response> pending(count);
    for (auto& p : pending) {
        if (!r.read_u8(p.irq) || !r.read_u8(p.length) || p.length > p.bytes.size() ||
            !r.read_bytes(p.bytes.data(), p.bytes.size()) || !r.read_u32(p.delay))
            return false;
    }

    setloc_pending_ = setloc_pending;
    playing_ = playing;
    muted_ = muted;
    filter_file_ = file;
    filter_channel_ = channel;
    play_track_end_ = track_end;
    last_header_ = header;
    volume_ = volume;
    volume_pending_ = volume_pending;
    pending_ = std::move(pending);
    return true;
}

}  // namespace dragon::ps1
