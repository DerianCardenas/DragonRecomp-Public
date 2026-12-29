#include "ps1/frontend.h"
#include "dragon/host_options.h"
#include "dragon/verify.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "ps1/runtime.h"

#ifdef DRAGON_HAVE_SDL3
#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::ps1 {

void parse_runner_args(int argc, char** argv, RunnerOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (dragon::parse_display_flag(argc, argv, i, opts)) {
            continue;
        }
        if (arg == "--verify") {
            opts.verify = true;
        } else if (arg == "--max-fallbacks" && i + 1 < argc) {
            opts.max_fallbacks = std::strtoull(argv[++i], nullptr, 10);
        } else if ((arg == "--rom" || arg == "-r") && i + 1 < argc) {
            opts.rom_path = argv[++i];
        } else if (arg == "--save-state" && i + 1 < argc) {
            opts.save_state_path = argv[++i];
        } else if (arg == "--load-state" && i + 1 < argc) {
            opts.load_state_path = argv[++i];
        } else if (arg == "--save-path" && i + 1 < argc) {
            ++i;
        } else if (arg == "--dump-ppm" && i + 1 < argc) {
            opts.dump_ppm_path = argv[++i];
        } else if (arg == "--headlessframes" && i + 1 < argc) {
            opts.headless_frames = std::atoi(argv[++i]);
        } else if (arg == "--recomp") {
            opts.recomp_mode = true;
        } else if (arg == "--interp") {
            opts.recomp_mode = false;
        } else if (arg == "--mute") {
            opts.mute = true;
        } else if (!arg.empty() && arg[0] != '-' && opts.rom_path.empty()) {
            opts.rom_path = arg;
        }
    }
}

namespace {

int run_verify_mode(const RunnerOptions& opts, const Ps1RecompFuncEntry* recomp_table,
                    size_t recomp_count) {
    if (recomp_table == nullptr || recomp_count == 0U) {
        std::fprintf(stderr, "verify error: this binary has no recompiled code\n");
        return 1;
    }
    const uint64_t frames = opts.headless_frames > 0 ? static_cast<uint64_t>(opts.headless_frames)
                                                     : dragon::kDefaultVerifyFrames;

    const auto recomp = std::make_unique<Ps1Runtime>();
    const auto interp = std::make_unique<Ps1Runtime>();
    recomp->register_recomp_functions(recomp_table, recomp_count);
    for (Ps1Runtime* m : {recomp.get(), interp.get()}) {
        m->set_recomp_mode(m == recomp.get());
        std::string err;
        if (!m->load_file(opts.rom_path, err)) {
            std::fprintf(stderr, "ps1_runtime: failed to load '%s': %s\n",
                         opts.rom_path.string().c_str(), err.c_str());
            return 1;
        }
        if (!opts.load_state_path.empty() && !m->load_state(opts.load_state_path)) {
            std::fprintf(stderr, "verify error: cannot load %s\n",
                         opts.load_state_path.string().c_str());
            return 1;
        }
    }
    for (Ps1Runtime* m : {recomp.get(), interp.get()}) {
        for (uint64_t f = 0; f < frames; ++f) {
            m->run_frame();
        }
    }

    const auto regions = [](Ps1Runtime& rt) {
        using dragon::memory_region;
        return std::vector<dragon::MemoryRegion>{
            memory_region("RAM", rt.bus().main_ram(), Ps1Bus::kMainRamSize),
            memory_region("VRAM", rt.bus().gpu().vram(), size_t{1024} * 512),
            memory_region("framebuffer", rt.framebuffer(), size_t{rt.fb_width()} * rt.fb_height())};
    };
    // Missed dispatches plus frame-loop resumptions in the interpreter.
    const uint64_t fallbacks = recomp->bus().fallback_count() + recomp->interp_fallbacks();
    return dragon::report_verify(regions(*recomp), regions(*interp), frames, fallbacks,
                                 opts.max_fallbacks);
}

}  // namespace

int run_ps1_app(const RunnerOptions& opts, const Ps1RecompFuncEntry* recomp_table,
                size_t recomp_count) {
    if (opts.verify) {
        return run_verify_mode(opts, recomp_table, recomp_count);
    }

    Ps1Runtime rt;
    if (recomp_table && recomp_count > 0) {
        rt.register_recomp_functions(recomp_table, recomp_count);
    }
    rt.set_recomp_mode(opts.recomp_mode && recomp_table && recomp_count > 0);

    std::string err;
    if (!rt.load_file(opts.rom_path, err)) {
        std::fprintf(stderr, "ps1_runtime: failed to load '%s': %s\n",
                     opts.rom_path.string().c_str(), err.c_str());
        return 1;
    }

    if (opts.headless_frames > 0) {
        for (int f = 0; f < opts.headless_frames; ++f) {
            rt.run_frame();
        }
        if (!opts.dump_ppm_path.empty()) {
            if (!rt.dump_ppm(opts.dump_ppm_path)) {
                std::fprintf(stderr, "ps1_runtime: failed to write PPM '%s'\n",
                             opts.dump_ppm_path.string().c_str());
                return 1;
            }
        }
        return 0;
    }

#ifndef DRAGON_HAVE_SDL3
    std::fprintf(stderr, "ps1_runtime: SDL3 not available; pass --headlessframes <N>\n");
    return 1;
#else
    dragon::frontend::HostConfig config;
    config.title =
        !opts.window_title.empty()
            ? opts.window_title
            : ("DragonRecomp PS1 — " +
               (rt.image().title.empty() ? opts.rom_path.stem().string() : rt.image().title));
    config.console_id = "ps1";
    config.window_width = 320 * opts.scale;
    config.window_height = 240 * opts.scale;
    config.fullscreen = opts.fullscreen;
    config.target_aspect = 4.0f / 3.0f;
    config.aspect_ratio = opts.aspect_ratio;
    config.crt_filter = opts.crt_filter;
    config.crt_line_alpha = 56;
    config.audio_rate = opts.mute ? 0 : static_cast<int>(Ps1Spu::kSampleRate);
    config.audio_max_queued_bytes = static_cast<int>(Ps1Spu::kSampleRate / 4U) * 4;
    config.frame_ns = 16'667'000ULL;
    config.rom_path = opts.rom_path;
    config.save_state_path = opts.save_state_path;
    config.load_state_path = opts.load_state_path;
    config.state_slot = opts.state_slot;

    dragon::SdlHost host;
    if (!host.open(config)) {
        return 1;
    }

    std::vector<int16_t> audio_buf(735U * 2U);  // ~1 frame at 44100 Hz / 60 Hz
    const auto save = [&](const std::filesystem::path& p) { return rt.save_state(p); };
    const auto load = [&](const std::filesystem::path& p) { return rt.load_state(p); };

    while (host.pump(save, load)) {
        rt.bus().set_pad_buttons(static_cast<uint16_t>(host.input().poll()));

        rt.run_frame();

        if (host.audio_wants_more()) {
            rt.bus().spu().pop_stereo(audio_buf.data(), 735U);
            host.queue_audio(audio_buf.data(), audio_buf.size());
        }

        host.present(rt.framebuffer(), static_cast<int>(rt.fb_width()),
                     static_cast<int>(rt.fb_height()));
        host.pace();
    }
    return 0;
#endif
}

}  // namespace dragon::ps1
