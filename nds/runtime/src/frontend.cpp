#include "nds/frontend.h"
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
#include "nds/runtime.h"

#if defined(DRAGON_HAVE_SDL3)
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::nds {

FrameStats analyze_framebuffer(const Bus& bus) noexcept {
    FrameStats stats{};
    const auto& fb = bus.framebuffer();
    stats.backdrop_color = fb[0];
    std::array<uint32_t, 128> seen{};
    size_t seen_count = 0;

    for (uint32_t px : fb) {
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
    stats.distinct_colors = seen_count;
    return stats;
}

bool write_framebuffer_ppm(const std::filesystem::path& path, const Bus& bus) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;

    const auto& fb = bus.framebuffer();
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "P6\n%u %u\n255\n", Bus::kScreenWidth, Bus::kScreenHeight);
    out.write(hdr, static_cast<std::streamsize>(std::strlen(hdr)));

    std::vector<uint8_t> row(Bus::kScreenWidth * 3U);
    for (uint32_t y = 0; y < Bus::kScreenHeight; ++y) {
        for (uint32_t x = 0; x < Bus::kScreenWidth; ++x) {
            const uint32_t rgba = fb[static_cast<size_t>(y) * Bus::kScreenWidth + x];
            row[x * 3U + 0U] = static_cast<uint8_t>(rgba & 0xFFU);
            row[x * 3U + 1U] = static_cast<uint8_t>((rgba >> 8U) & 0xFFU);
            row[x * 3U + 2U] = static_cast<uint8_t>((rgba >> 16U) & 0xFFU);
        }
        out.write(reinterpret_cast<const char*>(row.data()),
                  static_cast<std::streamsize>(row.size()));
    }
    return out.good();
}

namespace {

void print_usage(const char* prog) {
    std::printf(
        "usage: %s [options] [rom.nds]\n"
        "options:\n"
        "  --recomp               Run statically recompiled C99 code\n"
        "  --interp               Run ARM9/ARM7 interpreter mode (default)\n"
        "  --rom <path>           Override path to Nintendo DS ROM\n"
        "  --save-path <path>     Path to SPI Flash/EEPROM save (.sav)\n"
        "  --state-slot <N>       Select initial save state slot (0-9, default: 1)\n"
        "  --load-state <path>    Load save state on launch\n"
        "  --save-state <path>    Save state file path on clean exit\n"
        "  --verify               Run recompiled and interpreter, compare memory\n"
        "  --max-fallbacks <N>    Interpreter fallbacks --verify tolerates (default 0)\n"
        "  --headlessframes <N>   Run N frames without SDL window\n"
        "  --press-start <frame>  Press Start at frame <frame>\n"
        "  --dump-ppm <file.ppm>  Write final dual-screen framebuffer to binary PPM\n"
        "  --scale <S>            Window integer scale factor (default: 2)\n"
        "  --fullscreen           Launch in fullscreen (toggle: F11 / Alt+Enter)\n"
        "  --no-aspect, --stretch Disable 2:3 aspect ratio correction (toggle: F8)\n"
        "  --crt, --scanlines     Enable CRT scanlines (toggle: F9)\n"
        "  -h, --help             Show this help message\n",
        prog);
}

struct FrameCtx {
    const RunnerOptions* opts = nullptr;
    NdsCpuState* arm7 = nullptr;
    uint64_t frames = 0;
    bool quit = false;
#if defined(DRAGON_HAVE_SDL3)
    dragon::SdlHost host;
#endif
};

void on_frame(NdsCpuState* arm9, Bus* bus, void* user) {
    auto* ctx = static_cast<FrameCtx*>(user);
    if (!ctx || !ctx->opts)
        return;

    ++ctx->frames;
    uint16_t scripted = 0U;
    if (ctx->opts->press_start_frame > 0ULL && ctx->frames >= ctx->opts->press_start_frame &&
        ctx->frames < ctx->opts->press_start_frame + 10ULL) {
        scripted |= kBtnStart;
    }

    if (ctx->opts->headless) {
        bus->set_buttons(scripted);
        std::array<int16_t, 2048> discard{};
        while (bus->drain_audio_samples(discard.data(), discard.size() / 2U) > 0U) {
        }
        if (ctx->opts->headless_frames > 0ULL && ctx->frames >= ctx->opts->headless_frames) {
            ctx->quit = true;
            arm9->halted = 2U;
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

    const bool running = ctx->host.pump(
        [&](const std::filesystem::path& p) {
            return ctx->arm7 != nullptr && bus->save_state(*arm9, *ctx->arm7, p);
        },
        [&](const std::filesystem::path& p) {
            return ctx->arm7 != nullptr && bus->load_state(*arm9, *ctx->arm7, p);
        });
    if (!running) {
        ctx->quit = true;
        arm9->halted = 2U;
        return;
    }
    bus->set_buttons(static_cast<uint16_t>(scripted | ctx->host.input().poll()));

    // Mouse -> Bottom Touchscreen (Y in 192..383 of combined 256x384 framebuffer)
    float mx = 0.0f, my = 0.0f;
    const SDL_MouseButtonFlags mb = SDL_GetMouseState(&mx, &my);
    if ((mb & SDL_BUTTON_LMASK) && ctx->host.destination().w > 0.0f &&
        ctx->host.destination().h > 0.0f) {
        const float nx = (mx - ctx->host.destination().x) / ctx->host.destination().w;
        const float ny = (my - ctx->host.destination().y) / ctx->host.destination().h;
        if (nx >= 0.0f && nx <= 1.0f && ny >= 0.5f && ny <= 1.0f) {
            const uint8_t tx = static_cast<uint8_t>(std::clamp(nx * 255.0f, 0.0f, 255.0f));
            const uint8_t ty =
                static_cast<uint8_t>(std::clamp((ny - 0.5f) * 2.0f * 191.0f, 0.0f, 191.0f));
            bus->set_touch(true, tx, ty);
        } else {
            bus->set_touch(false, 0U, 0U);
        }
    } else {
        bus->set_touch(false, 0U, 0U);
    }

    ctx->host.present(bus->framebuffer().data(), static_cast<int>(Bus::kScreenWidth),
                      static_cast<int>(Bus::kScreenHeight));
    ctx->host.pace();
#endif
}

}  // namespace

bool parse_runner_args(int argc, char** argv, RunnerOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (dragon::parse_display_flag(argc, argv, i, opts)) {
            continue;
        }
        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return false;
        } else if (arg == "--verify") {
            opts.verify = true;
        } else if (arg == "--max-fallbacks" && i + 1 < argc) {
            opts.max_fallbacks = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--recomp") {
            opts.recomp_mode = true;
        } else if (arg == "--interp") {
            opts.recomp_mode = false;
        } else if (arg == "--rom" && i + 1 < argc) {
            opts.rom_path = argv[++i];
        } else if (arg == "--save-path" && i + 1 < argc) {
            opts.save_path = argv[++i];
        } else if (arg == "--load-state" && i + 1 < argc) {
            opts.load_state_path = argv[++i];
        } else if (arg == "--save-state" && i + 1 < argc) {
            opts.save_state_path = argv[++i];
        } else if (arg == "--headlessframes" && i + 1 < argc) {
            opts.headless = true;
            opts.headless_frames = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--press-start" && i + 1 < argc) {
            opts.press_start_frame = std::strtoull(argv[++i], nullptr, 10);
        } else if (arg == "--dump-ppm" && i + 1 < argc) {
            opts.dump_ppm_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-' && opts.rom_path.empty()) {
            opts.rom_path = arg;
        }
    }
    return !opts.rom_path.empty();
}

namespace {

int run_verify_mode(const RunnerOptions& requested, const NdsRecompFuncEntry* recomp_table,
                    size_t recomp_count) {
    if (recomp_table == nullptr || recomp_count == 0U) {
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
        NdsCpuState arm9{};
        NdsCpuState arm7{};
        FrameCtx ctx{};
    };
    const auto recomp = std::make_unique<Machine>();
    const auto interp = std::make_unique<Machine>();
    for (Machine* m : {recomp.get(), interp.get()}) {
        std::string err;
        if (!m->bus.load_rom(opts.rom_path, &err)) {
            std::fprintf(stderr, "nds_runtime: %s\n", err.c_str());
            return 1;
        }
        if (!opts.save_path.empty()) {
            m->bus.cartridge().load_save_file(opts.save_path);
        }
        m->bus.reset(m->arm9, m->arm7);
        if (m == recomp.get()) {
            m->bus.register_recomp_functions(recomp_table, recomp_count);
        }
        m->bus.set_recomp_mode(m == recomp.get());
        if (!opts.load_state_path.empty() &&
            !m->bus.load_state(m->arm9, m->arm7, opts.load_state_path)) {
            std::fprintf(stderr, "verify error: cannot load %s\n",
                         opts.load_state_path.string().c_str());
            return 1;
        }
        m->ctx.opts = &opts;
        m->ctx.arm7 = &m->arm7;
        m->bus.set_frame_callback(on_frame, &m->ctx);
    }

    while (!recomp->ctx.quit && recomp->arm9.halted != 2U) {
        run_frame(recomp->arm9, recomp->arm7, recomp->bus);
    }
    // Catch the interpreter up to the exact cycle the recompiled machine
    // stopped at, rather than running it to the same frame COUNT via its own
    // independently-timed frame boundary (see run_until_cycle).
    run_until_cycle(interp->arm9, interp->arm7, interp->bus, recomp->arm9.cycles);
    return dragon::report_verify(recomp->bus.memory_regions(), interp->bus.memory_regions(),
                                 opts.headless_frames, recomp->bus.fallback_count(),
                                 opts.max_fallbacks);
}

}  // namespace

int run_nds_app(const RunnerOptions& opts, const NdsRecompFuncEntry* recomp_table,
                size_t recomp_count) {
    if (opts.verify) {
        return run_verify_mode(opts, recomp_table, recomp_count);
    }

    // An NDS Bus is ~1.6 MiB of guest memory (main RAM, VRAM, palettes, OAM).
    // A Windows executable built with MinGW gets a 2 MiB stack by default, which
    // would leave this function's whole call tree -- SDL3, the GX rasterizer and
    // the recompiled game's own frames -- under 0.4 MiB. Keep it on the heap:
    // it is one allocation at startup, not in any hot path.
    const auto bus_owner = std::make_unique<Bus>();
    Bus& bus = *bus_owner;
    std::string err;
    if (!bus.load_rom(opts.rom_path, &err)) {
        std::fprintf(stderr, "nds_runtime: %s\n", err.c_str());
        return 1;
    }
    if (!opts.save_path.empty()) {
        bus.cartridge().load_save_file(opts.save_path);
    }

    NdsCpuState arm9{};
    NdsCpuState arm7{};
    bus.reset(arm9, arm7);

    if (recomp_table && recomp_count > 0U) {
        bus.register_recomp_functions(recomp_table, recomp_count);
    }
    bus.set_recomp_mode(opts.recomp_mode && recomp_count > 0U);

    if (!opts.load_state_path.empty()) {
        bus.load_state(arm9, arm7, opts.load_state_path);
    }

    FrameCtx ctx{};
    ctx.opts = &opts;
    ctx.arm7 = &arm7;

#if defined(DRAGON_HAVE_SDL3)
    if (!opts.headless) {
        dragon::frontend::HostConfig host;
        host.title = !opts.window_title.empty()
                         ? opts.window_title
                         : ("DragonRecomp NDS — " + (bus.cartridge().header().title.empty()
                                                         ? opts.rom_path.stem().string()
                                                         : bus.cartridge().header().title));
        host.console_id = "nds";
        host.window_width = static_cast<int>(Bus::kScreenWidth) * opts.scale;
        host.window_height = static_cast<int>(Bus::kScreenHeight) * opts.scale;
        host.fullscreen = opts.fullscreen;
        host.target_aspect = static_cast<float>(Bus::kScreenWidth) / Bus::kScreenHeight;
        host.aspect_ratio = opts.aspect_ratio;
        host.crt_filter = opts.crt_filter;
        host.crt_line_alpha = 75;
        host.audio_rate = static_cast<int>(Spu::kSampleRate);
        host.audio_max_queued_bytes =
            static_cast<int>(Spu::kSampleRate * 2U * sizeof(int16_t) / 4U);
        host.frame_ns = 16'715'000ULL;  // ~59.83 Hz
        host.rom_path = opts.rom_path;
        host.save_state_path = opts.save_state_path;
        host.load_state_path = opts.load_state_path;
        host.state_slot = opts.state_slot;
        if (!ctx.host.open(host)) {
            return 1;
        }
    }
#endif

    bus.set_frame_callback(on_frame, &ctx);

    while (!ctx.quit && arm9.halted != 2U) {
        run_frame(arm9, arm7, bus);
    }

    if (!opts.dump_ppm_path.empty()) {
        write_framebuffer_ppm(opts.dump_ppm_path, bus);
    }
    if (!opts.save_path.empty() && bus.cartridge().save_dirty()) {
        bus.cartridge().save_to_file(opts.save_path);
    }
    if (!opts.save_state_path.empty()) {
        bus.save_state(arm9, arm7, opts.save_state_path);
    }

#if defined(DRAGON_HAVE_SDL3)
    ctx.host.close();
#endif

    return 0;
}

}  // namespace dragon::nds
