#include "sms/frontend.h"
#include "dragon/host_options.h"
#include "dragon/verify.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "dragon/save_state.h"
#include "sms/interpreter.h"

#if defined(DRAGON_HAVE_SDL3) && DRAGON_HAVE_SDL3
#include <SDL3/SDL.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::sms {

namespace {

std::filesystem::path default_save_path(const std::filesystem::path& rom_path) {
    auto p = rom_path;
    p.replace_extension(".sav");
    return p;
}

struct HeadlessFrameCtx {
    const RunnerOptions* opts = nullptr;
    uint64_t target_frames = 60;
    uint64_t completed_frames = 0;
};

void headless_apply_input(SmsCpuState& cpu, Bus& bus, const RunnerOptions& opts,
                          uint64_t frame_idx) noexcept {
    InputState in{};
    if (opts.press_start_frame > 0U && frame_idx >= opts.press_start_frame &&
        frame_idx < opts.press_start_frame + 10U) {
        in.button1 = true;
        in.pause_or_start = (bus.cartridge().system_type() == SystemType::GameGear);
    }
    bus.set_input(in, cpu);
}

void headless_on_frame(SmsCpuState* cpu, Bus* bus, void* user_data) {
    auto* ctx = static_cast<HeadlessFrameCtx*>(user_data);
    ++ctx->completed_frames;
    if (ctx->completed_frames >= ctx->target_frames) {
        bus->set_frame_stop(true);
        return;
    }
    headless_apply_input(*cpu, *bus, *ctx->opts, ctx->completed_frames);
}

#if defined(DRAGON_HAVE_SDL3) && DRAGON_HAVE_SDL3
struct SdlFrameCtx {
    const RunnerOptions* opts = nullptr;
    dragon::SdlHost host;
    std::array<int16_t, 2048 * 2> pcm_buf{};
};

void sdl_poll_and_present(SmsCpuState* cpu, Bus* bus, void* user_data) {
    auto* ctx = static_cast<SdlFrameCtx*>(user_data);

    const size_t n = bus->psg().drain_samples(ctx->pcm_buf.data(), 2048U);
    ctx->host.queue_audio(ctx->pcm_buf.data(), n * 2U);
    const SDL_FRect src{
        static_cast<float>(bus->vdp().viewport_x()),
        static_cast<float>(bus->vdp().viewport_y()),
        static_cast<float>(bus->vdp().visible_width()),
        static_cast<float>(bus->vdp().visible_height()),
    };
    ctx->host.present(bus->vdp().framebuffer().data(), Vdp::kMaxWidth, Vdp::kMaxHeight, 0, &src);
    ctx->host.pace();

    // Events & input for the next frame
    const bool running =
        ctx->host.pump([&](const std::filesystem::path& p) { return bus->save_state(p, *cpu); },
                       [&](const std::filesystem::path& p) { return bus->load_state(p, *cpu); });
    if (!running) {
        bus->set_frame_stop(true);
    }

    const uint32_t pressed = ctx->host.input().poll();
    InputState in{};
    in.up = (pressed & (1U << 0U)) != 0U;
    in.down = (pressed & (1U << 1U)) != 0U;
    in.left = (pressed & (1U << 2U)) != 0U;
    in.right = (pressed & (1U << 3U)) != 0U;
    in.button1 = (pressed & (1U << 4U)) != 0U;
    in.button2 = (pressed & (1U << 5U)) != 0U;
    in.pause_or_start = (pressed & (1U << 6U)) != 0U;
    bus->set_input(in, *cpu);
}
#endif

}  // namespace

FrameStats analyze_framebuffer(const Vdp& vdp) noexcept {
    FrameStats stats{};
    const auto& fb = vdp.framebuffer();
    const int vx = vdp.viewport_x();
    const int vy = vdp.viewport_y();
    const int vw = vdp.visible_width();
    const int vh = vdp.visible_height();

    stats.backdrop_color = fb[static_cast<size_t>(vy) * Vdp::kMaxWidth + static_cast<size_t>(vx)];
    std::array<uint32_t, 64> seen{};
    size_t seen_count = 0;

    for (int y = 0; y < vh; ++y) {
        for (int x = 0; x < vw; ++x) {
            const uint32_t px =
                fb[static_cast<size_t>(vy + y) * Vdp::kMaxWidth + static_cast<size_t>(vx + x)];
            if (px != stats.backdrop_color) {
                ++stats.non_backdrop_pixels;
            }
            bool found = false;
            for (size_t k = 0; k < seen_count; ++k) {
                if (seen[k] == px) {
                    found = true;
                    break;
                }
            }
            if (!found && seen_count < seen.size()) {
                seen[seen_count++] = px;
            }
        }
    }
    stats.distinct_colors = seen_count;
    return stats;
}

bool write_framebuffer_ppm(const std::filesystem::path& path, const Vdp& vdp) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    const auto& fb = vdp.framebuffer();
    const int vx = vdp.viewport_x();
    const int vy = vdp.viewport_y();
    const int vw = vdp.visible_width();
    const int vh = vdp.visible_height();

    out << "P6\n" << vw << " " << vh << "\n255\n";
    for (int y = 0; y < vh; ++y) {
        for (int x = 0; x < vw; ++x) {
            const uint32_t px =
                fb[static_cast<size_t>(vy + y) * Vdp::kMaxWidth + static_cast<size_t>(vx + x)];
            const char rgb[3] = {
                static_cast<char>(px & 0xFFU),
                static_cast<char>((px >> 8U) & 0xFFU),
                static_cast<char>((px >> 16U) & 0xFFU),
            };
            out.write(rgb, 3);
        }
    }
    return out.good();
}

bool parse_runner_args(int argc, char** argv, RunnerOptions& opts, int& exit_code) {
    exit_code = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (dragon::parse_display_flag(argc, argv, i, opts)) {
            continue;
        }
        auto need_val = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: missing argument for %s\n", flag);
                exit_code = 2;
                return nullptr;
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            std::printf(
                "Usage: sms_runner [--rom <file.sms|.gg>] [--headless --frames N] [--verify "
                "[--max-fallbacks N]] "
                "[--dump-ppm <out.ppm>] [--fullscreen] [--crt] [--save-state <path>] "
                "[--load-state <path>] [--interpreter|--recompiled]\n");
            return false;
        } else if (arg == "--rom") {
            const char* v = need_val("--rom");
            if (!v)
                return false;
            opts.rom_path = v;
        } else if (arg == "--save") {
            const char* v = need_val("--save");
            if (!v)
                return false;
            opts.save_path = v;
        } else if (arg == "--save-state") {
            const char* v = need_val("--save-state");
            if (!v)
                return false;
            opts.save_state_path = v;
        } else if (arg == "--load-state") {
            const char* v = need_val("--load-state");
            if (!v)
                return false;
            opts.load_state_path = v;
        } else if (arg == "--headless") {
            opts.headless = true;
        } else if (arg == "--frames") {
            const char* v = need_val("--frames");
            if (!v)
                return false;
            opts.headless_frames = std::strtoull(v, nullptr, 10);
        } else if (arg == "--headlessframes" || arg == "--headless-frames") {
            const char* v = need_val(arg.c_str());
            if (!v)
                return false;
            opts.headless = true;
            opts.headless_frames = std::strtoull(v, nullptr, 10);
        } else if (arg == "--press-start-frame" || arg == "--press-start") {
            const char* v = need_val(arg.c_str());
            if (!v)
                return false;
            opts.press_start_frame = std::strtoull(v, nullptr, 10);
        } else if (arg == "--dump-ppm") {
            const char* v = need_val("--dump-ppm");
            if (!v)
                return false;
            opts.dump_ppm_path = v;
        } else if (arg == "--verify") {
            opts.mode = RunMode::Verify;
        } else if (arg == "--max-fallbacks" && i + 1 < argc) {
            opts.max_fallbacks = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--interpreter" || arg == "--interp") {
            opts.mode = RunMode::Interpreter;
        } else if (arg == "--recompiled" || arg == "--recomp") {
            opts.mode = RunMode::Recompiled;
        } else if (!arg.empty() && arg[0] != '-' && opts.rom_path.empty()) {
            opts.rom_path = arg;
        }
    }
    return true;
}

namespace {

void run_recompiled(SmsCpuState& cpu, Bus& bus, const RunnerOptions& opts, uint64_t frames) {
    HeadlessFrameCtx hctx{};
    hctx.opts = &opts;
    hctx.target_frames = frames;
    headless_apply_input(cpu, bus, opts, 0U);
    bus.set_frame_callback(headless_on_frame, &hctx);
    while (!bus.stop_requested()) {
        if (sms_runtime_dispatch(&cpu, cpu.pc, cpu.pc) != 0) {
            break;
        }
    }
    bus.set_frame_callback(nullptr, nullptr);
}

void run_interpreted(SmsCpuState& cpu, Bus& bus, const RunnerOptions& opts, uint64_t frames) {
    for (uint64_t f = 0; f < frames; ++f) {
        headless_apply_input(cpu, bus, opts, f);
        run_frame_interpreter(cpu, bus);
    }
}

std::vector<dragon::MemoryRegion> verify_regions(Bus& bus) {
    using dragon::memory_region;
    using dragon::memory_region_at;
    // Work RAM answers at $C000-$DFFF (and mirrors at $E000-$FFFF).
    return {memory_region_at(0xC000U, "WRAM", bus.wram(), Bus::kWramSize),
            memory_region("VRAM", bus.vdp().state().vram),
            memory_region("CRAM", bus.vdp().state().cram),
            memory_region("framebuffer", bus.vdp().framebuffer())};
}

// Brings the interpreter to the cycle the recompiled run stopped at, applying
// the scripted input at the same frame boundaries. Running it to the frame
// count instead would stop it exactly on the boundary while the recompiled side
// stops at its next poll, a little past it, and the two RAM images would be
// compared a few instructions apart.
void run_interpreted_to_cycle(SmsCpuState& cpu, Bus& bus, const RunnerOptions& opts,
                              uint64_t target_cycles) {
    HeadlessFrameCtx hctx{};
    hctx.opts = &opts;
    hctx.target_frames = UINT64_MAX;  // the cycle target ends the run
    headless_apply_input(cpu, bus, opts, 0U);
    bus.set_frame_callback(headless_on_frame, &hctx);
    while (cpu.cycles < target_cycles && !bus.stop_requested()) {
        step_instruction(cpu, bus);
    }
    bus.set_frame_callback(nullptr, nullptr);
}

int run_verify_mode(const RunnerOptions& opts) {
    if (opts.dispatch_table == nullptr || opts.dispatch_count == 0U) {
        std::fprintf(stderr, "verify error: this binary has no recompiled code\n");
        return 1;
    }
    const uint64_t frames =
        opts.headless_frames > 0U ? opts.headless_frames : dragon::kDefaultVerifyFrames;

    struct Machine {
        Bus bus;
        SmsCpuState cpu{};
    };
    const auto recomp = std::make_unique<Machine>();
    const auto interp = std::make_unique<Machine>();
    for (Machine* m : {recomp.get(), interp.get()}) {
        std::string err;
        if (!m->bus.cartridge().load_from_file(opts.rom_path, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 1;
        }
        m->bus.cartridge().load_sram(opts.save_path.empty() ? default_save_path(opts.rom_path)
                                                            : opts.save_path);
        m->bus.reset(m->cpu);
        if (!opts.load_state_path.empty() && !m->bus.load_state(opts.load_state_path, m->cpu)) {
            std::fprintf(stderr, "verify error: cannot load %s\n",
                         opts.load_state_path.string().c_str());
            return 1;
        }
    }
    recomp->bus.set_dispatch_table(opts.dispatch_table, opts.dispatch_count);

    run_recompiled(recomp->cpu, recomp->bus, opts, frames);
    run_interpreted_to_cycle(interp->cpu, interp->bus, opts, recomp->cpu.cycles);

    const dragon::DeadStack dead_stack{
        std::min(recomp->bus.stack_floor(), interp->bus.stack_floor()),
        std::max(recomp->cpu.sp, interp->cpu.sp)};
    return dragon::report_verify(verify_regions(recomp->bus), verify_regions(interp->bus), frames,
                                 recomp->bus.fallback_count(), opts.max_fallbacks, dead_stack);
}

}  // namespace

int run_sms_app(const RunnerOptions& opts) {
    if (opts.rom_path.empty()) {
        std::fprintf(stderr, "error: no ROM specified (pass --rom <file.sms|.gg>)\n");
        return 1;
    }

    if (opts.mode == RunMode::Verify) {
        return run_verify_mode(opts);
    }

    Bus bus;
    std::string err;
    if (!bus.cartridge().load_from_file(opts.rom_path, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }

    const std::filesystem::path save_path =
        opts.save_path.empty() ? default_save_path(opts.rom_path) : opts.save_path;
    bus.cartridge().load_sram(save_path);

    SmsCpuState cpu{};
    bus.reset(cpu);
    bus.set_dispatch_table(opts.dispatch_table, opts.dispatch_count);

    if (!opts.load_state_path.empty() && std::filesystem::exists(opts.load_state_path)) {
        bus.load_state(opts.load_state_path, cpu);
    } else if (!opts.save_state_path.empty() && std::filesystem::exists(opts.save_state_path)) {
        bus.load_state(opts.save_state_path, cpu);
    }

    const bool use_recomp = (opts.mode == RunMode::Recompiled && opts.dispatch_table != nullptr &&
                             opts.dispatch_count > 0U);

    // Headless execution mode (CI & automated ROM verification)
    if (opts.headless) {
        const uint64_t frames = (opts.headless_frames > 0U) ? opts.headless_frames : 60U;
        if (use_recomp) {
            run_recompiled(cpu, bus, opts, frames);
        } else {
            run_interpreted(cpu, bus, opts, frames);
        }

        if (!opts.dump_ppm_path.empty()) {
            write_framebuffer_ppm(opts.dump_ppm_path, bus.vdp());
        }
        const FrameStats st = analyze_framebuffer(bus.vdp());
        std::printf(
            "SMS/GG headless done: %llu frames, %zu non-backdrop px, %zu distinct colors, "
            "%llu fallbacks\n",
            static_cast<unsigned long long>(frames), st.non_backdrop_pixels, st.distinct_colors,
            static_cast<unsigned long long>(bus.fallback_count()));

        bus.cartridge().save_sram(save_path);
        if (!opts.save_state_path.empty()) {
            bus.save_state(opts.save_state_path, cpu);
        }
        return 0;
    }

#if !defined(DRAGON_HAVE_SDL3) || !DRAGON_HAVE_SDL3
    std::fprintf(stderr, "error: built without SDL3; run with --headless\n");
    return 1;
#else
    dragon::frontend::HostConfig host;
    host.title = opts.window_title;
    host.console_id = "sms";
    host.window_width = bus.vdp().visible_width() * opts.window_scale;
    host.window_height = bus.vdp().visible_height() * opts.window_scale;
    host.fullscreen = opts.fullscreen;
    host.vsync = true;
    host.pixel_format = SDL_PIXELFORMAT_RGBA32;
    host.target_aspect =
        (bus.cartridge().system_type() == SystemType::GameGear) ? (10.0f / 9.0f) : (4.0f / 3.0f);
    host.aspect_ratio = opts.aspect_ratio;
    host.crt_filter = opts.crt_filter;
    host.audio_rate = static_cast<int>(Psg::kSampleRate);
    host.audio_max_queued_bytes = 48000 * 4 / 5;
    host.frame_ns = 16'688'000ULL;  // ~59.92 Hz NTSC
    host.rom_path = opts.rom_path;
    host.save_state_path = opts.save_state_path;
    host.load_state_path = opts.load_state_path;
    host.state_slot = opts.state_slot;

    SdlFrameCtx sctx{};
    sctx.opts = &opts;
    if (!sctx.host.open(host)) {
        return 1;
    }

    if (use_recomp) {
        bus.set_frame_callback(sdl_poll_and_present, &sctx);
        while (!bus.stop_requested()) {
            if (sms_runtime_dispatch(&cpu, cpu.pc, cpu.pc) != 0) {
                break;
            }
        }
        bus.set_frame_callback(nullptr, nullptr);
    } else {
        while (!bus.stop_requested()) {
            run_frame_interpreter(cpu, bus);
            sdl_poll_and_present(&cpu, &bus, &sctx);
        }
    }

    bus.cartridge().save_sram(save_path);
    if (!opts.save_state_path.empty()) {
        bus.save_state(opts.save_state_path, cpu);
    }

    return 0;
#endif
}

}  // namespace dragon::sms
