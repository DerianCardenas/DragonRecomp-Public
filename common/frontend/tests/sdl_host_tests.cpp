// SdlHost on SDL's dummy drivers: no display or sound card needed.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "dragon/frontend/sdl_host.h"

using dragon::frontend::CrtStyle;
using dragon::frontend::dim_pixel;
using dragon::frontend::fit_rect;
using dragon::frontend::HostConfig;
using dragon::frontend::SdlHost;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                                            \
        }                                                                        \
    } while (0)

namespace {

void press(SDL_Scancode code, SDL_Keymod mod = SDL_KMOD_NONE) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.scancode = code;
    ev.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
    ev.key.mod = mod;
    ev.key.down = true;
    SDL_PushEvent(&ev);
}

}  // namespace

int main() {
    // Pillarbox, letterbox and stretch.
    const SDL_FRect wide = fit_rect(1000, 300, 4.0f / 3.0f);
    CHECK(wide.w == 400.0f && wide.h == 300.0f && wide.x == 300.0f && wide.y == 0.0f);
    const SDL_FRect tall = fit_rect(400, 900, 4.0f / 3.0f);
    CHECK(tall.w == 400.0f && tall.h == 300.0f && tall.x == 0.0f && tall.y == 300.0f);
    CHECK(fit_rect(400, 900, 0.0f).h == 900.0f);

    // Scanlines keep alpha wherever the format puts it.
    CHECK(dim_pixel(0x646464FFU, 0U) == 0x373737FFU);
    CHECK(dim_pixel(0xFF646464U, 24U) == 0xFF373737U);

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    HostConfig config;
    config.console_id = "nes";
    config.window_width = 1000;
    config.window_height = 300;
    config.crt_style = CrtStyle::DimRows;
    config.audio_rate = 48000;
    config.audio_max_queued_bytes = 4000;
    config.frame_ns = 1'000'000ULL;
    config.rom_path = std::filesystem::temp_directory_path() / "dragon_sdl_host.rom";
    config.state_slot = 2;

    SdlHost host;
    CHECK(host.open(config));

    std::vector<std::filesystem::path> saved;
    std::vector<std::filesystem::path> loaded;
    int coins = 0;
    const auto pump = [&] {
        return host.pump(
            [&](const std::filesystem::path& p) {
                saved.push_back(p);
                return true;
            },
            [&](const std::filesystem::path& p) {
                loaded.push_back(p);
                return false;
            },
            [&](SDL_Scancode code) {
                if (code != SDL_SCANCODE_5) {
                    return false;
                }
                ++coins;
                return true;
            });
    };

    press(SDL_SCANCODE_F5);
    press(SDL_SCANCODE_7);
    press(SDL_SCANCODE_F7);
    press(SDL_SCANCODE_5);  // consumed by the hook, so the slot stays 7
    CHECK(pump());
    CHECK(saved.size() == 1 && saved[0].string().ends_with(".state2"));
    CHECK(loaded.size() == 1 && loaded[0].string().ends_with(".state7"));
    CHECK(coins == 1 && host.slot() == 7);
    press(SDL_SCANCODE_0);
    CHECK(pump() && host.slot() == 0);

    const std::vector<uint32_t> frame(64U * 48U, 0xFF808080U);
    host.present(frame.data(), 64, 48);
    CHECK(host.destination().w == 400.0f && host.destination().x == 300.0f);
    press(SDL_SCANCODE_F8);
    press(SDL_SCANCODE_F9);
    CHECK(pump() && !host.aspect_ratio() && host.crt_filter());
    host.present(frame.data(), 32, 24, 64);  // smaller picture, wider rows
    CHECK(host.destination().w == 1000.0f);

    const std::vector<int16_t> samples(1024, 0);
    CHECK(host.has_audio() && host.audio_wants_more());
    host.queue_audio(samples.data(), samples.size());
    host.pace();
    host.pace();

    press(SDL_SCANCODE_ESCAPE);
    CHECK(!pump());
    host.close();
    CHECK(!host.is_open());
    std::printf("sdl_host_tests: ALL PASSED\n");
    return 0;
}
