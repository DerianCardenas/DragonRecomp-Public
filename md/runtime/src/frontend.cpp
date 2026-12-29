#include "md/frontend.h"
#include "dragon/host_options.h"
#include "dragon/verify.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "dragon/save_state.h"
#include "md/interpreter.h"

#if defined(DRAGON_HAVE_SDL3)
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::md {

FrameStats analyze_framebuffer(const Vdp& vdp) noexcept {
    FrameStats stats{};
    const auto& fb = vdp.framebuffer();
    const uint32_t w = vdp.active_width();
    const uint32_t h = vdp.active_height();
    stats.backdrop_color = fb[0];

    std::array<uint32_t, 128> seen{};
    size_t seen_count = 0;

    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t* row = &fb[y * Vdp::kMaxWidth];
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t px = row[x];
            if (px != stats.backdrop_color) {
                ++stats.non_backdrop_pixels;
            }
            bool found = false;
            for (size_t i = 0; i < seen_count; ++i) {
                if (seen[i] == px) {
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
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;

    const uint32_t w = vdp.active_width();
    const uint32_t h = vdp.active_height();
    const auto& fb = vdp.framebuffer();

    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "P6\n%u %u\n255\n", w, h);
    out.write(hdr, static_cast<std::streamsize>(std::strlen(hdr)));

    std::vector<uint8_t> row_buf(static_cast<size_t>(w) * 3U);
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t* src = &fb[y * Vdp::kMaxWidth];
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t rgba = src[x];
            row_buf[x * 3U + 0U] = static_cast<uint8_t>(rgba & 0xFFU);
            row_buf[x * 3U + 1U] = static_cast<uint8_t>((rgba >> 8U) & 0xFFU);
            row_buf[x * 3U + 2U] = static_cast<uint8_t>((rgba >> 16U) & 0xFFU);
        }
        out.write(reinterpret_cast<const char*>(row_buf.data()),
                  static_cast<std::streamsize>(row_buf.size()));
    }
    return out.good();
}

namespace {

void print_usage(const char* prog) {
    std::printf(
        "usage: %s [options] [rom.md|rom.bin|rom.gen|rom.smd]\n"
        "options:\n"
        "  --recomp               Run statically recompiled C99 code\n"
        "  --interp               Run M68000 interpreter mode (default)\n"
        "  --rom <path>           Override path to Genesis / Mega Drive ROM\n"
        "  --save-path <path>     Path to battery SRAM (.sav)\n"
        "  --state-slot <N>       Select initial save state slot (0-9, default: 1)\n"
        "  --load-state <path>    Load save state on launch\n"
        "  --save-state <path>    Save state file path on clean exit\n"
        "  --verify               Run recompiled and interpreter, compare memory\n"
        "  --max-fallbacks <N>    Interpreter fallbacks --verify tolerates (default 0)\n"
        "  --headlessframes <N>   Run N frames without SDL window\n"
        "  --press-start <frame>  Press Start at frame <frame>\n"
        "  --dump-ppm <file.ppm>  Write final framebuffer to binary PPM\n"
        "  --scale <S>            Window integer scale factor (default: 3)\n"
        "  --fullscreen           Launch in fullscreen (toggle: F11 / Alt+Enter)\n"
        "  --no-aspect, --stretch Disable 4:3 aspect ratio correction (toggle: F8)\n"
        "  --crt, --scanlines     Enable CRT scanlines (toggle: F9)\n"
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

void on_frame_hook(MdCpuState* cpu, Bus* bus, void* user_data) {
    auto* ctx = static_cast<FrameHookContext*>(user_data);
    if (!ctx || !ctx->opts)
        return;

    ++ctx->completed_frames;
    const uint64_t frame = ctx->completed_frames;

    uint16_t scripted = 0;
    if (ctx->opts->press_start_frame > 0ULL && frame >= ctx->opts->press_start_frame &&
        frame < ctx->opts->press_start_frame + 10ULL) {
        scripted |= kBtnStart;
    }

    if (ctx->opts->headless) {
        bus->set_controller_state(0, scripted);
        std::array<int16_t, 2048> discard{};
        while (bus->drain_audio_samples(discard.data(), discard.size() / 2U) > 0U) {
        }
        if (ctx->opts->headless_frames > 0ULL && frame >= ctx->opts->headless_frames) {
            ctx->should_quit = true;
            cpu->stopped = 2U;
        }
        return;
    }

#if defined(DRAGON_HAVE_SDL3)
    if (!ctx->host.is_open()) {
        return;
    }
    std::array<int16_t, 4096> audio_buf{};
    const size_t got = bus->drain_audio_samples(audio_buf.data(), audio_buf.size() / 2U);
    ctx->host.queue_audio(audio_buf.data(), got * 2U);

    const bool running =
        ctx->host.pump([&](const std::filesystem::path& p) { return bus->save_state(*cpu, p); },
                       [&](const std::filesystem::path& p) { return bus->load_state(*cpu, p); });
    if (!running) {
        ctx->should_quit = true;
        cpu->stopped = 2U;
        return;
    }
    bus->set_controller_state(0, static_cast<uint16_t>(scripted | ctx->host.input().poll()));

    ctx->host.present(bus->vdp().framebuffer().data(), static_cast<int>(bus->vdp().active_width()),
                      static_cast<int>(bus->vdp().active_height()),
                      static_cast<int>(Vdp::kMaxWidth));
    // 59.9227 Hz NTSC, 50 Hz PAL
    ctx->host.set_frame_ns(bus->vdp().is_pal() ? 20'000'000ULL : 16'688'155ULL);
    ctx->host.pace();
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
            print_usage(argv[0]);
            return false;
        }
        if (arg == "--verify") {
            opts.mode = RunMode::Verify;
        } else if (arg == "--max-fallbacks" && i + 1 < argc) {
            opts.max_fallbacks = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--recomp" || arg == "--recompiled") {
            opts.mode = RunMode::Recompiled;
        } else if (arg == "--interp" || arg == "--interpreter") {
            opts.mode = RunMode::Interpreter;
        } else if (arg == "--rom" && i + 1 < argc) {
            opts.rom_path = argv[++i];
        } else if ((arg == "--save-path" || arg == "--save") && i + 1 < argc) {
            opts.save_path = argv[++i];
        } else if (arg == "--load-state" && i + 1 < argc) {
            opts.load_state_path = argv[++i];
        } else if (arg == "--save-state" && i + 1 < argc) {
            opts.save_state_path = argv[++i];
        } else if ((arg == "--headlessframes" || arg == "--headless-frames") && i + 1 < argc) {
            opts.headless = true;
            opts.headless_frames = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--press-start" && i + 1 < argc) {
            opts.press_start_frame = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--dump-ppm" && i + 1 < argc) {
            opts.dump_ppm_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            opts.rom_path = argv[i];
        }
    }
    return true;
}

namespace {

int run_verify_mode(const RunnerOptions& requested) {
    if (requested.recomp_table == nullptr || requested.recomp_table_count == 0U) {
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
        MdCpuState cpu{};
        FrameHookContext ctx;
    };
    const auto recomp = std::make_unique<Machine>();
    const auto interp = std::make_unique<Machine>();
    for (Machine* m : {recomp.get(), interp.get()}) {
        std::string err;
        if (!m->bus.load_rom(opts.rom_path, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 1;
        }
        if (m->bus.cartridge().header().has_sram) {
            std::filesystem::path save_file = opts.save_path;
            if (save_file.empty()) {
                save_file = opts.rom_path;
                save_file.replace_extension(".sav");
            }
            m->bus.load_sram(save_file);
        }
        if (m == recomp.get()) {
            m->bus.register_recomp_functions(opts.recomp_table, opts.recomp_table_count);
        }
        m->bus.reset(m->cpu);
        if (!opts.load_state_path.empty() && !m->bus.load_state(m->cpu, opts.load_state_path)) {
            std::fprintf(stderr, "verify error: cannot load %s\n",
                         opts.load_state_path.string().c_str());
            return 1;
        }
        m->ctx.opts = &opts;
        m->bus.set_frame_callback(on_frame_hook, &m->ctx);
    }

    md_runtime_dispatch(&recomp->cpu, recomp->cpu.pc, 0U);
    // Run the interpreter to the cycle the recompiled run stopped at rather
    // than to the frame count: the recompiled side notices the stop at its next
    // poll, a little past the frame boundary, and comparing the two RAM images
    // a few instructions apart reports differences that are not divergences.
    RunnerOptions unbounded = opts;
    unbounded.headless_frames = 0;  // only the cycle target ends this run
    interp->ctx.opts = &unbounded;
    run_interpreter_to_cycle(interp->cpu, interp->bus, recomp->cpu.cycles);

    const auto regions = [](const Bus& bus) {
        using dragon::memory_region;
        using dragon::memory_region_at;
        return std::vector<dragon::MemoryRegion>{
            memory_region_at(0xFF0000U, "WRAM", bus.wram()),
            memory_region("VRAM", bus.vdp().vram()), memory_region("CRAM", bus.vdp().cram()),
            memory_region("VSRAM", bus.vdp().vsram()),
            memory_region("framebuffer", bus.vdp().framebuffer())};
    };
    const dragon::DeadStack dead_stack{
        0xFF0000U + std::min(recomp->bus.stack_floor(), interp->bus.stack_floor()),
        0xFF0000U + (std::max(recomp->cpu.a[7], interp->cpu.a[7]) & 0xFFFFU)};
    return dragon::report_verify(regions(recomp->bus), regions(interp->bus), opts.headless_frames,
                                 recomp->bus.fallback_count(), opts.max_fallbacks, dead_stack);
}

}  // namespace

int run_md_app(const RunnerOptions& opts) {
    if (opts.rom_path.empty()) {
        std::fprintf(stderr, "error: no Sega Genesis / Mega Drive ROM specified\n");
        return 1;
    }

    if (opts.mode == RunMode::Verify) {
        return run_verify_mode(opts);
    }

    Bus bus;
    std::string err;
    if (!bus.load_rom(opts.rom_path, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }

    std::filesystem::path save_file = opts.save_path;
    if (save_file.empty()) {
        save_file = opts.rom_path;
        save_file.replace_extension(".sav");
    }
    if (bus.cartridge().header().has_sram) {
        bus.load_sram(save_file);
    }

    if (opts.recomp_table && opts.recomp_table_count > 0U) {
        bus.register_recomp_functions(opts.recomp_table, opts.recomp_table_count);
    }

    MdCpuState cpu{};
    bus.reset(cpu);

    if (!opts.load_state_path.empty()) {
        bus.load_state(cpu, opts.load_state_path);
    }

    FrameHookContext ctx;
    ctx.opts = &opts;
    bus.set_frame_callback(on_frame_hook, &ctx);

#if defined(DRAGON_HAVE_SDL3)
    if (!opts.headless) {
        dragon::frontend::HostConfig host;
        const std::string& game_title = bus.cartridge().header().overseas_title;
        host.title = !opts.window_title.empty() ? opts.window_title
                     : game_title.empty()       ? "DragonRecomp Genesis"
                                                : "DragonRecomp — " + game_title;
        host.console_id = "md";
        host.window_width = 320 * opts.window_scale;
        host.window_height = 240 * opts.window_scale;
        host.fullscreen = opts.fullscreen;
        host.aspect_ratio = opts.aspect_ratio;
        host.crt_filter = opts.crt_filter;
        host.crt_style = dragon::frontend::CrtStyle::DimRows;
        host.audio_rate = static_cast<int>(Ym2612::kSampleRate);
        host.audio_max_queued_bytes =
            static_cast<int>(Ym2612::kSampleRate * 2U * sizeof(int16_t) / 4U);
        host.rom_path = opts.rom_path;
        host.save_state_path = opts.save_state_path;
        host.load_state_path = opts.load_state_path;
        host.state_slot = opts.state_slot;
        if (!ctx.host.open(host)) {
            return 1;
        }
    }
#endif

    if (opts.mode == RunMode::Recompiled && opts.recomp_table_count > 0U) {
        md_runtime_dispatch(&cpu, cpu.pc, 0U);
    } else {
        while (!ctx.should_quit && cpu.stopped != 2U) {
            run_frame_interpreter(cpu, bus);
        }
    }

    if (!opts.dump_ppm_path.empty()) {
        write_framebuffer_ppm(opts.dump_ppm_path, bus.vdp());
    }

    if (!opts.save_state_path.empty()) {
        bus.save_state(cpu, opts.save_state_path);
    }
    if (bus.cartridge().header().sram_battery) {
        bus.save_sram(save_file);
    }

#if defined(DRAGON_HAVE_SDL3)
    ctx.host.close();
#endif

    return 0;
}

}  // namespace dragon::md
