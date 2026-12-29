#include "psp/runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "dragon/save_state.h"
#include "dragon/state_io.h"
#include "psp/interpreter.h"

namespace dragon::psp {

namespace {
// v2 adds the HLE/GE/audio peripheral section (threads, sync primitives,
// alarms/vtimers, GE registers/display-list state, audio channel config) so
// a save/load mid-game no longer loses the cooperative thread scheduler or
// in-flight GE/audio configuration. v1 states remain rejected by version
// check (not applied), same non-destructive-load guarantee as before.
constexpr uint32_t kPspSaveVersion = 2U;
}  // namespace

PspRuntime::PspRuntime() : framebuffer_(PspGe::kScreenWidth * PspGe::kScreenHeight, 0xFF000000U) {
    cpu_.runtime = this;
}

bool PspRuntime::load_file(const std::filesystem::path& path, std::string& error) {
    if (!load_psp_image(path, image_, error))
        return false;
    init_loaded_image();
    return true;
}

bool PspRuntime::load_elf_memory(const uint8_t* data, size_t size, std::string& error) {
    image_ = LoadedPspImage{};
    if (!load_psp_elf_buffer(data, size, image_, error))
        return false;
    init_loaded_image();
    return true;
}

void PspRuntime::init_loaded_image() {
    cpu_ = PspCpuState{};
    cpu_.runtime = this;
    bus_.load_image(image_);
    ge_.reset();
    audio_.reset();
    hle_.reset();
    hle_.register_imports(image_);

    // Guest return stub: `syscall kModuleReturnSyscall` in unused RAM below the
    // PRX load base. Threads set $ra here so returning hands control back to HLE.
    const uint32_t return_syscall =
        0x0000000CU | ((PspHle::kModuleReturnSyscall & 0xFFFFFU) << 6U);
    bus_.write32(PspHle::kModuleReturnStub, return_syscall);
    bus_.write32(PspHle::kModuleReturnStub + 4U, 0U);

    // Allocate 256 KB stack near top of user RAM
    const uint32_t stack_top = 0x09FFF000U;
    hle_.init_main_thread(cpu_, image_.entry_point, stack_top, image_.gp_value);
    frames_executed_ = 0;
    recomp_calls_ = 0;
    interp_fallbacks_ = 0;
    std::fill(framebuffer_.begin(), framebuffer_.end(), 0xFF000000U);
}

void PspRuntime::reset() {
    if (!image_.segments.empty()) {
        init_loaded_image();
    } else {
        cpu_ = PspCpuState{};
        cpu_.runtime = this;
        bus_.reset();
        ge_.reset();
        audio_.reset();
        hle_.reset();
    }
}

void PspRuntime::register_recomp_functions(const PspRecompFuncEntry* table, size_t count) {
    std::vector<std::pair<uint32_t, PspRecompFn>> entries;
    if (table != nullptr) {
        entries.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (table[i].fn)
                entries.emplace_back(table[i].addr, table[i].fn);
        }
    }
    recomp_map_.assign(std::move(entries));
}

PspRecompFn PspRuntime::lookup_recomp(uint32_t addr) const noexcept {
    return recomp_map_.find(addr);
}

void PspRuntime::run_frame() {
    cpu_.vblank_yield = 0U;
    const uint64_t frame_start = cpu_.cycles;
    uint32_t dispatches = 0;

    // Keep executing until the frame budget is spent or the guest waits for
    // vblank. Recompiled functions hand control back on every return, so a
    // mid-function PC is resumed by the interpreter instead of being treated
    // as a fatal sentinel. This is the interpreter-continuation boundary.
    while (!cpu_.halted) {
        if (cpu_.pc == PspHle::kModuleReturnStub) {
            hle_.on_module_return(*this, cpu_);
            continue;
        }
        if (hle_.module_return_pending()) {
            hle_.on_module_return(*this, cpu_);
            cpu_.vblank_yield = 0U;
            continue;
        }
        if (cpu_.vblank_yield == 2U) {
            // Thread switch requested inside a syscall: resume the switched thread immediately.
            cpu_.vblank_yield = 0U;
            continue;
        }
        if (cpu_.vblank_yield)
            break;
        if (!hle_.has_runnable_thread())
            break;
        if (cpu_.cycles - frame_start >= kCyclesPerFrame)
            break;
        if (++dispatches > 1000000U)
            break;

        if (recomp_mode_ && !recomp_map_.empty()) {
            if (auto fn = lookup_recomp(cpu_.pc)) {
                if (cpu_.pc == 0x08BBDA6CU) {
                    if (const char* trace_path = std::getenv("DRAGON_PSP_TRACE_FILE");
                        trace_path && *trace_path) {
                        if (FILE* trace = std::fopen(trace_path, "a")) {
                            const uint32_t next_offset = cpu_.gpr[6] ? 20U : 16U;
                            const uint32_t first_offset = cpu_.gpr[6] ? 36U : 32U;
                            uint32_t node = bus_.read32(cpu_.gpr[4] + first_offset);
                            std::fprintf(trace,
                                         "entry pc=%08X frame=%llu a0=%08X a1=%08X "
                                         "a2=%08X a3=%08X ra=%08X first=%08X\n",
                                         cpu_.pc,
                                         static_cast<unsigned long long>(frames_executed_ + 1U),
                                         cpu_.gpr[4], cpu_.gpr[5], cpu_.gpr[6], cpu_.gpr[7],
                                         cpu_.gpr[31], node);
                            for (uint32_t i = 0; i < 8U && node != 0U; ++i) {
                                const uint32_t key = bus_.read32(node + 4U);
                                const uint32_t next = bus_.read32(node + next_offset);
                                std::fprintf(trace, "node[%u]=%08X key=%08X next=%08X\n", i,
                                             node, key, next);
                                node = next;
                            }
                            std::fflush(trace);
                            std::fclose(trace);
                        }
                    }
                }
                ++recomp_calls_;
                fn(&cpu_);
            } else {
                ++interp_fallbacks_;
                PspInterpreter::run_slice(*this, cpu_, 250000ULL);
            }
        } else {
            PspInterpreter::run_slice(*this, cpu_, 250000ULL);
        }
    }

    hle_.on_vblank(cpu_);
    ge_.present_frame(bus_, framebuffer_.data());
    ++frames_executed_;

    // Optional live trace for diagnosing games that remain open but stop
    // drawing. The game process inherits this path from Studio; keep the trace
    // outside the ROM/cache and flush one compact record per frame.
    if (const char* trace_path = std::getenv("DRAGON_PSP_TRACE_FILE");
        trace_path && *trace_path) {
        static FILE* trace = nullptr;
        static std::string opened_path;
        if (!trace || opened_path != trace_path) {
            if (trace)
                std::fclose(trace);
            opened_path = trace_path;
            trace = std::fopen(trace_path, "a");
        }
        if (trace) {
            std::fprintf(trace,
                         "frame=%llu pc=%08X cycles=%llu halted=%u a0=%08X a1=%08X "
                         "a2=%08X a3=%08X v0=%08X sp=%08X ra=%08X ge_cmd=%u ge_tri=%u "
                         "fb_ptr=%08X fb_w=%u fb_pf=%u disp_top=%08X disp_w=%u disp_pf=%u\n",
                         static_cast<unsigned long long>(frames_executed_), cpu_.pc,
                         static_cast<unsigned long long>(cpu_.cycles), cpu_.halted,
                         cpu_.gpr[4], cpu_.gpr[5], cpu_.gpr[6], cpu_.gpr[7], cpu_.gpr[2],
                         cpu_.gpr[29], cpu_.gpr[31], ge_.commands_executed(),
                         ge_.triangles_submitted(), ge_.draw_fb_ptr(), ge_.draw_fb_width(),
                         ge_.draw_fb_pixel_format(), ge_.display_top_addr(),
                         ge_.display_buf_width(), ge_.display_pixel_format());
            std::fflush(trace);
        }
    }
}

bool PspRuntime::save_state(const std::filesystem::path& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;

    dragon::StateWriter periph;
    hle_.save_state(periph);
    ge_.save_state(periph);
    audio_.save_state(periph);
    ge_.save_extended_state(periph);
    const std::vector<uint8_t>& periph_bytes = periph.data();
    const uint32_t periph_size = static_cast<uint32_t>(periph_bytes.size());

    dragon::SaveStateHeader hdr{};
    std::memcpy(hdr.magic, "DRST", 4);
    std::memcpy(hdr.system, "PSP ", 4);
    hdr.version = kPspSaveVersion;
    hdr.payload_size = static_cast<uint32_t>(sizeof(PspCpuState) + PspBus::kScratchpadSize +
                                             PspBus::kVramSize + PspBus::kMainRamSize +
                                             sizeof(uint32_t) + periph_size);

    uint32_t checksum = dragon::fnv1a32(&cpu_, sizeof(cpu_));
    checksum ^= dragon::fnv1a32(bus_.scratchpad(), PspBus::kScratchpadSize);
    checksum ^= dragon::fnv1a32(bus_.vram(), PspBus::kVramSize);
    checksum ^= dragon::fnv1a32(bus_.main_ram(), PspBus::kMainRamSize);
    checksum ^= dragon::fnv1a32(periph_bytes.data(), periph_bytes.size());
    hdr.checksum = checksum;

    f.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    f.write(reinterpret_cast<const char*>(&cpu_), sizeof(cpu_));
    f.write(reinterpret_cast<const char*>(bus_.scratchpad()), PspBus::kScratchpadSize);
    f.write(reinterpret_cast<const char*>(bus_.vram()), PspBus::kVramSize);
    f.write(reinterpret_cast<const char*>(bus_.main_ram()), PspBus::kMainRamSize);
    f.write(reinterpret_cast<const char*>(&periph_size), sizeof(periph_size));
    f.write(reinterpret_cast<const char*>(periph_bytes.data()), static_cast<std::streamsize>(periph_bytes.size()));
    return f.good();
}

bool PspRuntime::load_state(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;

    dragon::SaveStateHeader hdr{};
    f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!f || !hdr.is_valid("PSP ", kPspSaveVersion)) {
        return false;
    }

    // Read all data into staging buffers first; apply to live state only after
    // confirming the read was complete (non-destructive load).
    PspCpuState loaded_cpu{};
    std::vector<uint8_t> scratchpad_buf(PspBus::kScratchpadSize);
    std::vector<uint8_t> vram_buf(PspBus::kVramSize);
    std::vector<uint8_t> main_ram_buf(PspBus::kMainRamSize);

    f.read(reinterpret_cast<char*>(&loaded_cpu), sizeof(loaded_cpu));
    f.read(reinterpret_cast<char*>(scratchpad_buf.data()), PspBus::kScratchpadSize);
    f.read(reinterpret_cast<char*>(vram_buf.data()), PspBus::kVramSize);
    f.read(reinterpret_cast<char*>(main_ram_buf.data()), PspBus::kMainRamSize);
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
        checksum ^= dragon::fnv1a32(vram_buf.data(), vram_buf.size());
        checksum ^= dragon::fnv1a32(main_ram_buf.data(), main_ram_buf.size());
        checksum ^= dragon::fnv1a32(periph_bytes.data(), periph_bytes.size());
        if (checksum != hdr.checksum)
            return false;
    }

    // Dry-run the peripheral section into throwaway HLE/GE/audio instances
    // before touching anything live, so a malformed (but checksum-matching,
    // e.g. hand-crafted) peripheral blob cannot partially apply. PspAudio
    // holds a std::mutex and is intentionally non-movable, so the real
    // commit below re-parses the (already validated) bytes directly into the
    // live objects instead of move-assigning staged copies.
    {
        PspHle dry_hle;
        PspGe dry_ge;
        PspAudio dry_audio;
        dragon::StateReader dry_reader(periph_bytes.data(), periph_bytes.size());
        if (!dry_hle.load_state(dry_reader) || !dry_ge.load_state(dry_reader) ||
            !dry_audio.load_state(dry_reader) ||
            (dry_reader.remaining() > 0U && !dry_ge.load_extended_state(dry_reader))) {
            return false;
        }
    }

    // Commit: apply staging buffers to live runtime state.
    loaded_cpu.runtime = this;
    cpu_ = loaded_cpu;
    std::memcpy(bus_.scratchpad(), scratchpad_buf.data(), PspBus::kScratchpadSize);
    std::memcpy(bus_.vram(), vram_buf.data(), PspBus::kVramSize);
    std::memcpy(bus_.main_ram(), main_ram_buf.data(), PspBus::kMainRamSize);
    dragon::StateReader apply_reader(periph_bytes.data(), periph_bytes.size());
    hle_.load_state(apply_reader);
    ge_.load_state(apply_reader);
    audio_.load_state(apply_reader);
    if (apply_reader.remaining() > 0U) {
        ge_.load_extended_state(apply_reader);
    }
    return true;
}

bool PspRuntime::dump_ppm(const std::filesystem::path& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;
    f << "P6\n" << PspGe::kScreenWidth << " " << PspGe::kScreenHeight << "\n255\n";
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

}  // namespace dragon::psp
