#include "dragon/frontend/sdl_host.h"

#include <cstdio>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include "dragon/save_state.h"

namespace dragon::frontend {

SDL_FRect fit_rect(int out_width, int out_height, float aspect) noexcept {
    const float w = static_cast<float>(out_width);
    const float h = static_cast<float>(out_height);
    SDL_FRect rect{0.0f, 0.0f, w, h};
    if (aspect <= 0.0f || out_width <= 0 || out_height <= 0) {
        return rect;
    }
    if (w / h > aspect) {
        rect.w = h * aspect;
        rect.x = (w - rect.w) * 0.5f;
    } else {
        rect.h = w / aspect;
        rect.y = (h - rect.h) * 0.5f;
    }
    return rect;
}

bool SdlHost::open(const HostConfig& config) {
    close();
    config_ = config;
    slot_ = config.state_slot;
    fullscreen_ = config.fullscreen;
    quit_ = false;
    next_frame_ns_ = 0;

    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "error: SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    const SDL_WindowFlags flags =
        SDL_WINDOW_RESIZABLE | (config.fullscreen ? SDL_WINDOW_FULLSCREEN : 0U);
    window_ = SDL_CreateWindow(config.title.c_str(), config.window_width, config.window_height,
                               flags);
    renderer_ = window_ != nullptr ? SDL_CreateRenderer(window_, nullptr) : nullptr;
    if (renderer_ == nullptr) {
        std::fprintf(stderr, "error: cannot create the SDL window: %s\n", SDL_GetError());
        close();
        return false;
    }
    if (config.vsync) {
        SDL_SetRenderVSync(renderer_, 1);
    }

    if (config.audio_rate > 0) {
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_S16;
        spec.channels = config.audio_channels;
        spec.freq = config.audio_rate;
        if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr,
                                               nullptr);
        }
        if (audio_ != nullptr) {
            SDL_ResumeAudioStreamDevice(audio_);
        } else {
            std::fprintf(stderr, "warning: no audio: %s\n", SDL_GetError());
        }
    }
    return true;
}

void SdlHost::close() {
    if (window_ == nullptr && renderer_ == nullptr && audio_ == nullptr) {
        return;
    }
    if (audio_ != nullptr) {
        SDL_DestroyAudioStream(audio_);
    }
    if (texture_ != nullptr) {
        SDL_DestroyTexture(texture_);
    }
    if (renderer_ != nullptr) {
        SDL_DestroyRenderer(renderer_);
    }
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
    }
    audio_ = nullptr;
    texture_ = nullptr;
    renderer_ = nullptr;
    window_ = nullptr;
    texture_width_ = 0;
    texture_height_ = 0;
    SDL_Quit();
}

SdlHost::Action SdlHost::handle_key(const SDL_KeyboardEvent& key) {
    const SDL_Scancode code = key.scancode;
    if (code == SDL_SCANCODE_ESCAPE) {
        quit_ = true;
    } else if (code == SDL_SCANCODE_F5) {
        return Action::Save;
    } else if (code == SDL_SCANCODE_F7) {
        return Action::Load;
    } else if (code == SDL_SCANCODE_F8) {
        config_.aspect_ratio = !config_.aspect_ratio;
        std::printf("[DragonRecomp] Aspect ratio correction: %s\n",
                    config_.aspect_ratio ? "ON" : "OFF (stretched)");
    } else if (code == SDL_SCANCODE_F9) {
        config_.crt_filter = !config_.crt_filter;
        std::printf("[DragonRecomp] CRT scanlines: %s\n", config_.crt_filter ? "ON" : "OFF");
    } else if (code == SDL_SCANCODE_F11 ||
               (code == SDL_SCANCODE_RETURN && (key.mod & SDL_KMOD_ALT) != 0)) {
        fullscreen_ = !fullscreen_;
        SDL_SetWindowFullscreen(window_, fullscreen_);
        std::printf("[DragonRecomp] Fullscreen: %s\n", fullscreen_ ? "ON" : "OFF");
    } else if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0) {
        // Scancodes run 1..9 and then 0.
        slot_ = code == SDL_SCANCODE_0 ? 0 : static_cast<int>(code - SDL_SCANCODE_1) + 1;
        std::printf("[DragonRecomp] Selected state slot %d\n", slot_);
    }
    return Action::None;
}

std::filesystem::path SdlHost::state_path(bool saving) const {
    return dragon::resolve_state_path(config_.rom_path, config_.save_state_path,
                                      config_.load_state_path, slot_, config_.state_slot, saving);
}

void SdlHost::report_state(bool saving, const std::filesystem::path& path, bool ok) {
    // Said on screen too: from Studio or a packaged game nobody sees stdout.
    const std::string slot = std::to_string(slot_);
    if (ok) {
        std::printf("[DragonRecomp] %s state %s slot %d: %s\n", saving ? "Saved" : "Loaded",
                    saving ? "to" : "from", slot_, path.string().c_str());
        input_.notify(std::string(saving ? "Estado guardado" : "Estado cargado") + " (ranura " +
                      slot + ")");
        return;
    }
    std::fprintf(stderr, "[DragonRecomp] Failed to %s state in slot %d: %s\n",
                 saving ? "save" : "load", slot_, path.string().c_str());
    input_.notify(saving ? std::string("No se pudo guardar el estado")
                         : "No hay estado en la ranura " + slot);
}

bool SdlHost::ensure_texture(int width, int height) {
    if (texture_ != nullptr && width == texture_width_ && height == texture_height_) {
        return true;
    }
    if (texture_ != nullptr) {
        SDL_DestroyTexture(texture_);
    }
    texture_ = SDL_CreateTexture(renderer_, config_.pixel_format, SDL_TEXTUREACCESS_STREAMING,
                                 width, height);
    if (texture_ == nullptr) {
        return false;
    }
    SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_NEAREST);
    texture_width_ = width;
    texture_height_ = height;
    return true;
}

void SdlHost::present(const uint32_t* pixels, int width, int height, int stride,
                      const SDL_FRect* source) {
    if (renderer_ == nullptr || pixels == nullptr || width <= 0 || height <= 0 ||
        !ensure_texture(width, height)) {
        return;
    }
    if (stride <= 0) {
        stride = width;
    }

    if (config_.crt_filter && config_.crt_style == CrtStyle::DimRows) {
        const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(config_.pixel_format);
        const unsigned alpha_shift = details != nullptr && details->Rshift == 24 ? 0U : 24U;
        scanline_buffer_.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
        for (int y = 0; y < height; ++y) {
            const uint32_t* src = pixels + static_cast<size_t>(y) * static_cast<size_t>(stride);
            uint32_t* dst = &scanline_buffer_[static_cast<size_t>(y) * static_cast<size_t>(width)];
            const bool dim = (y & 1) != 0;
            for (int x = 0; x < width; ++x) {
                dst[x] = dim ? dim_pixel(src[x], alpha_shift) : src[x];
            }
        }
        pixels = scanline_buffer_.data();
        stride = width;
    }
    SDL_UpdateTexture(texture_, nullptr, pixels, stride * static_cast<int>(sizeof(uint32_t)));

    int out_w = 0;
    int out_h = 0;
    SDL_GetRenderOutputSize(renderer_, &out_w, &out_h);
    destination_ = fit_rect(out_w, out_h, config_.aspect_ratio ? config_.target_aspect : 0.0f);

    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_RenderTexture(renderer_, texture_, source, &destination_);
    if (config_.crt_filter && config_.crt_style == CrtStyle::Lines) {
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, config_.crt_line_alpha);
        for (float y = destination_.y; y < destination_.y + destination_.h; y += 3.0f) {
            SDL_RenderLine(renderer_, destination_.x, y, destination_.x + destination_.w, y);
        }
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    }
    input_.render(renderer_);
    SDL_RenderPresent(renderer_);
}

bool SdlHost::audio_wants_more() const noexcept {
    return audio_ != nullptr && SDL_GetAudioStreamQueued(audio_) < config_.audio_max_queued_bytes;
}

void SdlHost::queue_audio(const int16_t* samples, size_t count) {
    if (count > 0U && audio_wants_more()) {
        SDL_PutAudioStreamData(audio_, samples, static_cast<int>(count * sizeof(int16_t)));
    }
}

void SdlHost::pace() {
    const uint64_t frame = config_.frame_ns;
    const uint64_t now = SDL_GetTicksNS();
    if (next_frame_ns_ == 0U) {
        next_frame_ns_ = now + frame;
        return;
    }
    if (now < next_frame_ns_) {
        SDL_DelayNS(next_frame_ns_ - now);
    }
    next_frame_ns_ += frame;
    if (now > next_frame_ns_ + frame * 4U) {
        next_frame_ns_ = now + frame;
    }
}

}  // namespace dragon::frontend
