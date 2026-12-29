#include "gba/frontend.h"
#include "dragon/host_options.h"
#include "dragon/verify.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "dragon/save_state.h"
#include "gba/cartridge.h"
#include "gba/interpreter.h"

#if defined(DRAGON_HAVE_SDL3)
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::gba {

FrameStats analyze_framebuffer(
    const std::array<uint32_t, Ppu::kScreenWidth * Ppu::kScreenHeight>& fb) noexcept {
    FrameStats stats;
    stats.backdrop_color = fb[0];

    std::array<uint32_t, 64> seen_colors{};
    size_t seen_count = 0;

    for (uint32_t px : fb) {
        if (px != stats.backdrop_color) {
            ++stats.non_backdrop_pixels;
        }
        bool found = false;
        for (size_t i = 0; i < seen_count; ++i) {
            if (seen_colors[i] == px) {
                found = true;
                break;
            }
        }
        if (!found && seen_count < seen_colors.size()) {
            seen_colors[seen_count++] = px;
        }
    }

    stats.distinct_colors = seen_count;
    return stats;
}

bool write_framebuffer_ppm(const std::filesystem::path& path,
                           const std::array<uint32_t, Ppu::kScreenWidth * Ppu::kScreenHeight>& fb) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }

    const std::string header = "P6\n240 160\n255\n";
    out.write(header.data(), static_cast<std::streamsize>(header.size()));

    std::array<uint8_t, Ppu::kScreenWidth * 3> row_buf{};
    for (uint32_t y = 0; y < Ppu::kScreenHeight; ++y) {
        for (uint32_t x = 0; x < Ppu::kScreenWidth; ++x) {
            const uint32_t rgba = fb[static_cast<size_t>(y) * Ppu::kScreenWidth + x];
            row_buf[static_cast<size_t>(x) * 3U + 0U] = static_cast<uint8_t>(rgba & 0xFFU);
            row_buf[static_cast<size_t>(x) * 3U + 1U] = static_cast<uint8_t>((rgba >> 8U) & 0xFFU);
            row_buf[static_cast<size_t>(x) * 3U + 2U] = static_cast<uint8_t>((rgba >> 16U) & 0xFFU);
        }
        out.write(reinterpret_cast<const char*>(row_buf.data()),
                  static_cast<std::streamsize>(row_buf.size()));
    }

    return out.good();
}

namespace {

void print_runner_usage(const char* prog) {
    std::printf(
        "usage: %s [options] [rom.gba]\n"
        "options:\n"
        "  --recomp               Run statically recompiled C99 code\n"
        "  --interp               Run CPU interpreter mode (default)\n"
        "  --rom <path>           Override path to Game Boy Advance ROM file\n"
        "  --save-path <path>     Path to battery-backed save (.sav)\n"
        "  --state-slot <N>       Select initial save state slot (0-9, default: 1)\n"
        "  --load-state <path>    Load save state file on launch\n"
        "  --save-state <path>    Save state file path\n"
        "  --verify               Run recompiled and interpreter, compare memory\n"
        "  --max-fallbacks <N>    Interpreter fallbacks --verify tolerates (default 0)\n"
        "  --headlessframes <N>   Run N frames without SDL window, then exit\n"
        "  --headless-frames <N>  Alias for --headlessframes <N>\n"
        "  --press-start <frame>  Press Start button at frame <frame> (for 8 frames)\n"
        "  --dump-ppm <file.ppm>  Write final 240x160 framebuffer to a binary PPM file\n"
        "  --scale <S>            Window integer scale factor (default: 3 -> 720x480)\n"
        "  --fullscreen           Launch in fullscreen mode (toggle: F11 / Alt+Enter)\n"
        "  --no-aspect, --stretch Disable 3:2 aspect ratio correction (toggle: F8)\n"
        "  --crt, --scanlines     Enable CRT retro scanlines effect (toggle: F9)\n"
        "  -h, --help             Show this help message\n",
        prog);
}

#if defined(DRAGON_HAVE_SDL3)
constexpr uint64_t kAudioChannels = 2U;
constexpr uint64_t kAudioBytesPerSec = Apu::kSampleRate * kAudioChannels * sizeof(int16_t);
constexpr uint64_t kAudioTargetNs = 70'000'000ULL;  // audio kept queued ahead of the device
#endif

struct FrameHookContext {
    const RunnerOptions* opts = nullptr;
    uint64_t completed_frames = 0;
    bool should_quit = false;
    bool audio_primed = false;
    bool audio_master = true;
    int audio_prev_queued = -1;
    int audio_stalled_frames = 0;
#if defined(DRAGON_HAVE_SDL3)
    dragon::SdlHost host;
#endif
};

void on_frame_hook(CpuState* cpu, Bus* bus, void* user_data) {
    auto* ctx = static_cast<FrameHookContext*>(user_data);
    if (!ctx || !ctx->opts)
        return;

    ctx->completed_frames++;
    const uint64_t frame = ctx->completed_frames;

    uint16_t scripted_buttons = 0U;
    if (ctx->opts->press_start_frame > 0ULL && frame >= ctx->opts->press_start_frame &&
        frame < ctx->opts->press_start_frame + 8ULL) {
        scripted_buttons |= kButtonStart;
    }

    if (ctx->opts->headless) {
        bus->set_keypad(scripted_buttons);
        bus->apu().clear_samples();
        if (ctx->opts->headless_frames > 0ULL && frame >= ctx->opts->headless_frames) {
            ctx->should_quit = true;
            cpu->halted = 1U;
        }
        return;
    }

#if defined(DRAGON_HAVE_SDL3)
    bus->sync_hardware(cpu->cycles);
    if (ctx->host.audio_stream()) {
        // Audio is the master clock: keep ~kAudioTargetNs of audio queued (primed with silence on
        // the first frame) so one slow frame cannot starve the device, and never drop/clear a
        // running queue (that is what produced pops and the 1 s lag when the queue was allowed to
        // balloon).
        if (!ctx->audio_primed) {
            ctx->audio_primed = true;
            const size_t prime_frames =
                static_cast<size_t>(Apu::kSampleRate) * kAudioTargetNs / 1'000'000'000ULL;
            const std::vector<int16_t> silence(prime_frames * kAudioChannels, 0);
            SDL_PutAudioStreamData(ctx->host.audio_stream(), silence.data(),
                                   static_cast<int>(silence.size() * sizeof(int16_t)));
        }
        const auto samples = bus->apu().samples();
        const int queued_before = SDL_GetAudioStreamQueued(ctx->host.audio_stream());
        constexpr int kMaxQueuedBytes =
            static_cast<int>(kAudioBytesPerSec / 4U);  // 250 ms hard cap
        if (!samples.empty() && queued_before < kMaxQueuedBytes) {
            SDL_PutAudioStreamData(ctx->host.audio_stream(), samples.data(),
                                   static_cast<int>(samples.size() * sizeof(int16_t)));
        }
        // Detect a device that is not consuming data (paused/suspended/disconnected) so we fall
        // back to wall-clock pacing instead of throttling forever on a queue that never drains.
        const int queued_after = SDL_GetAudioStreamQueued(ctx->host.audio_stream());
        if (ctx->audio_prev_queued >= 0 && queued_before >= ctx->audio_prev_queued &&
            ctx->audio_prev_queued > 0) {
            ctx->audio_stalled_frames++;
        } else {
            ctx->audio_stalled_frames = 0;
        }
        ctx->audio_prev_queued = queued_after;
        ctx->audio_master = ctx->audio_stalled_frames < 120;
    }
    bus->apu().clear_samples();

    if (ctx->host.is_open()) {
        const bool running = ctx->host.pump(
            [&](const std::filesystem::path& p) { return bus->save_state(*cpu, p); },
            [&](const std::filesystem::path& p) { return bus->load_state(*cpu, p); });
        if (!running) {
            ctx->should_quit = true;
            cpu->halted = 1U;
            return;
        }

        uint16_t current_buttons = scripted_buttons;
        current_buttons |= static_cast<uint16_t>(ctx->host.input().poll());

        bus->set_keypad(current_buttons);

        ctx->host.present(bus->ppu().framebuffer().data(), static_cast<int>(Ppu::kScreenWidth),
                          static_cast<int>(Ppu::kScreenHeight));

        constexpr uint64_t kFrameDurationNs = 16'742'706ULL;  // ~59.7275 Hz
        if (ctx->host.audio_stream() && ctx->audio_master) {
            // Audio-driven pacing: sleep only while more than the target amount of audio is queued.
            // The audio hardware clock then sets the emulation speed, so there is no drift between
            // the video timer and the sound card (no periodic underruns or overruns).
            const int64_t target_bytes =
                static_cast<int64_t>(kAudioBytesPerSec * kAudioTargetNs / 1'000'000'000ULL);
            const int64_t excess_bytes =
                static_cast<int64_t>(SDL_GetAudioStreamQueued(ctx->host.audio_stream())) -
                target_bytes;
            if (excess_bytes > 0) {
                uint64_t delay_ns =
                    static_cast<uint64_t>(excess_bytes) * 1'000'000'000ULL / kAudioBytesPerSec;
                delay_ns = std::min<uint64_t>(delay_ns, kFrameDurationNs * 2ULL);
                SDL_DelayNS(delay_ns);
            }
            ctx->host.reset_pacing();
        } else {
            // Wall-clock pacing: no audio device is consuming.
            ctx->host.pace();
        }
    }
#endif
}

}  // namespace

bool parse_runner_args(int argc, char** argv, RunnerOptions& opts, int& exit_code) {
    exit_code = 0;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (dragon::parse_display_flag(argc, argv, i, opts)) {
            continue;
        }
        if (arg == "-h" || arg == "--help") {
            print_runner_usage(argv[0]);
            return false;
        }
        if (arg == "--verify") {
            opts.mode = RunMode::Verify;
        } else if (arg == "--max-fallbacks" && i + 1 < argc) {
            opts.max_fallbacks = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--recomp") {
            opts.mode = RunMode::Recompiled;
        } else if (arg == "--interp") {
            opts.mode = RunMode::Interpreter;
        } else if (arg == "--rom") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --rom requires a path\n");
                exit_code = 2;
                return false;
            }
            opts.rom_path = argv[++i];
        } else if (arg == "--save-path" || arg == "--save") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s requires a path\n", argv[i]);
                exit_code = 2;
                return false;
            }
            opts.save_path = argv[++i];
        } else if (arg == "--load-state") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --load-state requires a path\n");
                exit_code = 2;
                return false;
            }
            opts.load_state_path = argv[++i];
        } else if (arg == "--save-state") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --save-state requires a path\n");
                exit_code = 2;
                return false;
            }
            opts.save_state_path = argv[++i];
        } else if (arg == "--headlessframes" || arg == "--headless-frames") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s requires a frame count\n", argv[i]);
                exit_code = 2;
                return false;
            }
            opts.headless = true;
            opts.headless_frames = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--press-start") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --press-start requires a frame number\n");
                exit_code = 2;
                return false;
            }
            opts.press_start_frame = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--dump-ppm") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --dump-ppm requires a file path\n");
                exit_code = 2;
                return false;
            }
            opts.dump_ppm_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            opts.rom_path = argv[i];
        } else {
            std::fprintf(stderr, "warning: unrecognized option %s\n", argv[i]);
        }
    }
    return true;
}

namespace {

void run_recompiled(CpuState& cpu, Bus& bus, const FrameHookContext& ctx,
                    const RunnerOptions& opts) {
    if (opts.dispatch_count > 0U) {
        bus.set_dispatch_table(opts.dispatch_table, opts.dispatch_count);
    }
    while (!ctx.should_quit) {
        if (cpu.halted) {
            cpu_step(cpu);
        } else if (RecompFunc fn = bus.lookup_function(cpu.r[15], cpu.thumb)) {
            fn(&cpu);
        } else if (opts.reset_func && cpu.r[15] == 0x08000000U && cpu.thumb == 0U) {
            opts.reset_func(&cpu);
        } else {
            // gba_runtime_dispatch re-derives the thumb state from bit 0 of
            // `target` (the BX/dispatch_pc convention: an odd address means
            // Thumb). cpu.r[15] itself carries no such tag -- it is already
            // mode-resolved and thus always even -- so the current thumb flag
            // must be folded in here, the same way emit_function's dispatch_pc
            // fallback does it, or a Thumb resume (e.g. after Halt wakes into
            // an uncompiled function) is silently reinterpreted as ARM.
            gba_runtime_dispatch(&cpu, cpu.r[15] | (cpu.thumb ? 1U : 0U), cpu.r[15]);
        }
        if (bus.ppu().consume_frame_complete()) {
            bus.on_frame_complete(&cpu);
        }
    }
}

void run_interpreted(CpuState& cpu, Bus& bus, const FrameHookContext& ctx) {
    while (!ctx.should_quit) {
        cpu_step(cpu);
        if (bus.ppu().consume_frame_complete()) {
            bus.on_frame_complete(&cpu);
        }
    }
}

int run_verify_mode(const RunnerOptions& requested, const Cartridge& cart) {
    if (requested.dispatch_count == 0U && !requested.reset_func) {
        std::fprintf(stderr, "verify error: this binary has no recompiled code\n");
        return 1;
    }
    RunnerOptions opts = requested;
    opts.headless = true;
    if (opts.headless_frames == 0U) {
        opts.headless_frames = dragon::kDefaultVerifyFrames;
    }

    struct Machine {
        Bus bus;
        CpuState cpu{};
        FrameHookContext ctx;
    };
    const auto recomp = std::make_unique<Machine>();
    const auto interp = std::make_unique<Machine>();
    for (Machine* m : {recomp.get(), interp.get()}) {
        m->bus.load_cartridge(cart);
        cpu_init(m->cpu, &m->bus);
        if (!opts.load_state_path.empty() && !m->bus.load_state(m->cpu, opts.load_state_path)) {
            std::fprintf(stderr, "verify error: cannot load %s\n",
                         opts.load_state_path.string().c_str());
            return 1;
        }
        m->ctx.opts = &opts;
        m->bus.set_frame_callback(on_frame_hook, &m->ctx);
    }

    run_recompiled(recomp->cpu, recomp->bus, recomp->ctx, opts);
    // Recompiled code notices the stop at its next poll, a little after the
    // frame boundary, so the interpreter runs to that same cycle rather than to
    // the frame count (which would halt it at the boundary).
    RunnerOptions unbounded = opts;
    unbounded.headless_frames = 0;
    interp->ctx.opts = &unbounded;
    while (interp->cpu.cycles < recomp->cpu.cycles) {
        cpu_step(interp->cpu);
        // The interpreter writes through Bus::write*() and not the gba_bus_write*()
        // shims, so it never updates the low-water mark on its own: sample it at
        // every instruction boundary instead.
        interp->bus.note_stack(interp->cpu.r[13]);
        if (interp->bus.ppu().consume_frame_complete()) {
            interp->bus.on_frame_complete(&interp->cpu);
        }
    }
    // Bytes below the lower of the two stack pointers, down to the deepest the
    // stack ever reached, are scratch neither machine can be expected to leave
    // in the same state; everything else is compared byte for byte.
    const dragon::DeadStack dead_stack{
        std::min(recomp->bus.stack_floor(), interp->bus.stack_floor()),
        std::max(recomp->cpu.r[13], interp->cpu.r[13])};
    return dragon::report_verify(recomp->bus.memory_regions(), interp->bus.memory_regions(),
                                 opts.headless_frames, recomp->bus.fallback_count(),
                                 opts.max_fallbacks, dead_stack);
}

}  // namespace

int run_gba_app(const RunnerOptions& opts) {
    if (opts.rom_path.empty()) {
        std::fprintf(stderr, "error: no ROM file specified\n");
        return 1;
    }

    Cartridge cart;
    try {
        cart = load_gba_rom(opts.rom_path, opts.expected_sha1);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error loading ROM '%s': %s\n", opts.rom_path.string().c_str(),
                     e.what());
        return 1;
    }

    if (opts.mode == RunMode::Verify) {
        return run_verify_mode(opts, cart);
    }

    Bus bus;
    bus.load_cartridge(cart);

    std::filesystem::path save_file = opts.save_path;
    if (save_file.empty() && !opts.rom_path.empty()) {
        save_file = opts.rom_path;
        save_file.replace_extension(".sav");
    }
    if (bus.has_battery() && !save_file.empty()) {
        bus.load_battery_ram(save_file);
    }

    CpuState cpu{};
    cpu_init(cpu, &bus);

    if (!opts.load_state_path.empty()) {
        if (bus.load_state(cpu, opts.load_state_path)) {
            std::printf("[DragonRecomp] Loaded initial state from %s\n",
                        opts.load_state_path.string().c_str());
        } else {
            std::fprintf(stderr, "[DragonRecomp] Failed to load initial state from %s\n",
                         opts.load_state_path.string().c_str());
        }
    }

    FrameHookContext ctx;
    ctx.opts = &opts;
    bus.set_frame_callback(on_frame_hook, &ctx);

#if defined(DRAGON_HAVE_SDL3)
    if (!opts.headless) {
        std::string win_title = opts.window_title;
        if (!cart.title.empty()) {
            win_title += " - " + cart.title;
        }

        dragon::frontend::HostConfig host;
        host.title = win_title;
        host.console_id = "gba";
        host.window_width = static_cast<int>(Ppu::kScreenWidth) * opts.window_scale;
        host.window_height = static_cast<int>(Ppu::kScreenHeight) * opts.window_scale;
        host.fullscreen = opts.fullscreen;
        host.pixel_format = SDL_PIXELFORMAT_RGBA32;
        host.target_aspect = 3.0f / 2.0f;
        host.aspect_ratio = opts.aspect_ratio;
        host.crt_filter = opts.crt_filter;
        host.crt_style = dragon::frontend::CrtStyle::DimRows;
        host.audio_rate = static_cast<int>(Apu::kSampleRate);
        host.audio_channels = 2;
        host.audio_max_queued_bytes =
            static_cast<int>(Apu::kSampleRate * 2U * sizeof(int16_t) / 4U);
        host.frame_ns = 16'742'706ULL;
        host.rom_path = opts.rom_path;
        host.save_state_path = opts.save_state_path;
        host.load_state_path = opts.load_state_path;
        host.state_slot = opts.state_slot;
        if (!ctx.host.open(host)) {
            return 1;
        }
    }
#else
    if (!opts.headless) {
        std::printf("info: compiled without SDL3; running headless.\n");
    }
#endif

    if (opts.mode == RunMode::Recompiled && (opts.dispatch_count > 0U || opts.reset_func)) {
        run_recompiled(cpu, bus, ctx, opts);
    } else {
        run_interpreted(cpu, bus, ctx);
    }

    if (!opts.dump_ppm_path.empty()) {
        write_framebuffer_ppm(opts.dump_ppm_path, bus.ppu().framebuffer());
    }

    if (bus.has_battery() && !save_file.empty()) {
        bus.save_battery_ram(save_file);
    }

    if (!opts.save_state_path.empty()) {
        if (bus.save_state(cpu, opts.save_state_path)) {
            std::printf("[DragonRecomp] Saved state to %s\n",
                        opts.save_state_path.string().c_str());
        }
    }

#if defined(DRAGON_HAVE_SDL3)
    ctx.host.close();
#endif

    return 0;
}

}  // namespace dragon::gba
