#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

#include "dragon/state_io.h"

namespace dragon::ps1 {

struct LoadedPs1Image;

class Ps1Cdrom {
public:
    Ps1Cdrom();
    void reset();
    void attach_image(const LoadedPs1Image* img) noexcept { image_ = img; }

    uint8_t read8(uint32_t addr) noexcept;
    void write8(uint32_t addr, uint8_t val) noexcept;
    uint32_t dma_read32() noexcept;

    // Advances the continuous-read (ReadN/ReadS) sector cadence by `cycles`
    // CPU cycles. Called per run_frame() chunk (Spec 007 item 3) rather than
    // only once per frame, so a multi-sector CD stream is paced at roughly
    // the real drive's sector rate instead of being limited only by how
    // quickly the game polls/acks. Reference: psx-spx "CDROM Timings"
    // (https://psx-spx.consoledev.net/cdromdrive/#cdrom-timings) documents
    // single-speed reads at 75 sectors/sec (2x = 150/sec); at the PS1 CPU's
    // 33.8688 MHz clock that is 451584 (225792 at 2x) cycles/sector. The
    // very first sector of a ReadN/ReadS command is still delivered
    // synchronously in execute_command(), matching the pre-existing,
    // already-tested immediate-first-response behavior; only the ongoing
    // per-sector cadence is newly cycle-gated here. Command acknowledgement
    // for non-streaming commands (Getstat, Setmode, ...) is intentionally
    // left synchronous: psx-spx gives widely varying per-command ack delays
    // (roughly 0.3-8 ms) and guessing a single constant for all of them
    // would be less defensible than leaving that part of the model as-is.
    void step(uint32_t cycles) noexcept;

    bool has_pending_irq() const noexcept { return (irq_flags_ & irq_enable_ & 0x1FU) != 0U; }

    // Save State v2 peripheral serialization: controller registers, seek/read
    // state and the FIFOs/sector buffer in flight. `image_` is NOT part of
    // the payload (it is a non-owning pointer into the runtime's loaded
    // disc image, re-attached by the caller after a load via attach_image()).
    void save_state(dragon::StateWriter& w) const;
    bool load_state(dragon::StateReader& r);

private:
    void execute_command(uint8_t cmd) noexcept;
    void push_response(uint8_t b) noexcept;
    void trigger_irq(uint8_t code) noexcept;
    void load_current_sector() noexcept;

    const LoadedPs1Image* image_ = nullptr;
    uint8_t index_ = 0;
    uint8_t irq_enable_ = 0;
    uint8_t irq_flags_ = 0;
    uint8_t mode_ = 0;
    uint8_t stat_ = 0x02;  // Motor on

    uint32_t setloc_lba_ = 0;
    uint32_t read_lba_ = 0;
    bool reading_ = false;

    std::deque<uint8_t> param_fifo_;
    std::deque<uint8_t> resp_fifo_;
    std::vector<uint8_t> data_buf_;
    size_t data_pos_ = 0;
    uint32_t sector_cycles_remaining_ = 0;
};

}  // namespace dragon::ps1
