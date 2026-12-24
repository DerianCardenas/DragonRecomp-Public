#include "dragon/frontend/overlay.h"

#include <cstdio>

namespace dragon::frontend {
namespace {

constexpr float kGlyph = static_cast<float>(SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE);
constexpr float kScale = 2.0f;  // the guest framebuffer is small; 8px text is unreadable
constexpr float kLine = kGlyph * kScale + 4.0f;
constexpr float kMargin = 12.0f;

void draw_text(SDL_Renderer* r, float x, float y, const char* text) {
    SDL_SetRenderScale(r, kScale, kScale);
    SDL_RenderDebugText(r, x / kScale, y / kScale, text);
    SDL_SetRenderScale(r, 1.0f, 1.0f);
}

}  // namespace

std::string key_name(int scancode) {
    if (scancode == input::kUnbound) {
        return "-";
    }
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
    if (name == nullptr || name[0] == '\0') {
        return "#" + std::to_string(scancode);
    }
    return name;
}

std::string pad_button_name(int pad_button) {
    if (pad_button == input::kUnbound) {
        return "-";
    }
    const char* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(pad_button));
    if (name == nullptr || name[0] == '\0') {
        return "#" + std::to_string(pad_button);
    }
    return name;
}

std::string axis_name(int axis_index, int dir) {
    if (axis_index == input::kUnbound || dir == 0) {
        return "";
    }
    const char* name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(axis_index));
    std::string out = name != nullptr ? name : std::to_string(axis_index);
    out += dir > 0 ? "+" : "-";
    return out;
}

bool overlay_handle_event(input::OverlayModel& model, const SDL_Event& ev, GamepadManager& pads) {
    using Mode = input::OverlayModel::Mode;

    if (pads.handle_event(ev)) {
        return false;  // hot plug is handled whether or not the overlay is open
    }
    if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_F1) {
        model.toggle();
        return true;
    }
    if (!model.visible()) {
        return false;
    }

    if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && model.mode() == Mode::kCapturePad) {
        return model.capture_pad_button(static_cast<int>(ev.gbutton.button));
    }
    if (ev.type != SDL_EVENT_KEY_DOWN) {
        // Swallow every other input event so the game never sees input meant for the
        // overlay, but let the window keep working.
        return ev.type == SDL_EVENT_KEY_UP || ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
               ev.type == SDL_EVENT_GAMEPAD_BUTTON_UP;
    }

    const SDL_Scancode sc = ev.key.scancode;
    if (model.mode() == Mode::kCaptureKey) {
        if (sc == SDL_SCANCODE_ESCAPE) {
            model.cancel();
        } else {
            model.capture_key(static_cast<int>(sc));
        }
        return true;
    }
    if (model.mode() == Mode::kCapturePad) {
        if (sc == SDL_SCANCODE_ESCAPE) {
            model.cancel();
        }
        return true;
    }

    switch (sc) {
        case SDL_SCANCODE_UP:
            model.move(-1);
            break;
        case SDL_SCANCODE_DOWN:
            model.move(1);
            break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            model.begin_capture_key();
            break;
        case SDL_SCANCODE_G:
            model.begin_capture_pad();
            break;
        case SDL_SCANCODE_DELETE:
        case SDL_SCANCODE_BACKSPACE:
            model.clear_selected();
            break;
        case SDL_SCANCODE_R:
            model.reset_defaults();
            break;
        case SDL_SCANCODE_S:
            model.save();
            break;
        case SDL_SCANCODE_ESCAPE:
        case SDL_SCANCODE_F1:
            model.cancel();
            break;
        default:
            break;
    }
    return true;
}

void overlay_poll_pads(input::OverlayModel& model, const GamepadManager& pads) {
    if (model.mode() != input::OverlayModel::Mode::kCapturePad) {
        return;
    }
    int dir = 0;
    // A generous dead zone here: a resting stick must not be taken as a binding.
    const int axis = pads.first_active_axis(24000, dir);
    if (axis != input::kUnbound) {
        model.capture_axis(axis, dir);
    }
}

void overlay_render(const input::OverlayModel& model, SDL_Renderer* renderer) {
    if (!model.visible() || renderer == nullptr) {
        return;
    }
    const input::InputMap& map = model.map();

    int out_w = 0, out_h = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 208);
    SDL_RenderFillRect(renderer, nullptr);

    float y = kMargin;
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    char head[128];
    std::snprintf(head, sizeof(head), "CONTROLES - %s", map.console().console_id);
    draw_text(renderer, kMargin, y, head);
    y += kLine * 1.5f;

    for (size_t i = 0; i < map.count(); ++i) {
        const input::Binding& b = map.binding(i);
        std::string pad = pad_button_name(b.pad_button);
        const std::string ax = axis_name(b.axis, b.axis_dir);
        if (!ax.empty()) {
            pad = pad == "-" ? ax : pad + " / " + ax;
        }
        char row[192];
        std::snprintf(row, sizeof(row), "%c %-14s %-12s %-12s %s",
                      i == model.selection() ? '>' : ' ', map.button(i).label,
                      key_name(b.key).c_str(), key_name(b.alt_key).c_str(), pad.c_str());
        if (i == model.selection()) {
            SDL_SetRenderDrawColor(renderer, 255, 220, 120, 255);
        } else {
            SDL_SetRenderDrawColor(renderer, 200, 200, 200, 255);
        }
        draw_text(renderer, kMargin, y, row);
        y += kLine;
        if (y > static_cast<float>(out_h) - kLine * 3.0f) {
            break;  // the guest window can be shorter than the whole list
        }
    }

    SDL_SetRenderDrawColor(renderer, 150, 200, 255, 255);
    draw_text(
        renderer, kMargin, static_cast<float>(out_h) - kLine * 2.0f,
        "Flechas: mover  Enter: tecla  G: mando  Supr: quitar  R: defecto  S: guardar  F1: cerrar");
    if (!model.status().empty()) {
        SDL_SetRenderDrawColor(renderer, 160, 255, 160, 255);
        draw_text(renderer, kMargin, static_cast<float>(out_h) - kLine, model.status().c_str());
    }
}

void Toast::show(std::string text, uint64_t now_ms, uint64_t duration_ms) {
    text_ = std::move(text);
    until_ms_ = now_ms + duration_ms;
}

void Toast::render(SDL_Renderer* renderer, uint64_t now_ms) const {
    if (renderer == nullptr || text_.empty() || now_ms >= until_ms_) {
        return;
    }
    int out_w = 0, out_h = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h);
    (void)out_w;
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    draw_text(renderer, kMargin, static_cast<float>(out_h) - kLine, text_.c_str());
}

}  // namespace dragon::frontend
