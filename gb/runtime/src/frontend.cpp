#include "gb/frontend.h"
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
#include "gb/cartridge.h"
#include "gb/interpreter.h"

#if defined(DRAGON_HAVE_SDL3)
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::gb {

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

    const std::string header = "P6\n160 144\n255\n";
    out.write(header.data(), static_cast<std::streamsize>(header.size()));

    std::array<uint8_t, Ppu::kScreenWidth * 3> row_buf{};
    for (uint32_t y = 0; y < Ppu::kScreenHeight; ++y) {
        for (uint32_t x = 0; x < Ppu::kScreenWidth; ++x) {
            const uint32_t rgba = fb[static_cast<size_t>(y) * Ppu::kScreenWidth + x];
            // RGBA format: r in low byte, g in byte 1, b in byte 2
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
        "usage: %s [options] [rom.gb|rom.gbc]\n"
        "options:\n"
        "  --recomp               Run statically recompiled C99 code\n"
        "  --interp               Run CPU interpreter mode (default)\n"
        "  --rom <path>           Override path to Game Boy ROM file\n"
        "  --save-path <path>     Path to battery-backed SRAM (.sav)\n"
        "  --state-slot <N>       Select initial save state slot (0-9, default: 1)\n"
        "  --load-state <path>    Load save state file on launch\n"
        "  --save-state <path>    Save state file path\n"
        "  --verify               Run recompiled and interpreter, compare memory\n"
        "  --max-fallbacks <N>    Interpreter fallbacks --verify tolerates (default 0)\n"
        "  --headlessframes <N>   Run N frames without SDL window, then exit\n"
        "  --headless-frames <N>  Alias for --headlessframes <N>\n"
        "  --press-start <frame>  Press Start button at frame <frame> (for 8 frames)\n"
        "  --dump-ppm <file.ppm>  Write final 160x144 framebuffer to a binary PPM file\n"
        "  --scale <S>            Window integer scale factor (default: 4 -> 640x576)\n"
        "  --fullscreen           Launch in fullscreen mode (toggle: F11 / Alt+Enter)\n"
        "  --no-aspect, --stretch Disable 10:9 aspect ratio correction (toggle: F8)\n"
        "  --crt, --scanlines     Enable CRT retro scanlines effect (toggle: F9)\n"
        "  --classic              Use classic pea-green DMG palette\n"
        "  -h, --help             Show this help message\n",
        prog);
}

struct FrameHookContext {
    const RunnerOptions* opts = nullptr;
    uint64_t completed_frames = 0;
    bool should_quit = false;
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

    uint8_t scripted_buttons = 0U;
    if (ctx->opts->press_start_frame > 0ULL && frame >= ctx->opts->press_start_frame &&
        frame < ctx->opts->press_start_frame + 8ULL) {
        scripted_buttons |= kButtonStart;
    }

    if (ctx->opts->headless) {
        bus->set_joypad(scripted_buttons);
        bus->apu().clear_samples();
        if (ctx->opts->headless_frames > 0ULL && frame >= ctx->opts->headless_frames) {
            ctx->should_quit = true;
            cpu->halted = 1;
        }
        return;
    }

#if defined(DRAGON_HAVE_SDL3)
    bus->sync_apu(cpu->cycles);
    const auto samples = bus->apu().samples();
    ctx->host.queue_audio(samples.data(), samples.size());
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

        uint8_t current_buttons = scripted_buttons;
        current_buttons |= static_cast<uint8_t>(ctx->host.input().poll());

        bus->set_joypad(current_buttons);

        // Upload framebuffer to texture
        ctx->host.present(bus->ppu().framebuffer().data(), static_cast<int>(Ppu::kScreenWidth),
                          static_cast<int>(Ppu::kScreenHeight));

        ctx->host.pace();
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
        } else if (arg == "--classic") {
            opts.classic_palette = true;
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
        } else if (RecompFunc fn = bus.lookup_function(cpu.pc, bus.current_rom_bank())) {
            fn(&cpu);
        } else if (opts.reset_func && cpu.pc == 0x0100U) {
            opts.reset_func(&cpu);
        } else {
            gb_runtime_dispatch(&cpu, cpu.pc, cpu.pc);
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
        if (interp->bus.ppu().consume_frame_complete()) {
            interp->bus.on_frame_complete(&interp->cpu);
        }
    }
    const dragon::DeadStack dead_stack{
        std::min(recomp->bus.stack_floor(), interp->bus.stack_floor()),
        std::max(recomp->cpu.sp, interp->cpu.sp)};
    return dragon::report_verify(recomp->bus.memory_regions(), interp->bus.memory_regions(),
                                 opts.headless_frames, recomp->bus.fallback_count(),
                                 opts.max_fallbacks, dead_stack);
}

}  // namespace

int run_gb_app(const RunnerOptions& opts) {
    if (opts.rom_path.empty()) {
        std::fprintf(stderr, "error: no ROM file specified\n");
        return 1;
    }

    Cartridge cart;
    try {
        cart = load_gb_rom(opts.rom_path, opts.expected_sha1);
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
    bus.ppu().set_dmg_palette_classic(opts.classic_palette);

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
        host.console_id = "gb";
        host.window_width = static_cast<int>(Ppu::kScreenWidth) * opts.window_scale;
        host.window_height = static_cast<int>(Ppu::kScreenHeight) * opts.window_scale;
        host.fullscreen = opts.fullscreen;
        host.pixel_format = SDL_PIXELFORMAT_RGBA32;
        host.target_aspect = 10.0f / 9.0f;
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

    // Main execution loop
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

}  // namespace dragon::gb
