#include "ps1/runtime.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#include "dragon/save_state.h"
#include "dragon/state_io.h"
#include "ps1/interpreter.h"

namespace dragon::ps1 {

namespace {
// v2 adds the CD-ROM, Timers/DMA/IRQ (Ps1Bus) and BIOS HLE peripheral
// section, so a save/load mid-disc-read or with armed timers restores that
// state too. v3 adds Ps1Cdrom::sector_cycles_remaining_ (the cycle-based
// streaming cadence counter introduced for Spec 007 item 3). v1/v2 states
// are rejected by the version check (not applied), same non-destructive-load
// guarantee as before.
constexpr uint32_t kPs1SaveVersion = 3U;
}

Ps1Runtime::Ps1Runtime() : framebuffer_(320U * 240U, 0xFF000000U) {
    cpu_.runtime = this;
}

bool Ps1Runtime::load_file(const std::filesystem::path& path, std::string& error) {
    if (!load_ps1_image(path, image_, error))
        return false;
    init_loaded_image();
    return true;
}

bool Ps1Runtime::load_exe_memory(const uint8_t* data, size_t size, std::string& error) {
    image_ = LoadedPs1Image{};
    if (!load_ps1_exe_buffer(data, size, image_, error))
        return false;
    init_loaded_image();
    return true;
}

void Ps1Runtime::init_loaded_image() {
    cpu_ = Ps1CpuState{};
    cpu_.runtime = this;
    bus_.load_image(image_);
    bios_.reset();

    cpu_.pc = image_.initial_pc;
    cpu_.npc = image_.initial_pc + 4U;
    cpu_.gpr[28] = image_.initial_gp;
    cpu_.gpr[29] = image_.sp_base + image_.sp_offset;
    cpu_.gpr[30] = cpu_.gpr[29];
    cpu_.gpr[31] = 0xBFC00000U;
    cpu_.cop0[12] = 0x10900000U;  // COP0 + COP2 (GTE) usable
    cpu_.cop0[15] = 0x00000002U;  // R3000A PRID

    frames_executed_ = 0;
    recomp_calls_ = 0;
    interp_fallbacks_ = 0;
    std::fill(framebuffer_.begin(), framebuffer_.end(), 0xFF000000U);
}

void Ps1Runtime::reset() {
    if (!image_.exe_body.empty()) {
        init_loaded_image();
    } else {
        cpu_ = Ps1CpuState{};
        cpu_.runtime = this;
        cpu_.cop0[12] = 0x10900000U;
        cpu_.cop0[15] = 0x00000002U;
        bus_.reset();
        bios_.reset();
    }
}

void Ps1Runtime::register_recomp_functions(const Ps1RecompFuncEntry* table, size_t count) {
    std::vector<std::pair<uint32_t, Ps1RecompFn>> entries;
    if (table != nullptr) {
        entries.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (table[i].fn)
                entries.emplace_back(table[i].addr, table[i].fn);
        }
    }
    recomp_map_.assign(std::move(entries));
}

Ps1RecompFn Ps1Runtime::lookup_recomp(uint32_t addr) const noexcept {
    return recomp_map_.find(addr);
}

void Ps1Runtime::run_frame() {
    cpu_.vblank_yield = 0U;
    const uint64_t frame_start = cpu_.cycles;
    uint64_t last_timer_cycle = frame_start;
    constexpr uint64_t kChunkCycles = 500ULL;
    uint32_t dispatches = 0;

    // Budgeted loop: run chunks until the frame budget is spent or the guest
    // yields for VBlank, mirroring the verified PSP model from PR #2.
    while (!cpu_.halted && !cpu_.vblank_yield) {
        if (cpu_.cycles - frame_start >= kCyclesPerFrame)
            break;
        if (++dispatches > 2000000U)
            break;

        if (recomp_mode_ && !recomp_map_.empty()) {
            if (auto fn = lookup_recomp(cpu_.pc)) {
                ++recomp_calls_;
                fn(&cpu_);
            } else {
                ++interp_fallbacks_;
                Ps1Interpreter::run_slice(*this, cpu_, kChunkCycles);
            }
        } else {
            Ps1Interpreter::run_slice(*this, cpu_, kChunkCycles);
        }

        if (cpu_.cycles > last_timer_cycle) {
            const uint64_t elapsed = cpu_.cycles - last_timer_cycle;
            const uint32_t elapsed32 = static_cast<uint32_t>(std::min<uint64_t>(elapsed, UINT32_MAX));
            bus_.step_timers(elapsed32);
            // CD-ROM streaming cadence and IRQ delivery (Spec 007 item 3):
            // paced per chunk here instead of only once per frame via
            // on_vblank(), so a multi-sector read spread across many frames
            // keeps delivering sectors at roughly the real drive's rate.
            bus_.step_cdrom(elapsed32);
            last_timer_cycle = cpu_.cycles;
        }
    }

    bus_.on_vblank();
    bios_.on_vblank(*this);
    bus_.spu().step_samples(735U);  // 44100 / 60
    bus_.gpu().present_frame(framebuffer_, fb_w_, fb_h_);
    ++frames_executed_;
}

bool Ps1Runtime::save_state(const std::filesystem::path& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;

    dragon::StateWriter periph;
    bus_.save_state(periph);
    bus_.cdrom().save_state(periph);
    bios_.save_state(periph);
    bus_.cdrom().save_extended_state(periph);
    bios_.save_extended_state(periph);
    const std::vector<uint8_t>& periph_bytes = periph.data();
    const uint32_t periph_size = static_cast<uint32_t>(periph_bytes.size());

    dragon::SaveStateHeader hdr{};
    std::memcpy(hdr.magic, "DRST", 4);
    std::memcpy(hdr.system, "PS1 ", 4);
    hdr.version = kPs1SaveVersion;
    hdr.payload_size =
        static_cast<uint32_t>(sizeof(Ps1CpuState) + Ps1Bus::kScratchpadSize + Ps1Bus::kMainRamSize +
                              Ps1Gpu::kVramPixels * 2U + Ps1Spu::kSpuRamSize + sizeof(uint32_t) +
                              periph_size);

    uint32_t checksum = dragon::fnv1a32(&cpu_, sizeof(cpu_));
    checksum ^= dragon::fnv1a32(bus_.scratchpad(), Ps1Bus::kScratchpadSize);
    checksum ^= dragon::fnv1a32(bus_.main_ram(), Ps1Bus::kMainRamSize);
    checksum ^= dragon::fnv1a32(bus_.gpu().vram(), Ps1Gpu::kVramPixels * 2U);
    checksum ^= dragon::fnv1a32(bus_.spu().ram(), Ps1Spu::kSpuRamSize);
    checksum ^= dragon::fnv1a32(periph_bytes.data(), periph_bytes.size());
    hdr.checksum = checksum;

    f.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    f.write(reinterpret_cast<const char*>(&cpu_), sizeof(cpu_));
    f.write(reinterpret_cast<const char*>(bus_.scratchpad()), Ps1Bus::kScratchpadSize);
    f.write(reinterpret_cast<const char*>(bus_.main_ram()), Ps1Bus::kMainRamSize);
    f.write(reinterpret_cast<const char*>(bus_.gpu().vram()), Ps1Gpu::kVramPixels * 2U);
    f.write(reinterpret_cast<const char*>(bus_.spu().ram()), Ps1Spu::kSpuRamSize);
    f.write(reinterpret_cast<const char*>(&periph_size), sizeof(periph_size));
    f.write(reinterpret_cast<const char*>(periph_bytes.data()), static_cast<std::streamsize>(periph_bytes.size()));
    return f.good();
}

bool Ps1Runtime::load_state(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;

    dragon::SaveStateHeader hdr{};
    f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!f || !hdr.is_valid("PS1 ", kPs1SaveVersion))
        return false;

    // Read all data into staging buffers first; apply to live state only after
    // confirming the read was complete (non-destructive load).
    Ps1CpuState loaded_cpu{};
    std::vector<uint8_t> scratchpad_buf(Ps1Bus::kScratchpadSize);
    std::vector<uint8_t> main_ram_buf(Ps1Bus::kMainRamSize);
    std::vector<uint8_t> vram_buf(Ps1Gpu::kVramPixels * 2U);
    std::vector<uint8_t> spu_ram_buf(Ps1Spu::kSpuRamSize);

    f.read(reinterpret_cast<char*>(&loaded_cpu), sizeof(loaded_cpu));
    f.read(reinterpret_cast<char*>(scratchpad_buf.data()), Ps1Bus::kScratchpadSize);
    f.read(reinterpret_cast<char*>(main_ram_buf.data()), Ps1Bus::kMainRamSize);
    f.read(reinterpret_cast<char*>(vram_buf.data()), Ps1Gpu::kVramPixels * 2U);
    f.read(reinterpret_cast<char*>(spu_ram_buf.data()), Ps1Spu::kSpuRamSize);
    uint32_t periph_size = 0;
    f.read(reinterpret_cast<char*>(&periph_size), sizeof(periph_size));
    if (!f.good() || periph_size > 64U * 1024U * 1024U)  // sanity bound against a corrupt length
        return false;
    std::vector<uint8_t> periph_bytes(periph_size);
    if (periph_size > 0U) {
        f.read(reinterpret_cast<char*>(periph_bytes.data()), static_cast<std::streamsize>(periph_size));
    }
    if (!f.good())
        return false;

    if (hdr.checksum != 0U) {
        uint32_t checksum = dragon::fnv1a32(&loaded_cpu, sizeof(loaded_cpu));
        checksum ^= dragon::fnv1a32(scratchpad_buf.data(), scratchpad_buf.size());
        checksum ^= dragon::fnv1a32(main_ram_buf.data(), main_ram_buf.size());
        checksum ^= dragon::fnv1a32(vram_buf.data(), vram_buf.size());
        checksum ^= dragon::fnv1a32(spu_ram_buf.data(), spu_ram_buf.size());
        checksum ^= dragon::fnv1a32(periph_bytes.data(), periph_bytes.size());
        if (checksum != hdr.checksum)
            return false;
    }

    // Dry-run the peripheral section into throwaway instances before
    // touching anything live, so a malformed (but checksum-matching)
    // peripheral blob cannot partially apply.
    {
        Ps1Bus dry_bus;
        Ps1Cdrom dry_cdrom;
        Ps1BiosHle dry_bios;
        dragon::StateReader dry_reader(periph_bytes.data(), periph_bytes.size());
        if (!dry_bus.load_state(dry_reader) || !dry_cdrom.load_state(dry_reader) ||
            !dry_bios.load_state(dry_reader) ||
            (dry_reader.remaining() > 0U && (!dry_cdrom.load_extended_state(dry_reader) ||
                                             !dry_bios.load_extended_state(dry_reader)))) {
            return false;
        }
    }

    // Commit: apply staging buffers to live runtime state.
    loaded_cpu.runtime = this;
    cpu_ = loaded_cpu;
    std::memcpy(bus_.scratchpad(), scratchpad_buf.data(), Ps1Bus::kScratchpadSize);
    std::memcpy(bus_.main_ram(), main_ram_buf.data(), Ps1Bus::kMainRamSize);
    std::memcpy(bus_.gpu().vram(), vram_buf.data(), Ps1Gpu::kVramPixels * 2U);
    std::memcpy(bus_.spu().ram(), spu_ram_buf.data(), Ps1Spu::kSpuRamSize);
    dragon::StateReader apply_reader(periph_bytes.data(), periph_bytes.size());
    bus_.load_state(apply_reader);
    bus_.cdrom().load_state(apply_reader);
    bios_.load_state(apply_reader);
    if (apply_reader.remaining() > 0U) {
        bus_.cdrom().load_extended_state(apply_reader);
        bios_.load_extended_state(apply_reader);
    }
    return true;
}

bool Ps1Runtime::dump_ppm(const std::filesystem::path& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;
    f << "P6\n" << fb_w_ << " " << fb_h_ << "\n255\n";
    for (uint32_t px : framebuffer_) {
        const uint8_t rgb[3] = {
            static_cast<uint8_t>(px & 0xFFU),
            static_cast<uint8_t>((px >> 8U) & 0xFFU),
            static_cast<uint8_t>((px >> 16U) & 0xFFU),
        };
        f.write(reinterpret_cast<const char*>(rgb), 3);
    }
    return f.good();
}

}  // namespace dragon::ps1
