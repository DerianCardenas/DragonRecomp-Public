#include "snes/frontend.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "dragon/host_options.h"
#include "dragon/input.h"
#include "dragon/save_state.h"
#include "snes/cartridge.h"
#include "snes/interpreter.h"

#if defined(DRAGON_HAVE_SDL3)
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::snes {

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

    const std::string header = "P6\n256 224\n255\n";
    out.write(header.data(), static_cast<std::streamsize>(header.size()));

    std::array<uint8_t, Ppu::kScreenWidth * 3> row_buf{};
    for (uint32_t y = 0; y < Ppu::kScreenHeight; ++y) {
        for (uint32_t x = 0; x < Ppu::kScreenWidth; ++x) {
            const uint32_t rgba = fb[static_cast<size_t>(y) * Ppu::kScreenWidth + x];
            row_buf[static_cast<size_t>(x) * 3U + 0U] = static_cast<uint8_t>((rgba >> 24U) & 0xFFU);
            row_buf[static_cast<size_t>(x) * 3U + 1U] = static_cast<uint8_t>((rgba >> 16U) & 0xFFU);
            row_buf[static_cast<size_t>(x) * 3U + 2U] = static_cast<uint8_t>((rgba >> 8U) & 0xFFU);
        }
        out.write(reinterpret_cast<const char*>(row_buf.data()),
                  static_cast<std::streamsize>(row_buf.size()));
    }

    return out.good();
}

namespace {

void print_runner_usage(const char* prog) {
    std::printf(
        "usage: %s [options] [rom.sfc]\n"
        "options:\n"
        "  --recomp               Run statically recompiled C99 code (default when linked)\n"
        "  --interp               Run CPU interpreter mode\n"
        "  --verify               Run lock-step verification\n"
        "  --rom <path>           Override path to SNES ROM file\n"
        "  --save-path <path>     Path to battery-backed SRAM (.sav)\n"
        "  --state-slot <N>       Select initial save state slot (0-9, default: 1)\n"
        "  --load-state <path>    Load save state file on launch\n"
        "  --save-state <path>    Save state file path\n"
        "  --headless             Run without an SDL window\n"
        "  --headless-frames <N>  Run N frames without window, then exit\n"
        "  --headlessframes <N>   Alias for --headless-frames\n"
        "  --press-start <frame>  Press Start button at frame <frame> (for 8 frames)\n"
        "  --dump-ppm <file.ppm>  Write final 256x224 framebuffer to binary PPM\n"
        "  --scale <S>            Window scale factor (default: 3)\n"
        "  --fullscreen           Launch in fullscreen mode (toggle: F11 / Alt+Enter)\n"
        "  --no-aspect, --stretch Disable 4:3 aspect ratio correction (toggle: F8)\n"
        "  --crt, --scanlines     Enable CRT retro scanlines effect (toggle: F9)\n"
        "  -h, --help             Show this help message\n",
        prog);
}

struct FrameHookContext {
    const RunnerOptions* opts = nullptr;
    Bus* bus = nullptr;
    CpuState* cpu = nullptr;
#if defined(DRAGON_HAVE_SDL3)
    dragon::SdlHost host;
#endif
};

void on_frame_hook(void* user_data, uint64_t frame_index) {
    auto* ctx = static_cast<FrameHookContext*>(user_data);
    if (!ctx || !ctx->opts || !ctx->bus || !ctx->cpu) {
        return;
    }

    uint16_t controller_buttons = 0U;
    if (ctx->opts->press_start_frame > 0ULL && frame_index >= ctx->opts->press_start_frame &&
        frame_index < ctx->opts->press_start_frame + 8ULL) {
        controller_buttons |= kButtonStart;
    }

#if defined(DRAGON_HAVE_SDL3)
    if (!ctx->opts->headless) {
        const bool running = ctx->host.pump(
            [&](const std::filesystem::path& p) { return ctx->bus->save_state(*ctx->cpu, p); },
            [&](const std::filesystem::path& p) { return ctx->bus->load_state(*ctx->cpu, p); });
        if (!running) {
            ctx->cpu->halted = 1U;
        }

        controller_buttons |= static_cast<uint16_t>(ctx->host.input().poll());

        if (ctx->host.is_open()) {
            if (ctx->host.has_audio()) {
                std::array<int16_t, 1600> pcm_buf{};  // ~800 stereo pairs
                ctx->bus->apu().render_samples(pcm_buf);
                ctx->host.queue_audio(pcm_buf.data(), pcm_buf.size());
            }
            ctx->host.present(ctx->bus->ppu().framebuffer().data(), 256, 224);
            ctx->host.pace();
        }
    }
#endif

    ctx->bus->set_controller_state(controller_buttons, 0U);
}

}  // namespace

bool parse_runner_args(int argc, char** argv, RunnerOptions& opts, int& exit_code) {
    exit_code = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (dragon::parse_display_flag(argc, argv, i, opts)) {
            continue;
        }
        if (arg == "-h" || arg == "--help") {
            print_runner_usage(argv[0]);
            return false;
        }
        if (arg == "--recomp") {
            opts.mode = RunMode::Recompiled;
        } else if (arg == "--interp") {
            opts.mode = RunMode::Interpreter;
        } else if (arg == "--verify") {
            opts.mode = RunMode::Verify;
        } else if (arg == "--headless") {
            opts.headless = true;
        } else if (arg == "--headless-frames" || arg == "--headlessframes") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s requires an argument\n", argv[i]);
                exit_code = 1;
                return false;
            }
            opts.headless_frames = std::stoull(argv[++i]);
            opts.headless = true;
        } else if (arg == "--press-start") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --press-start requires an argument\n");
                exit_code = 1;
                return false;
            }
            opts.press_start_frame = std::stoull(argv[++i]);
        } else if (arg == "--dump-ppm") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --dump-ppm requires an argument\n");
                exit_code = 1;
                return false;
            }
            opts.dump_ppm_path = argv[++i];
        } else if (arg == "--rom") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --rom requires an argument\n");
                exit_code = 1;
                return false;
            }
            opts.rom_path = argv[++i];
        } else if (arg == "--save-path" || arg == "--save") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s requires an argument\n", argv[i]);
                exit_code = 1;
                return false;
            }
            opts.save_path = argv[++i];
        } else if (arg == "--state-slot" || arg == "--slot") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s requires an argument\n", argv[i]);
                exit_code = 1;
                return false;
            }
            opts.state_slot = std::max(0, std::stoi(argv[++i]));
        } else if (arg == "--load-state") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --load-state requires an argument\n");
                exit_code = 1;
                return false;
            }
            opts.load_state_path = argv[++i];
        } else if (arg == "--save-state") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: --save-state requires an argument\n");
                exit_code = 1;
                return false;
            }
            opts.save_state_path = argv[++i];
        } else if (!arg.starts_with("-")) {
            opts.rom_path = argv[i];
        } else {
            std::fprintf(stderr, "error: unknown option '%s'\n", argv[i]);
            exit_code = 1;
            return false;
        }
    }

    if (opts.rom_path.empty()) {
        std::fprintf(stderr, "error: no ROM path specified\n");
        exit_code = 1;
        return false;
    }
    return true;
}

int run_snes_app(const RunnerOptions& opts) {
    if (!std::filesystem::exists(opts.rom_path)) {
        std::fprintf(stderr, "error: ROM '%s' not found\n", opts.rom_path.string().c_str());
        return 77;
    }

    const Cartridge cart = load_snes_rom(opts.rom_path, opts.expected_sha1);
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

    if (opts.mode == RunMode::Recompiled) {
        bus.set_dispatch_table(opts.dispatch_table, opts.dispatch_count);
        bus.set_stack_trick_targets(opts.stack_trick_targets, opts.stack_trick_count);
    }

    CpuState cpu{};
    cpu_init(cpu, &bus);
    cpu_reset(cpu);

    if (!opts.load_state_path.empty()) {
        if (bus.load_state(cpu, opts.load_state_path)) {
            std::printf("[DragonRecomp] Loaded initial state from %s\n",
                        opts.load_state_path.string().c_str());
        } else {
            std::fprintf(stderr, "[DragonRecomp] Failed to load initial state from %s\n",
                         opts.load_state_path.string().c_str());
        }
    }

#if !defined(DRAGON_HAVE_SDL3)
    if (!opts.headless) {
        std::fprintf(stderr, "error: built without SDL3 support; use --headless\n");
        return 1;
    }
#endif

    const uint64_t max_frames = (opts.headless && opts.headless_frames > 0ULL)
                                    ? opts.headless_frames
                                    : 0xFFFFFFFFFFFFFFFFULL;
    bus.set_max_frames(max_frames);

    FrameHookContext ctx;
    ctx.opts = &opts;
    ctx.bus = &bus;
    ctx.cpu = &cpu;
#if defined(DRAGON_HAVE_SDL3)
    if (!opts.headless) {
        const int win_h = 224 * opts.window_scale;
        const int win_w = opts.aspect_ratio ? ((win_h * 4) / 3) : (256 * opts.window_scale);
        dragon::frontend::HostConfig host;
        host.title = opts.window_title;
        host.console_id = "snes";
        host.window_width = win_w;
        host.window_height = win_h;
        host.fullscreen = opts.fullscreen;
        host.pixel_format = SDL_PIXELFORMAT_RGBA8888;
        host.target_aspect = 4.0f / 3.0f;
        host.aspect_ratio = opts.aspect_ratio;
        host.crt_filter = opts.crt_filter;
        host.crt_style = dragon::frontend::CrtStyle::DimRows;
        host.audio_rate = 48000;
        host.audio_channels = 2;
        host.audio_max_queued_bytes = 48000 * 4;
        host.frame_ns = 16'639'267ULL;
        host.rom_path = opts.rom_path;
        host.save_state_path = opts.save_state_path;
        host.load_state_path = opts.load_state_path;
        host.state_slot = opts.state_slot;
        if (!ctx.host.open(host)) {
            return 1;
        }
    }
#endif

    bus.set_frame_callback(&on_frame_hook, &ctx);
    on_frame_hook(&ctx, 0ULL);

    if (opts.mode == RunMode::Recompiled && opts.dispatch_count > 0U) {
        const uint8_t mflags = cpu_mode_flags(&cpu);
        if (RecompFunc entry_fn = bus.lookup_function(cpu.pb, cpu.pc, mflags)) {
            entry_fn(&cpu);
        } else {
            // Loading a state on launch (--load-state, which is how Studio restores its
            // autosave) drops the CPU wherever the game happened to be, and only entry
            // points have a compiled function of their own. runtime_dispatch() below
            // interprets from there and returns to compiled code at the first address
            // that has one, so this is a slower start, not a failure. Bailing out here
            // was what made a packaged game exit with code 1 as soon as there was an
            // autosave to resume.
            std::fprintf(stderr,
                         "[DragonRecomp] No compiled function at $%02X:%04X (mode %02X); "
                         "starting in the interpreter\n",
                         cpu.pb, cpu.pc, mflags);
        }
        while (!cpu.halted) {
            runtime_dispatch(&cpu, cpu.pb, cpu.pc, snes_addr24(cpu.pb, cpu.pc));
        }
    } else {
        while (!cpu.halted) {
            if (cpu.waiting) {
                cpu.master_cycles = bus.next_scanline_cycle();
                runtime_poll(&cpu);
                continue;
            }
            cpu_step(cpu);
            runtime_poll(&cpu);
        }
    }

#if defined(DRAGON_HAVE_SDL3)
    ctx.host.close();
#endif

    if (!opts.dump_ppm_path.empty()) {
        if (!write_framebuffer_ppm(opts.dump_ppm_path, bus.ppu().framebuffer())) {
            std::fprintf(stderr, "error: failed to write PPM file '%s'\n",
                         opts.dump_ppm_path.string().c_str());
            return 1;
        }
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

    return 0;
}

}  // namespace dragon::snes
