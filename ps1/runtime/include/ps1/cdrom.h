#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <vector>

#include "dragon/state_io.h"

namespace dragon::ps1 {

struct LoadedPs1Image;
class Ps1Spu;

/*
 * CD-ROM controller. Every command is acknowledged with INT3 as soon as it is
 * written; second responses (INT2) and sectors or reports (INT1) follow later,
 * once the previous interrupt has been acknowledged and enough CPU cycles have
 * passed. CD-DA and XA-ADPCM audio is decoded here and pushed to the SPU.
 * Reference: https://psx-spx.consoledev.net/cdromdrive/
 */
class Ps1Cdrom {
public:
    // CPU cycles per sector at 75 (1x) and 150 (2x) sectors per second.
    static constexpr uint32_t kCyclesPerSector1x = 451584U;
    static constexpr uint32_t kCyclesPerSector2x = 225792U;

    Ps1Cdrom();
    void reset();
    void attach_image(const LoadedPs1Image* img) noexcept { image_ = img; }
    void attach_spu(Ps1Spu* spu) noexcept { spu_ = spu; }

    uint8_t read8(uint32_t addr) noexcept;
    void write8(uint32_t addr, uint8_t val) noexcept;
    uint32_t dma_read32() noexcept;

    // Advances pending responses and the sector cadence by `cycles` CPU cycles.
    void step(uint32_t cycles) noexcept;

    bool has_pending_irq() const noexcept { return (irq_flags_ & irq_enable_ & 0x1FU) != 0U; }
    uint8_t status() const noexcept { return stat_; }

    // Save State v2 peripheral serialization: controller registers, seek/read
    // state and the FIFOs/sector buffer in flight. `image_` is NOT part of
    // the payload (it is a non-owning pointer into the runtime's loaded
    // disc image, re-attached by the caller after a load via attach_image()).
    void save_state(dragon::StateWriter& w) const;
    bool load_state(dragon::StateReader& r);
    // Playback, filter and queued-response state, appended after the other
    // peripherals so that older save states still load.
    void save_extended_state(dragon::StateWriter& w) const;
    bool load_extended_state(dragon::StateReader& r);

private:
    struct Response {
        uint8_t irq = 0;
        uint8_t length = 0;
        std::array<uint8_t, 8> bytes{};
        uint32_t delay = 0;
    };

    void execute_command(uint8_t cmd) noexcept;
    void acknowledge(std::initializer_list<uint8_t> bytes) noexcept;
    void queue_response(uint8_t irq, std::initializer_list<uint8_t> bytes, uint32_t delay) noexcept;
    void fail(uint8_t error) noexcept;
    void push_response(uint8_t b) noexcept;
    void trigger_irq(uint8_t code) noexcept;
    void deliver_sector() noexcept;
    void play_cdda_sector() noexcept;
    void play_xa_sector(const uint8_t* raw) noexcept;
    void stop_drive() noexcept;
    uint32_t sector_period() const noexcept;
    bool drive_active() const noexcept { return reading_ || playing_; }
    void send_audio(int16_t* stereo, size_t frames) noexcept;

    const LoadedPs1Image* image_ = nullptr;
    Ps1Spu* spu_ = nullptr;
    uint8_t index_ = 0;
    uint8_t irq_enable_ = 0;
    uint8_t irq_flags_ = 0;
    uint8_t mode_ = 0;
    uint8_t stat_ = 0x02;  // Motor on

    uint32_t setloc_lba_ = 0;
    bool setloc_pending_ = false;
    uint32_t read_lba_ = 0;
    bool reading_ = false;
    bool playing_ = false;
    bool muted_ = false;
    uint8_t filter_file_ = 0;
    uint8_t filter_channel_ = 0;
    uint32_t play_track_end_ = 0;
    // Header and subheader of the last raw sector, for GetlocL.
    std::array<uint8_t, 8> last_header_{};

    // CD-to-SPU volume matrix: L->L, L->R, R->R, R->L; 0x80 is unity.
    std::array<uint8_t, 4> volume_{0x80, 0x00, 0x80, 0x00};
    std::array<uint8_t, 4> volume_pending_{0x80, 0x00, 0x80, 0x00};

    // XA-ADPCM decoder history and 37800/18900 Hz resampling position.
    std::array<std::array<int32_t, 2>, 2> xa_history_{};
    uint32_t xa_phase_ = 0;
    std::vector<int16_t> xa_pcm_;
    std::vector<int16_t> audio_out_;

    std::deque<Response> pending_;
    std::deque<uint8_t> param_fifo_;
    std::deque<uint8_t> resp_fifo_;
    std::vector<uint8_t> data_buf_;
    size_t data_pos_ = 0;
    uint32_t sector_cycles_remaining_ = 0;
};

}  // namespace dragon::ps1
