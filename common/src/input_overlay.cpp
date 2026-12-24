#include "dragon/input_overlay.h"

namespace dragon::input {

OverlayModel::OverlayModel(InputMap& map, std::filesystem::path save_path)
    : map_(&map), save_path_(std::move(save_path)) {}

void OverlayModel::open() {
    mode_ = Mode::kBrowsing;
    selection_ = 0;
    status_.clear();
}

void OverlayModel::close() {
    mode_ = Mode::kClosed;
    status_.clear();
}

void OverlayModel::toggle() {
    if (mode_ == Mode::kClosed) {
        open();
    } else {
        close();
    }
}

void OverlayModel::move(int delta) {
    if (mode_ != Mode::kBrowsing || map_->count() == 0U) {
        return;
    }
    const auto n = static_cast<long long>(map_->count());
    auto next = (static_cast<long long>(selection_) + delta) % n;
    if (next < 0) {
        next += n;  // wrap around rather than stopping at the ends
    }
    selection_ = static_cast<size_t>(next);
}

void OverlayModel::begin_capture_key() {
    if (mode_ != Mode::kBrowsing) {
        return;
    }
    mode_ = Mode::kCaptureKey;
    set_status("Pulsa una tecla (Esc para cancelar)");
}

void OverlayModel::begin_capture_pad() {
    if (mode_ != Mode::kBrowsing) {
        return;
    }
    mode_ = Mode::kCapturePad;
    set_status("Pulsa un boton del mando (Esc para cancelar)");
}

void OverlayModel::cancel() {
    if (mode_ == Mode::kCaptureKey || mode_ == Mode::kCapturePad) {
        mode_ = Mode::kBrowsing;
        status_.clear();
        return;
    }
    close();
}

void OverlayModel::clear_selected() {
    if (mode_ != Mode::kBrowsing || selection_ >= map_->count()) {
        return;
    }
    map_->binding(selection_) = Binding{};
    dirty_ = true;
    set_status("Sin asignar");
}

void OverlayModel::reset_defaults() {
    if (mode_ == Mode::kClosed) {
        return;
    }
    map_->reset_to_defaults();
    mode_ = Mode::kBrowsing;
    dirty_ = true;
    set_status("Valores por defecto restaurados");
}

bool OverlayModel::save() {
    if (save_path_.empty()) {
        set_status("No hay donde guardar");
        return false;
    }
    if (!map_->save(save_path_)) {
        set_status("No se pudo guardar");
        return false;
    }
    dirty_ = false;
    set_status("Guardado");
    return true;
}

bool OverlayModel::capture_key(int scancode) {
    if (mode_ != Mode::kCaptureKey || selection_ >= map_->count() || scancode == kUnbound) {
        return false;
    }
    map_->bind_key(selection_, scancode);
    mode_ = Mode::kBrowsing;
    dirty_ = true;
    set_status("Tecla asignada");
    return true;
}

bool OverlayModel::capture_pad_button(int pad_button) {
    if (mode_ != Mode::kCapturePad || selection_ >= map_->count() || pad_button == kUnbound) {
        return false;
    }
    map_->bind_pad_button(selection_, pad_button);
    mode_ = Mode::kBrowsing;
    dirty_ = true;
    set_status("Boton asignado");
    return true;
}

bool OverlayModel::capture_axis(int axis_index, int dir) {
    if (mode_ != Mode::kCapturePad || selection_ >= map_->count() || axis_index == kUnbound ||
        dir == 0) {
        return false;
    }
    map_->bind_axis(selection_, axis_index, dir);
    mode_ = Mode::kBrowsing;
    dirty_ = true;
    set_status("Eje asignado");
    return true;
}

}  // namespace dragon::input
