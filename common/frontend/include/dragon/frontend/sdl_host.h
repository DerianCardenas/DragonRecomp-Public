#pragma once

// The SDL3 side shared by the ten runtimes (Spec 008, task 5.5): window, streaming
// texture with aspect correction and CRT scanlines, audio stream, frame pacing and
// the common hotkeys — Esc, F5/F7 save states, 0-9 slots, F8 aspect, F9 CRT and
// F11 / Alt+Enter fullscreen. Bindings, gamepads and the F1 overlay come from
// HostInput.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "dragon/frontend/host_input.h"

namespace dragon::frontend {

enum class CrtStyle {
    DimRows,  // every other row of the picture at 55% brightness
    Lines,    // a translucent line every three output pixels
};

struct HostConfig {
    std::string title = "DragonRecomp";
    const char* console_id = "";  // one of dragon::input::console_buttons()'s ids
    int window_width = 640;
    int window_height = 480;
    bool fullscreen = false;
    bool vsync = false;

    // Pixels are 32-bit: SDL_PIXELFORMAT_RGBA8888, ABGR8888 or RGBA32.
    SDL_PixelFormat pixel_format = SDL_PIXELFORMAT_ABGR8888;
    float target_aspect = 4.0f / 3.0f;
    bool aspect_ratio = true;
    bool crt_filter = false;
    CrtStyle crt_style = CrtStyle::Lines;
    uint8_t crt_line_alpha = 80;

    int audio_rate = 0;  // 0 opens no audio device
    int audio_channels = 2;
    int audio_max_queued_bytes = 0;  // queue_audio() drops samples beyond this

    uint64_t frame_ns = 16'666'667ULL;

    std::filesystem::path rom_path;
    std::filesystem::path save_state_path;
    std::filesystem::path load_state_path;
    int state_slot = 0;  // the command line's slot, selected at start
};

// The largest rectangle of the given width/height ratio centred in the output;
// the whole output when `aspect` is not positive.
SDL_FRect fit_rect(int out_width, int out_height, float aspect) noexcept;

// `pixel` at 55% brightness; `alpha_shift` locates the channel to keep.
constexpr uint32_t dim_pixel(uint32_t pixel, unsigned alpha_shift) noexcept {
    uint32_t out = pixel & (0xFFU << alpha_shift);
    for (unsigned shift = 0; shift < 32U; shift += 8U) {
        if (shift != alpha_shift) {
            out |= ((((pixel >> shift) & 0xFFU) * 55U) / 100U) << shift;
        }
    }
    return out;
}

struct IgnoreKeys {
    bool operator()(SDL_Scancode /*key*/) const noexcept { return false; }
};

class SdlHost {
public:
    SdlHost() = default;
    ~SdlHost() { close(); }
    SdlHost(const SdlHost&) = delete;
    SdlHost& operator=(const SdlHost&) = delete;

    // Creates the window, renderer and audio stream. On failure the reason is
    // printed and nothing stays open. A missing audio device is not a failure.
    bool open(const HostConfig& config);
    void close();
    bool is_open() const noexcept { return renderer_ != nullptr; }

    // Handles every pending event. `save` and `load` take the state file's path
    // and return whether it worked; `key` sees key presses first and returns true
    // to consume one. Returns false once the player asked to quit.
    template <typename Save, typename Load, typename Key = IgnoreKeys>
    bool pump(Save&& save, Load&& load, Key&& key = Key{}) {
        input_.ensure(config_.console_id, config_.rom_path, false);
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            // The overlay gets every event first: while it is open, or while it is
            // waiting for a key to assign, the game must not also see that input.
            if (input_.handle_event(ev)) {
                continue;
            }
            if (ev.type == SDL_EVENT_QUIT) {
                quit_ = true;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && !key(ev.key.scancode)) {
                const Action action = handle_key(ev.key);
                if (action == Action::Save) {
                    const auto path = state_path(true);
                    report_state(true, path, save(path));
                } else if (action == Action::Load) {
                    const auto path = state_path(false);
                    report_state(false, path, load(path));
                }
            }
        }
        return !quit_;
    }

    HostInput& input() noexcept { return input_; }

    // Draws one frame of `width` x `height` pixels, `stride` pixels apart from row
    // to row (0 = width); `source` selects the visible part.
    void present(const uint32_t* pixels, int width, int height, int stride = 0,
                 const SDL_FRect* source = nullptr);
    // Where the last frame landed, in output pixels.
    const SDL_FRect& destination() const noexcept { return destination_; }

    bool has_audio() const noexcept { return audio_ != nullptr; }
    SDL_AudioStream* audio_stream() noexcept { return audio_; }
    // True while less than audio_max_queued_bytes is waiting to be played.
    bool audio_wants_more() const noexcept;
    // Queues `count` samples (not frames), dropping them when the queue is full.
    void queue_audio(const int16_t* samples, size_t count);

    // Sleeps until the next frame is due. Falls back to "now" after a stall.
    void pace();
    void reset_pacing() noexcept { next_frame_ns_ = 0; }
    void set_frame_ns(uint64_t ns) noexcept { config_.frame_ns = ns; }

    int slot() const noexcept { return slot_; }
    bool aspect_ratio() const noexcept { return config_.aspect_ratio; }
    bool crt_filter() const noexcept { return config_.crt_filter; }

private:
    enum class Action { None, Save, Load };

    Action handle_key(const SDL_KeyboardEvent& key);
    std::filesystem::path state_path(bool saving) const;
    void report_state(bool saving, const std::filesystem::path& path, bool ok);
    bool ensure_texture(int width, int height);

    HostConfig config_;
    HostInput input_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    SDL_AudioStream* audio_ = nullptr;
    int texture_width_ = 0;
    int texture_height_ = 0;
    std::vector<uint32_t> scanline_buffer_;
    SDL_FRect destination_{};
    uint64_t next_frame_ns_ = 0;
    int slot_ = 0;
    bool fullscreen_ = false;
    bool quit_ = false;
};

}  // namespace dragon::frontend

namespace dragon {
using SdlHost = frontend::SdlHost;
}
