#include "psp/frontend.h"
#include "dragon/host_options.h"
#include "dragon/verify.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "psp/runtime.h"

#ifdef DRAGON_HAVE_SDL3
#include "dragon/frontend/sdl_host.h"
#endif

namespace dragon::psp {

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

int run_verify_mode(const RunnerOptions& opts, const PspRecompFuncEntry* recomp_table,
                    size_t recomp_count) {
    if (recomp_table == nullptr || recomp_count == 0U) {
        std::fprintf(stderr, "verify error: this binary has no recompiled code\n");
        return 1;
    }
    const uint64_t frames = opts.headless_frames > 0 ? static_cast<uint64_t>(opts.headless_frames)
                                                     : dragon::kDefaultVerifyFrames;

    const auto recomp = std::make_unique<PspRuntime>();
    const auto interp = std::make_unique<PspRuntime>();
    recomp->register_recomp_functions(recomp_table, recomp_count);
    for (PspRuntime* m : {recomp.get(), interp.get()}) {
        m->set_recomp_mode(m == recomp.get());
        std::string err;
        if (!m->load_file(opts.rom_path, err)) {
            std::fprintf(stderr, "psp_runtime: failed to load '%s': %s\n",
                         opts.rom_path.string().c_str(), err.c_str());
            return 1;
        }
        // Each machine gets an empty memory stick, so neither sees the other's saves.
        const auto save_dir = std::filesystem::temp_directory_path() /
                              (m == recomp.get() ? "dragon_verify_a" : "dragon_verify_b");
        std::error_code ec;
        std::filesystem::remove_all(save_dir, ec);
        m->hle().set_save_dir(save_dir);
        if (!opts.load_state_path.empty() && !m->load_state(opts.load_state_path)) {
            std::fprintf(stderr, "verify error: cannot load %s\n",
                         opts.load_state_path.string().c_str());
            return 1;
        }
    }
    for (uint64_t f = 0; f < frames; ++f) {
        recomp->run_frame();
    }
    // Catch the interpreter up to the exact cycle the recompiled machine
    // stopped at, rather than calling run_frame() the same number of times:
    // run_frame can return early on a vblank yield or an idle guest with no
    // runnable thread, and that happens at a different absolute cycle count
    // for each machine even when both execute identical code (specs/003).
    // Keep calling run_frame(), which naturally resumes past its own yield
    // points, until the cumulative cycle count reaches the recompiled
    // machine's.
    const uint64_t target_cycle = recomp->cpu().cycles;
    while (interp->cpu().cycles < target_cycle) {
        const uint64_t before = interp->cpu().cycles;
        interp->run_frame();
        if (interp->cpu().cycles <= before) {
            break;  // halted or stuck: no further progress possible
        }
    }
    const auto regions = [](PspRuntime& rt) {
        using dragon::memory_region;
        return std::vector<dragon::MemoryRegion>{
            memory_region("RAM", rt.bus().main_ram(), PspBus::kMainRamSize),
            memory_region("VRAM", rt.bus().vram(), PspBus::kVramSize),
            memory_region("framebuffer", rt.framebuffer(),
                          size_t{PspGe::kScreenWidth} * PspGe::kScreenHeight)};
    };
    // Missed dispatches plus frame-loop resumptions in the interpreter.
    const uint64_t fallbacks = recomp->bus().fallback_count() + recomp->interp_fallbacks();
    return dragon::report_verify(regions(*recomp), regions(*interp), frames, fallbacks,
                                 opts.max_fallbacks);
}

}  // namespace

int run_psp_app(const RunnerOptions& opts, const PspRecompFuncEntry* recomp_table,
                size_t recomp_count) {
    if (opts.verify) {
        return run_verify_mode(opts, recomp_table, recomp_count);
    }

    PspRuntime rt;
    if (recomp_table && recomp_count > 0) {
        rt.register_recomp_functions(recomp_table, recomp_count);
    }
    rt.set_recomp_mode(opts.recomp_mode && recomp_table && recomp_count > 0);

    std::string err;
    if (!rt.load_file(opts.rom_path, err)) {
        std::fprintf(stderr, "psp_runtime: failed to load '%s': %s\n",
                     opts.rom_path.string().c_str(), err.c_str());
        return 1;
    }

    // Set ms0:/ save directory next to ROM
    if (!opts.rom_path.empty()) {
        rt.hle().set_save_dir(opts.rom_path.parent_path() / "psp_ms0");
    }

    // Headless execution mode
    if (opts.headless_frames > 0) {
        for (int f = 0; f < opts.headless_frames && !rt.hle().exit_requested(); ++f) {
            rt.run_frame();
        }
        if (!opts.dump_ppm_path.empty()) {
            if (!rt.dump_ppm(opts.dump_ppm_path)) {
                std::fprintf(stderr, "psp_runtime: failed to write PPM '%s'\n",
                             opts.dump_ppm_path.string().c_str());
                return 1;
            }
        }
        return 0;
    }

#ifndef DRAGON_HAVE_SDL3
    std::fprintf(stderr, "psp_runtime: SDL3 not available; pass --headlessframes <N>\n");
    return 1;
#else
    dragon::frontend::HostConfig config;
    config.title =
        !opts.window_title.empty()
            ? opts.window_title
            : ("DragonRecomp PSP — " +
               (rt.image().title.empty() ? opts.rom_path.stem().string() : rt.image().title));
    config.console_id = "psp";
    config.window_width = static_cast<int>(PspGe::kScreenWidth) * opts.scale;
    config.window_height = static_cast<int>(PspGe::kScreenHeight) * opts.scale;
    config.fullscreen = opts.fullscreen;
    config.target_aspect =
        static_cast<float>(PspGe::kScreenWidth) / static_cast<float>(PspGe::kScreenHeight);
    config.aspect_ratio = opts.aspect_ratio;
    config.crt_filter = opts.crt_filter;
    config.crt_line_alpha = 56;
    config.audio_rate = opts.mute ? 0 : static_cast<int>(PspAudio::kSampleRate);
    config.audio_max_queued_bytes = static_cast<int>(PspAudio::kSampleRate / 4U) * 4;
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

    while (!rt.hle().exit_requested() && host.pump(save, load)) {
        // Poll keyboard & gamepad input
        dragon::frontend::HostInput& input = host.input();
        PspInputState inp{};
        inp.buttons |= static_cast<uint32_t>(input.poll());
        // Analog stick: TFGH on the keyboard, or any connected pad's left stick. The
        // buttons themselves come from the shared bindings above; only the stick's analog
        // value has to be read here, since a binding maps to a button, not to a value.
        const bool* ks = SDL_GetKeyboardState(nullptr);
        int ax = 128;
        int ay = 128;
        if (ks != nullptr && !input.overlay_visible()) {
            if (ks[SDL_SCANCODE_T])
                ay = 0;
            if (ks[SDL_SCANCODE_G])
                ay = 255;
            if (ks[SDL_SCANCODE_F])
                ax = 0;
            if (ks[SDL_SCANCODE_H])
                ax = 255;
        }
        if (input.pads_connected() && !input.overlay_visible()) {
            dragon::frontend::PadState pad_state;
            input.read_pads(pad_state);
            ax = std::clamp(128 + (pad_state.axes[dragon::input::axis::kLeftX] / 256), 0, 255);
            ay = std::clamp(128 + (pad_state.axes[dragon::input::axis::kLeftY] / 256), 0, 255);
        }
        inp.lx = static_cast<uint8_t>(ax);
        inp.ly = static_cast<uint8_t>(ay);
        rt.hle().set_input(inp);

        rt.run_frame();

        // Feed audio stream
        if (host.audio_wants_more()) {
            rt.audio().pop_stereo(audio_buf.data(), 735U);
            host.queue_audio(audio_buf.data(), audio_buf.size());
        }

        host.present(rt.framebuffer(), static_cast<int>(PspGe::kScreenWidth),
                     static_cast<int>(PspGe::kScreenHeight));
        host.pace();
    }
    return 0;
#endif
}

}  // namespace dragon::psp
