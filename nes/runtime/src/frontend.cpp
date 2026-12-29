#include "nes/frontend.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <string>
#include <vector>

#include "dragon/host_options.h"
#include "dragon/save_state.h"
#include "nes/cartridge.h"
#include "nes/interpreter.h"

#if defined(DRAGON_HAVE_SDL3)
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::nes {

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

    const std::string header = "P6\n256 240\n255\n";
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
        "usage: %s [options] [rom.nes]\n"
        "options:\n"
        "  --recomp               Run statically recompiled C99 code (default when linked)\n"
        "  --interp               Run CPU interpreter mode\n"
        "  --verify               Run lock-step verification (recompiled vs interpreter)\n"
        "  --rom <path>           Override path to iNES ROM file\n"
        "  --save-path <path>     Path to battery-backed SRAM (.sav)\n"
        "  --state-slot <N>       Select initial save state slot (0-9, default: 1)\n"
        "  --load-state <path>    Load save state file on launch\n"
        "  --save-state <path>    Save state file path\n"
        "  --headlessframes <N>   Run N frames without SDL window, then exit\n"
        "  --headless-frames <N>  Alias for --headlessframes <N>\n"
        "  --press-start <frame>  Press Start button at frame <frame> (for 8 frames)\n"
        "  --dump-ppm <file.ppm>  Write final 256x240 framebuffer to a binary PPM file\n"
        "  --scale <S>            Window integer scale factor (default: 3)\n"
        "  --fullscreen           Launch in fullscreen mode (toggle: F11 / Alt+Enter)\n"
        "  --no-aspect, --stretch Disable 4:3 aspect ratio correction (toggle: F8)\n"
        "  --crt, --scanlines     Enable CRT retro scanlines effect (toggle: F9)\n"
        "  -h, --help             Show this help message\n",
        prog);
}

struct FrameHookContext {
    const RunnerOptions* opts = nullptr;
#if defined(DRAGON_HAVE_SDL3)
    dragon::SdlHost host;
#endif
};

void on_frame_hook(CpuState* cpu, Bus* bus, void* user_data) {
    auto* ctx = static_cast<FrameHookContext*>(user_data);
    if (!ctx || !ctx->opts) {
        return;
    }

    const uint64_t frame = bus->completed_frames();
    uint8_t scripted_buttons = 0U;
    if (ctx->opts->press_start_frame > 0ULL && frame >= ctx->opts->press_start_frame &&
        frame < ctx->opts->press_start_frame + 8ULL) {
        scripted_buttons |= kButtonStart;
    }

#if defined(DRAGON_HAVE_SDL3)
    if (!ctx->opts->headless && ctx->host.is_open()) {
        std::array<int16_t, 2048> pcm_buf{};
        if (ctx->host.has_audio()) {
            ctx->host.queue_audio(pcm_buf.data(),
                                  bus->apu().pop_samples(pcm_buf.data(), pcm_buf.size()));
        } else {
            bus->apu().clear_samples();
        }
        ctx->host.present(bus->ppu().framebuffer().data(), static_cast<int>(Ppu::kScreenWidth),
                          static_cast<int>(Ppu::kScreenHeight));

        // On the Vs. System these keys are coins, not state slots.
        const auto coin_keys = [&](SDL_Scancode key) {
            if (!bus->is_vs_system()) {
                return false;
            }
            if (key == SDL_SCANCODE_C || key == SDL_SCANCODE_5 || key == SDL_SCANCODE_6) {
                // Edge-triggered coin insertion: one physical coin per key press.
                // A Vs. System coin acceptor pulses a single $4016 bit for ~40-70ms
                // (nesdev.org/wiki/Vs._System); polling the key level would re-pulse
                // every frame and confuse the game's credit counter.
                // C / 5 = coin slot 1, 6 = coin slot 2.
                bus->insert_coin(key == SDL_SCANCODE_6 ? 1U : 0U);
                return true;
            }
            if (key == SDL_SCANCODE_7) {
                // Service button credit (key 7): alternate Vs. credit input used by
                // some games instead of the coin acceptors.
                bus->insert_service();
                return true;
            }
            return false;
        };
        const bool running = ctx->host.pump(
            [&](const std::filesystem::path& p) { return bus->save_state(*cpu, p); },
            [&](const std::filesystem::path& p) { return bus->load_state(*cpu, p); }, coin_keys);
        if (!running) {
            cpu->halted = 1U;
        }

        uint8_t buttons = scripted_buttons;
        buttons |= static_cast<uint8_t>(ctx->host.input().poll());

        bus->set_controller(0U, buttons);

        // Auto-insert credit at frame 25 for arcade titles to seamlessly advance past attract mode
        if (bus->is_vs_system() && bus->completed_frames() == 25ULL) {
            bus->insert_coin(0U);
        }

        ctx->host.pace();
        return;
    }
#endif

    if (ctx->opts->press_start_frame > 0ULL) {
        bus->set_controller(0U, scripted_buttons);
    }
}

int run_verify_mode(const RunnerOptions& opts, const Cartridge& cart) {
    Bus recomp_bus;
    recomp_bus.load_cartridge(cart);
    recomp_bus.set_dispatch_table(opts.dispatch_table, opts.dispatch_count);
    CpuState recomp_cpu{};
    cpu_init(recomp_cpu, &recomp_bus);
    cpu_reset(recomp_cpu);

    Bus interp_bus;
    interp_bus.load_cartridge(cart);
    CpuState interp_cpu{};
    cpu_init(interp_cpu, &interp_bus);
    cpu_reset(interp_cpu);

    const uint64_t total_frames = (opts.headless_frames > 0ULL) ? opts.headless_frames : 180ULL;
    recomp_bus.set_max_frames(total_frames);

    FrameHookContext ctx;
    ctx.opts = &opts;
    recomp_bus.set_frame_callback(&on_frame_hook, &ctx);
    interp_bus.set_frame_callback(&on_frame_hook, &ctx);

    RecompFunc entry_fn = opts.reset_func;
    if (!entry_fn) {
        entry_fn =
            recomp_bus.lookup_function(recomp_cpu.pc, recomp_bus.current_prg_bank(recomp_cpu.pc));
    }
    if (!entry_fn) {
        std::fprintf(stderr, "verify error: no compiled function for RESET vector $%04X\n",
                     recomp_cpu.pc);
        return 1;
    }

    entry_fn(&recomp_cpu);
    cpu_run_frames_interpreter(interp_cpu, total_frames);

    if (recomp_bus.fallback_count() != 0U) {
        std::fprintf(stderr, "verify error: %u interpreter fallbacks occurred\n",
                     recomp_bus.fallback_count());
        return 1;
    }

    for (uint16_t addr = 0U; addr < 0x0800U; ++addr) {
        if (recomp_bus.peek(addr) != interp_bus.peek(addr)) {
            std::fprintf(stderr, "verify error: RAM mismatch at $%04X (recomp=%02X interp=%02X)\n",
                         addr, recomp_bus.peek(addr), interp_bus.peek(addr));
            return 1;
        }
    }

    if (recomp_bus.ppu().framebuffer() != interp_bus.ppu().framebuffer()) {
        std::fprintf(stderr, "verify error: framebuffer mismatch after %llu frames\n",
                     static_cast<unsigned long long>(total_frames));
        return 1;
    }

    if (!opts.dump_ppm_path.empty()) {
        if (!write_framebuffer_ppm(opts.dump_ppm_path, recomp_bus.ppu().framebuffer())) {
            std::fprintf(stderr, "Failed to write PPM to %s\n",
                         opts.dump_ppm_path.string().c_str());
            return 1;
        }
    }

    std::printf("verify ok: %llu frames matched between recompiled and interpreter (0 fallbacks)\n",
                static_cast<unsigned long long>(total_frames));
    return 0;
}

}  // namespace

bool parse_runner_args(int argc, char** argv, RunnerOptions& opts, int& exit_code) {
    exit_code = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (dragon::parse_display_flag(argc, argv, i, opts)) {
            continue;
        }
        if (arg == "-h" || arg == "--help") {
            print_runner_usage(argv[0]);
            return false;
        }
        if (arg == "--recomp") {
            opts.mode = RunMode::Recompiled;
        } else if (arg == "--interp" || arg == "--interpret-only") {
            opts.mode = RunMode::Interpreter;
        } else if (arg == "--verify") {
            opts.mode = RunMode::Verify;
        } else if ((arg == "--headlessframes" || arg == "--headless-frames") && i + 1 < argc) {
            opts.headless = true;
            opts.headless_frames = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--press-start" && i + 1 < argc) {
            opts.press_start_frame = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--dump-ppm" && i + 1 < argc) {
            opts.dump_ppm_path = argv[++i];
        } else if (arg == "--rom" && i + 1 < argc) {
            opts.rom_path = argv[++i];
        } else if ((arg == "--save-path" || arg == "--save") && i + 1 < argc) {
            opts.save_path = argv[++i];
        } else if (arg == "--load-state" && i + 1 < argc) {
            opts.load_state_path = argv[++i];
        } else if (arg == "--save-state" && i + 1 < argc) {
            opts.save_state_path = argv[++i];
        } else if (arg == "--palette" && i + 1 < argc) {
            opts.palette = argv[++i];
        } else if (!arg.empty() && arg[0] != '-' && opts.rom_path.empty()) {
            opts.rom_path = arg;
        } else {
            std::fprintf(stderr, "unknown or incomplete option: %s\n", arg.c_str());
            print_runner_usage(argv[0]);
            exit_code = 1;
            return false;
        }
    }
    return true;
}

int run_nes_app(const RunnerOptions& opts) {
    if (opts.rom_path.empty()) {
        std::fprintf(stderr, "error: no ROM path specified\n");
        return 1;
    }

    try {
        const Cartridge cart = load_ines_rom(opts.rom_path, opts.expected_sha1);
        if (opts.mode == RunMode::Verify) {
            return run_verify_mode(opts, cart);
        }

        Bus bus;
        bus.load_cartridge(cart);
        if (!opts.palette.empty()) {
            if (opts.palette == "vs0001" || opts.palette == "rp2c04-0001") {
                bus.set_ppu_palette(PpuPalette::Vs0001);
            } else if (opts.palette == "vs0002" || opts.palette == "rp2c04-0002") {
                bus.set_ppu_palette(PpuPalette::Vs0002);
            } else if (opts.palette == "vs0003" || opts.palette == "rp2c04-0003") {
                bus.set_ppu_palette(PpuPalette::Vs0003);
            } else if (opts.palette == "vs0004" || opts.palette == "rp2c04-0004") {
                bus.set_ppu_palette(PpuPalette::Vs0004);
            } else if (opts.palette == "vs2c03" || opts.palette == "rp2c03") {
                bus.set_ppu_palette(PpuPalette::Vs2C03);
            } else if (opts.palette == "smooth") {
                bus.set_ppu_palette(PpuPalette::SmoothFbx);
            } else if (opts.palette == "2c02" || opts.palette == "default") {
                bus.set_ppu_palette(PpuPalette::Ntsc2C02);
            }
        }
        bus.set_dispatch_table(opts.dispatch_table, opts.dispatch_count);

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

        if (opts.headless && opts.headless_frames > 0ULL) {
            bus.set_max_frames(opts.headless_frames);
        }

        FrameHookContext ctx;
        ctx.opts = &opts;

#if defined(DRAGON_HAVE_SDL3)
        if (!opts.headless) {
            const int win_h = static_cast<int>(Ppu::kScreenHeight) * opts.window_scale;
            const int win_w = opts.aspect_ratio
                                  ? ((win_h * 4) / 3)
                                  : (static_cast<int>(Ppu::kScreenWidth) * opts.window_scale);
            dragon::frontend::HostConfig host;
            host.title = opts.window_title;
            host.console_id = "nes";
            host.window_width = win_w;
            host.window_height = win_h;
            host.fullscreen = opts.fullscreen;
            host.pixel_format = SDL_PIXELFORMAT_RGBA8888;
            host.target_aspect = 4.0f / 3.0f;
            host.aspect_ratio = opts.aspect_ratio;
            host.crt_filter = opts.crt_filter;
            host.crt_style = dragon::frontend::CrtStyle::DimRows;
            host.audio_rate = static_cast<int>(Apu::kSampleRate);
            host.audio_channels = 1;
            host.audio_max_queued_bytes = static_cast<int>(Apu::kSampleRate * sizeof(int16_t) / 4U);
            host.frame_ns = 16'639'267ULL;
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
            std::fprintf(stderr, "error: built without SDL3 support; use --headlessframes <N>\n");
            return 1;
        }
#endif

        bus.set_frame_callback(&on_frame_hook, &ctx);

        if (opts.mode == RunMode::Recompiled &&
            (opts.reset_func != nullptr || opts.dispatch_count > 0U)) {
            while (!cpu.halted) {
                RecompFunc fn = bus.lookup_function(cpu.pc, bus.current_prg_bank(cpu.pc));
                if (fn) {
                    fn(&cpu);
                } else {
                    runtime_dispatch(&cpu, cpu.pc, cpu.pc);
                }
            }
        } else {
            while (!cpu.halted) {
                cpu_step_with_ppu(cpu);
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
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "runtime error: %s\n", ex.what());
        return 1;
    }
}

}  // namespace dragon::nes
