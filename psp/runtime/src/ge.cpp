#include "psp/ge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "psp/bus.h"

namespace dragon::psp {

namespace {

inline float ge_float24(uint32_t arg) noexcept {
    const uint32_t bits = (arg & 0x00FFFFFFU) << 8U;
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

inline void set_identity(std::array<float, 16>& m) noexcept {
    m.fill(0.0f);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

// Column-major 4x4 * vec4
inline void mul_mat4_vec4(const std::array<float, 16>& m, const float v[4], float out[4]) noexcept {
    out[0] = m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12] * v[3];
    out[1] = m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13] * v[3];
    out[2] = m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14] * v[3];
    out[3] = m[3] * v[0] + m[7] * v[1] + m[11] * v[2] + m[15] * v[3];
}

inline uint32_t conv_565_to_abgr(uint16_t c) noexcept {
    const uint32_t r = ((c & 0x001FU) * 255U) / 31U;
    const uint32_t g = (((c >> 5U) & 0x003FU) * 255U) / 63U;
    const uint32_t b = (((c >> 11U) & 0x001FU) * 255U) / 31U;
    return 0xFF000000U | (b << 16U) | (g << 8U) | r;
}

inline uint32_t conv_5551_to_abgr(uint16_t c) noexcept {
    const uint32_t r = ((c & 0x001FU) * 255U) / 31U;
    const uint32_t g = (((c >> 5U) & 0x001FU) * 255U) / 31U;
    const uint32_t b = (((c >> 10U) & 0x001FU) * 255U) / 31U;
    const uint32_t a = (c & 0x8000U) ? 255U : 0U;
    return (a << 24U) | (b << 16U) | (g << 8U) | r;
}

inline uint32_t conv_4444_to_abgr(uint16_t c) noexcept {
    const uint32_t r = (c & 0x000FU) * 17U;
    const uint32_t g = ((c >> 4U) & 0x000FU) * 17U;
    const uint32_t b = ((c >> 8U) & 0x000FU) * 17U;
    const uint32_t a = ((c >> 12U) & 0x000FU) * 17U;
    return (a << 24U) | (b << 16U) | (g << 8U) | r;
}

inline uint16_t conv_abgr_to_565(uint32_t c) noexcept {
    const uint32_t r = (c & 0xFFU) >> 3U;
    const uint32_t g = ((c >> 8U) & 0xFFU) >> 2U;
    const uint32_t b = ((c >> 16U) & 0xFFU) >> 3U;
    return static_cast<uint16_t>(r | (g << 5U) | (b << 11U));
}

inline uint16_t conv_abgr_to_5551(uint32_t c) noexcept {
    const uint32_t r = (c & 0xFFU) >> 3U;
    const uint32_t g = ((c >> 8U) & 0xFFU) >> 3U;
    const uint32_t b = ((c >> 16U) & 0xFFU) >> 3U;
    const uint32_t a = ((c >> 24U) & 0x80U) ? 1U : 0U;
    return static_cast<uint16_t>(r | (g << 5U) | (b << 10U) | (a << 15U));
}

inline uint16_t conv_abgr_to_4444(uint32_t c) noexcept {
    const uint32_t r = (c & 0xFFU) >> 4U;
    const uint32_t g = ((c >> 8U) & 0xFFU) >> 4U;
    const uint32_t b = ((c >> 16U) & 0xFFU) >> 4U;
    const uint32_t a = ((c >> 24U) & 0xFFU) >> 4U;
    return static_cast<uint16_t>(r | (g << 4U) | (b << 8U) | (a << 12U));
}

inline uint32_t align_up(uint32_t v, uint32_t a) noexcept {
    return (v + (a - 1U)) & ~(a - 1U);
}

inline float read_f32(const PspBus& bus, uint32_t addr) noexcept {
    const uint32_t raw = bus.read32(addr);
    float f = 0.0f;
    std::memcpy(&f, &raw, sizeof(f));
    return f;
}

// BLEND (0xDF): source factor, destination factor and equation in three nibbles.
// Factor 0 and 1 name the other color; 2..9 are (doubled) alphas; 10 is the fixed color.
void apply_blend_func(uint32_t reg, uint32_t fix_src, uint32_t fix_dst,
                      dragon::gpu3d::DrawState& state) noexcept {
    using dragon::gpu3d::BlendEquation;
    using dragon::gpu3d::BlendFactor;
    using dragon::gpu3d::BlendMode;
    const uint32_t src = reg & 0x0FU;
    const uint32_t dst = (reg >> 4U) & 0x0FU;
    const uint32_t equation = (reg >> 8U) & 0x07U;
    if (src == 2U && dst == 3U && equation == 0U) {
        state.blend = BlendMode::AlphaBlend;
        return;
    }
    const auto factor = [](uint32_t code, BlendFactor other, BlendFactor inv_other) noexcept {
        if (code == 0U)
            return other;
        if (code == 1U)
            return inv_other;
        if (code >= 10U)
            return BlendFactor::Constant;
        constexpr uint32_t kFirstAlpha = static_cast<uint32_t>(BlendFactor::SrcAlpha);
        return static_cast<BlendFactor>(kFirstAlpha + code - 2U);
    };
    state.blend = BlendMode::Factors;
    state.src_factor = factor(src, BlendFactor::DstColor, BlendFactor::InvDstColor);
    state.dst_factor = factor(dst, BlendFactor::SrcColor, BlendFactor::InvSrcColor);
    state.equation = static_cast<BlendEquation>(
        std::min<uint32_t>(equation, static_cast<uint32_t>(BlendEquation::AbsDiff)));
    state.src_constant = fix_src;
    state.dst_constant = fix_dst;
}

// SCE_ERROR_INVALID_ID
constexpr int kErrorInvalidId = static_cast<int>(0x80000100U);

}  // namespace

PspGe::PspGe() : gpu3d_(kScreenWidth, kScreenHeight) {
    reset();
}

void PspGe::reset() {
    gpu3d_.resize(kScreenWidth, kScreenHeight);
    gpu3d_.set_viewport(
        {0, 0, static_cast<int32_t>(kScreenWidth), static_cast<int32_t>(kScreenHeight)});
    gpu3d_.clear(0xFF000000U, 1.0f);

    display_top_addr_ = 0x04000000U;
    display_buf_width_ = 512U;
    display_pixel_format_ = 3U;

    base_addr_ = 0;
    offset_addr_ = 0;
    vaddr_ = 0;
    iaddr_ = 0;
    vtype_ = 0;
    fb_ptr_ = 0x04000000U;
    fb_width_ = 512U;
    fb_pixel_format_ = 3U;
    zbuf_ptr_ = 0x04088000U;
    zbuf_width_ = 512U;

    clear_mode_ = false;
    clear_flags_ = 0;
    cull_enable_ = false;
    cull_dir_ = 0;
    texture_enable_ = false;
    alpha_blend_enable_ = false;
    alpha_test_enable_ = false;
    alpha_test_ref_ = 0;
    depth_test_enable_ = false;
    depth_func_ = 2U;
    depth_write_disable_ = false;
    blend_mode_ = 0x32U;  // source alpha, one minus source alpha, add
    blend_fix_src_ = 0;
    blend_fix_dst_ = 0;
    scissor_tl_ = 0;
    scissor_br_ = (kScreenWidth - 1U) | ((kScreenHeight - 1U) << 10U);
    tex_func_ = 0;

    set_identity(world_mtx_);
    set_identity(view_mtx_);
    set_identity(proj_mtx_);
    world_idx_ = view_idx_ = proj_idx_ = 0;

    vp_xscale_ = 240.0f;
    vp_yscale_ = -136.0f;
    vp_zscale_ = 32767.0f;
    vp_xcenter_ = 2048.0f;
    vp_ycenter_ = 2048.0f;
    vp_zcenter_ = 32768.0f;
    offset_x_ = 1808.0f;
    offset_y_ = 1912.0f;
    tex_scale_u_ = 1.0f;
    tex_scale_v_ = 1.0f;
    tex_offset_u_ = 0.0f;
    tex_offset_v_ = 0.0f;

    tex_addr_ = 0;
    tex_buf_width_ = 64U;
    tex_width_ = 64U;
    tex_height_ = 64U;
    tex_format_ = 3U;
    tex_swizzled_ = false;
    tex_clamp_u_ = false;
    tex_clamp_v_ = false;
    clut_addr_ = 0;
    clut_format_ = 0xFF03U;
    clut_rgba_.fill(0xFFFFFFFFU);
    ++tex_generation_;
    ++palette_generation_;
    textures_decoded_ = 0;

    for (auto& l : lists_)
        l = GeListState{};
    next_list_id_ = 1;
    commands_executed_ = 0;
    triangles_submitted_ = 0;
    has_ge_drawn_ = false;
}

void PspGe::set_display_framebuf(uint32_t top_addr, uint32_t buf_width, uint32_t pixel_format) {
    if (top_addr != 0U)
        display_top_addr_ = top_addr;
    if (buf_width != 0U)
        display_buf_width_ = buf_width;
    display_pixel_format_ = pixel_format & 3U;
}

int PspGe::enqueue_list(PspBus& bus, uint32_t list_addr, uint32_t stall_addr, int cb_id) {
    (void)cb_id;
    const int id = next_list_id_++;
    auto& slot = lists_[static_cast<size_t>(id) % lists_.size()];
    slot = GeListState{};
    slot.active = true;
    slot.finished = false;
    slot.pc = list_addr;
    slot.stall_addr = stall_addr;
    execute_list(bus, slot);
    return id;
}

bool PspGe::is_live_list(int list_id) const noexcept {
    // Only the last lists_.size() ids still own their slot.
    return list_id > 0 && list_id < next_list_id_ &&
           next_list_id_ - list_id <= static_cast<int>(lists_.size());
}

int PspGe::update_stall_addr(PspBus& bus, int list_id, uint32_t stall_addr) {
    if (!is_live_list(list_id)) {
        return kErrorInvalidId;
    }
    auto& slot = lists_[static_cast<size_t>(list_id) % lists_.size()];
    slot.stall_addr = stall_addr;
    if (slot.active && !slot.finished) {
        execute_list(bus, slot);
    }
    return 0;
}

int PspGe::list_sync(int list_id) const {
    // Lists run to completion when enqueued, so any valid id is done.
    return (list_id > 0 && list_id < next_list_id_) ? 0 : kErrorInvalidId;
}

int PspGe::draw_sync() const {
    return 0;  // Completed
}

void PspGe::execute_list(PspBus& bus, GeListState& list) {
    constexpr uint32_t kMaxCommandsPerKick = 262144U;
    // The CPU may have rewritten texels since the previous kick.
    ++tex_generation_;
    uint32_t count = 0;
    while (list.active && !list.finished && count < kMaxCommandsPerKick) {
        if (list.stall_addr != 0U &&
            PspBus::normalize_addr(list.pc) == PspBus::normalize_addr(list.stall_addr)) {
            break;
        }
        const uint32_t word = bus.read32(list.pc);
        list.pc += 4U;
        const uint8_t cmd = static_cast<uint8_t>((word >> 24U) & 0xFFU);
        const uint32_t arg = word & 0x00FFFFFFU;
        ++commands_executed_;
        ++count;
        execute_command(bus, list, cmd, arg);
    }
    if (has_ge_drawn_) {
        copy_gpu3d_to_vram(bus);
    }
}

void PspGe::execute_command(PspBus& bus, GeListState& list, uint8_t cmd, uint32_t arg) {
    switch (cmd) {
        case 0x00:
            break;  // NOP
        case 0x01:
            vaddr_ = (base_addr_ | arg) + offset_addr_;
            break;  // VADDR
        case 0x02:
            iaddr_ = (base_addr_ | arg) + offset_addr_;
            break;    // IADDR
        case 0x04: {  // PRIM
            const uint32_t prim_type = (arg >> 16U) & 0x07U;
            const uint32_t vcount = arg & 0xFFFFU;
            draw_primitive(bus, prim_type, vcount);
            break;
        }
        case 0x08:  // JUMP
            list.pc = ((base_addr_ | arg) + offset_addr_) & ~3U;
            break;
        case 0x0A:  // CALL
            if (list.call_depth < list.call_stack.size()) {
                list.call_stack[list.call_depth++] = list.pc;
                list.pc = ((base_addr_ | arg) + offset_addr_) & ~3U;
            }
            break;
        case 0x0B:  // RET
            if (list.call_depth > 0) {
                list.pc = list.call_stack[--list.call_depth];
            }
            break;
        case 0x0C:  // END
            list.finished = true;
            list.active = false;
            break;
        case 0x0F:  // FINISH
            break;
        case 0x10:  // BASE
            base_addr_ = (arg & 0x000F0000U) << 8U;
            break;
        case 0x12:
            vtype_ = arg;
            break;  // VERTEXTYPE
        case 0x13:
            offset_addr_ = arg << 8U;
            break;  // OFFSETADDR
        case 0x14:
            offset_addr_ = list.pc - 4U;
            break;  // ORIGIN

        case 0x1D:
            cull_enable_ = (arg & 1U) != 0U;
            break;
        case 0x1E:
            texture_enable_ = (arg & 1U) != 0U;
            break;
        case 0x21:
            alpha_blend_enable_ = (arg & 1U) != 0U;
            break;
        case 0x22:
            alpha_test_enable_ = (arg & 1U) != 0U;
            break;
        case 0x23:
            depth_test_enable_ = (arg & 1U) != 0U;
            break;

        // World 3x4 matrix (12 floats -> column-major 4x4 with row 3 = [0,0,0,1])
        case 0x3A:
            world_idx_ = arg & 0x0FU;
            break;
        case 0x3B:
            if (world_idx_ < 12U) {
                const uint32_t col = world_idx_ / 3U;
                const uint32_t row = world_idx_ % 3U;
                world_mtx_[col * 4U + row] = ge_float24(arg);
                world_mtx_[3] = world_mtx_[7] = world_mtx_[11] = 0.0f;
                world_mtx_[15] = 1.0f;
                ++world_idx_;
            }
            break;

        // View 3x4 matrix
        case 0x3C:
            view_idx_ = arg & 0x0FU;
            break;
        case 0x3D:
            if (view_idx_ < 12U) {
                const uint32_t col = view_idx_ / 3U;
                const uint32_t row = view_idx_ % 3U;
                view_mtx_[col * 4U + row] = ge_float24(arg);
                view_mtx_[3] = view_mtx_[7] = view_mtx_[11] = 0.0f;
                view_mtx_[15] = 1.0f;
                ++view_idx_;
            }
            break;

        // Projection 4x4 matrix
        case 0x3E:
            proj_idx_ = arg & 0x0FU;
            break;
        case 0x3F:
            if (proj_idx_ < 16U) {
                proj_mtx_[proj_idx_++] = ge_float24(arg);
            }
            break;

        // Viewport & offsets
        case 0x42:
            vp_xscale_ = ge_float24(arg);
            break;
        case 0x43:
            vp_yscale_ = ge_float24(arg);
            break;
        case 0x44:
            vp_zscale_ = ge_float24(arg);
            break;
        case 0x45:
            vp_xcenter_ = ge_float24(arg);
            break;
        case 0x46:
            vp_ycenter_ = ge_float24(arg);
            break;
        case 0x47:
            vp_zcenter_ = ge_float24(arg);
            break;
        case 0x48:
            tex_scale_u_ = ge_float24(arg);
            break;
        case 0x49:
            tex_scale_v_ = ge_float24(arg);
            break;
        case 0x4A:
            tex_offset_u_ = ge_float24(arg);
            break;
        case 0x4B:
            tex_offset_v_ = ge_float24(arg);
            break;
        case 0x4C:
            offset_x_ = static_cast<float>(arg & 0xFFFFU) / 16.0f;
            break;
        case 0x4D:
            offset_y_ = static_cast<float>(arg & 0xFFFFU) / 16.0f;
            break;

        case 0x9B:
            cull_dir_ = arg & 1U;
            break;
        case 0x9C:
            fb_ptr_ = (fb_ptr_ & 0xFF000000U) | (arg & 0x00FFFFFFU);
            break;
        case 0x9D:
            fb_width_ = arg & 0xFFFFU;
            fb_ptr_ = ((arg & 0x00FF0000U) << 8U) | (fb_ptr_ & 0x00FFFFFFU);
            if ((fb_ptr_ & 0xFF000000U) == 0U)
                fb_ptr_ |= 0x04000000U;
            break;
        case 0x9E:
            zbuf_ptr_ = (zbuf_ptr_ & 0xFF000000U) | (arg & 0x00FFFFFFU);
            break;
        case 0x9F:
            zbuf_width_ = arg & 0xFFFFU;
            zbuf_ptr_ = ((arg & 0x00FF0000U) << 8U) | (zbuf_ptr_ & 0x00FFFFFFU);
            break;

        // Texture 0
        case 0xA0:
            tex_addr_ = (tex_addr_ & 0xFF000000U) | (arg & 0x00FFFFFFU);
            break;
        case 0xA8:
            tex_buf_width_ = arg & 0xFFFFU;
            tex_addr_ = ((arg & 0x00FF0000U) << 8U) | (tex_addr_ & 0x00FFFFFFU);
            break;
        case 0xB0:
            clut_addr_ = (clut_addr_ & 0xFF000000U) | (arg & 0x00FFFFFFU);
            break;
        case 0xB1:
            clut_addr_ = ((arg & 0x00FF0000U) << 8U) | (clut_addr_ & 0x00FFFFFFU);
            break;
        case 0xB8:
            tex_width_ = 1U << std::min<uint32_t>(arg & 0x0FU, 9U);
            tex_height_ = 1U << std::min<uint32_t>((arg >> 8U) & 0x0FU, 9U);
            break;
        case 0xC2:
            tex_swizzled_ = (arg & 1U) != 0U;
            break;
        case 0xC3:
            tex_format_ = arg & 0x0FU;
            break;
        case 0xC4: {  // LOADCLUT
            const uint32_t blocks = arg & 0x3FU;
            const uint32_t byte_count = blocks * 32U;
            const uint32_t format = clut_format_ & 3U;
            const uint32_t bpp = (format == 3U) ? 4U : 2U;
            const uint32_t entries = std::min<uint32_t>(byte_count / bpp, 256U);
            bool changed = false;
            for (uint32_t i = 0; i < entries; ++i) {
                uint32_t color = 0;
                if (format == 3U) {
                    color = bus.read32(clut_addr_ + i * 4U);
                } else {
                    const uint16_t raw = bus.read16(clut_addr_ + i * 2U);
                    if (format == 0U)
                        color = conv_565_to_abgr(raw);
                    else if (format == 1U)
                        color = conv_5551_to_abgr(raw);
                    else
                        color = conv_4444_to_abgr(raw);
                }
                changed = changed || color != clut_rgba_[i];
                clut_rgba_[i] = color;
            }
            if (changed) {
                ++palette_generation_;
            }
            break;
        }
        case 0xC5:
            clut_format_ = arg;
            break;
        case 0xCB:  // TEXFLUSH
        case 0xCC:  // TEXSYNC
            ++tex_generation_;
            break;
        case 0xC7:
            tex_clamp_u_ = (arg & 1U) != 0U;
            tex_clamp_v_ = ((arg >> 8U) & 1U) != 0U;
            break;
        case 0xC9:
            tex_func_ = arg & 0x07U;
            break;
        case 0xD2:
            fb_pixel_format_ = arg & 3U;
            break;
        case 0xD3:
            clear_mode_ = (arg & 1U) != 0U;
            clear_flags_ = static_cast<uint8_t>((arg >> 8U) & 0x07U);
            break;
        case 0xDB:
            alpha_test_ref_ = static_cast<uint8_t>((arg >> 8U) & 0xFFU);
            break;
        case 0xDE:
            depth_func_ = arg & 0x07U;
            break;
        case 0xD4:
            scissor_tl_ = arg;
            break;
        case 0xD5:
            scissor_br_ = arg;
            break;
        case 0xDF:
            blend_mode_ = arg;
            break;
        case 0xE0:
            blend_fix_src_ = arg;
            break;
        case 0xE1:
            blend_fix_dst_ = arg;
            break;
        case 0xE7:
            depth_write_disable_ = (arg & 1U) != 0U;
            break;

        // Block transfer (sceGuCopyImage)
        case 0xEA:
            execute_block_transfer(bus, arg);
            ++tex_generation_;
            break;
        case 0xEB:
            xfer_src_ = (xfer_src_ & 0xFF000000U) | (arg & 0x00FFFFFFU);
            break;
        case 0xEC:
            xfer_src_w_ = arg & 0xFFFFU;
            xfer_src_ = ((arg & 0x00FF0000U) << 8U) | (xfer_src_ & 0x00FFFFFFU);
            break;
        case 0xED:
            xfer_dst_ = (xfer_dst_ & 0xFF000000U) | (arg & 0x00FFFFFFU);
            break;
        case 0xEE:
            xfer_dst_w_ = arg & 0xFFFFU;
            xfer_dst_ = ((arg & 0x00FF0000U) << 8U) | (xfer_dst_ & 0x00FFFFFFU);
            break;
        case 0xB2:
            xfer_src_pos_ = arg;
            break;
        case 0xB3:
            xfer_dst_pos_ = arg;
            break;
        case 0xB4:
            xfer_size_ = arg;
            break;

        default:
            break;
    }
}

void PspGe::decode_texture(const PspBus& bus, dragon::gpu3d::Texture2D& out_tex) {
    const uint32_t w = std::clamp(tex_width_, 1U, 512U);
    const uint32_t h = std::clamp(tex_height_, 1U, 512U);
    const uint32_t stride = (tex_buf_width_ != 0U) ? tex_buf_width_ : w;
    out_tex.width = w;
    out_tex.height = h;
    out_tex.repeat_u = !tex_clamp_u_;
    out_tex.repeat_v = !tex_clamp_v_;

    const bool indexed = tex_format_ == 4U || tex_format_ == 5U;
    const TextureKey key{tex_addr_,
                         stride,
                         w,
                         h,
                         tex_format_,
                         indexed ? palette_generation_ : 0U,
                         indexed ? clut_format_ : 0U,
                         tex_swizzled_};
    for (const auto& entry : texture_cache_) {
        if (entry.generation == tex_generation_ && entry.key == key) {
            out_tex.rgba = entry.texels.data();
            return;
        }
    }

    CachedTexture& slot = texture_cache_[next_cache_slot_];
    next_cache_slot_ = (next_cache_slot_ + 1U) % kTextureCacheSize;
    slot.key = key;
    slot.generation = tex_generation_;
    slot.texels.resize(static_cast<size_t>(w) * h);
    ++textures_decoded_;

    // CLUTFORMAT: index = ((raw >> shift) & mask) | (start * 16)
    const uint32_t clut_shift = (clut_format_ >> 2U) & 0x1FU;
    const uint32_t clut_mask = (clut_format_ >> 8U) & 0xFFU;
    const uint32_t clut_start = ((clut_format_ >> 16U) & 0x1FU) << 4U;
    const auto lookup = [&](uint32_t raw) noexcept {
        return clut_rgba_[(((raw >> clut_shift) & clut_mask) | clut_start) & 0xFFU];
    };

    auto read_tex_byte = [&](uint32_t byte_x, uint32_t y, uint32_t row_bytes) -> uint8_t {
        if (!tex_swizzled_) {
            return bus.read8(tex_addr_ + y * row_bytes + byte_x);
        }
        // PSP 16x8 byte swizzle
        const uint32_t block_x = byte_x >> 4U;
        const uint32_t block_y = y >> 3U;
        const uint32_t blocks_per_row = std::max(1U, row_bytes >> 4U);
        const uint32_t block_addr = (block_y * blocks_per_row + block_x) * 128U;
        const uint32_t in_block = ((y & 7U) << 4U) | (byte_x & 15U);
        return bus.read8(tex_addr_ + block_addr + in_block);
    };

    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t rgba = 0xFFFFFFFFU;
            switch (tex_format_) {
                case 0: {  // RGB565
                    const uint32_t rb = stride * 2U;
                    const uint16_t lo = read_tex_byte(x * 2U, y, rb);
                    const uint16_t hi = read_tex_byte(x * 2U + 1U, y, rb);
                    rgba = conv_565_to_abgr(static_cast<uint16_t>(lo | (hi << 8U)));
                    break;
                }
                case 1: {  // RGBA5551
                    const uint32_t rb = stride * 2U;
                    const uint16_t lo = read_tex_byte(x * 2U, y, rb);
                    const uint16_t hi = read_tex_byte(x * 2U + 1U, y, rb);
                    rgba = conv_5551_to_abgr(static_cast<uint16_t>(lo | (hi << 8U)));
                    break;
                }
                case 2: {  // RGBA4444
                    const uint32_t rb = stride * 2U;
                    const uint16_t lo = read_tex_byte(x * 2U, y, rb);
                    const uint16_t hi = read_tex_byte(x * 2U + 1U, y, rb);
                    rgba = conv_4444_to_abgr(static_cast<uint16_t>(lo | (hi << 8U)));
                    break;
                }
                case 3: {  // RGBA8888
                    const uint32_t rb = stride * 4U;
                    const uint32_t b0 = read_tex_byte(x * 4U + 0U, y, rb);
                    const uint32_t b1 = read_tex_byte(x * 4U + 1U, y, rb);
                    const uint32_t b2 = read_tex_byte(x * 4U + 2U, y, rb);
                    const uint32_t b3 = read_tex_byte(x * 4U + 3U, y, rb);
                    rgba = b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
                    break;
                }
                case 4: {  // T4 (4-bit indexed)
                    const uint32_t rb = std::max(1U, stride / 2U);
                    const uint8_t b = read_tex_byte(x >> 1U, y, rb);
                    const uint8_t idx = (x & 1U) ? ((b >> 4U) & 0x0FU) : (b & 0x0FU);
                    rgba = lookup(idx);
                    break;
                }
                case 5: {  // T8 (8-bit indexed)
                    rgba = lookup(read_tex_byte(x, y, stride));
                    break;
                }
                default:
                    break;
            }
            slot.texels[static_cast<size_t>(y) * w + x] = rgba;
        }
    }

    out_tex.rgba = slot.texels.data();
}

void PspGe::draw_primitive(PspBus& bus, uint32_t prim_type, uint32_t vertex_count) {
    if (vertex_count == 0U)
        return;

    const uint32_t tc_fmt = vtype_ & 0x03U;
    const uint32_t col_fmt = (vtype_ >> 2U) & 0x07U;
    const uint32_t nrm_fmt = (vtype_ >> 5U) & 0x03U;
    const uint32_t pos_fmt = (vtype_ >> 7U) & 0x03U;
    const uint32_t wgt_fmt = (vtype_ >> 9U) & 0x03U;
    const uint32_t idx_fmt = (vtype_ >> 11U) & 0x03U;
    const uint32_t wgt_cnt = ((vtype_ >> 14U) & 0x07U) + 1U;
    const bool through = ((vtype_ >> 23U) & 1U) != 0U;

    auto comp_size = [](uint32_t f) -> uint32_t {
        if (f == 1U)
            return 1U;
        if (f == 2U)
            return 2U;
        if (f == 3U)
            return 4U;
        return 0U;
    };

    // Calculate vertex stride and field offsets according to PSP GE alignment rules
    uint32_t off = 0;
    uint32_t max_align = 1;
    auto place = [&](uint32_t sz, uint32_t cnt) -> uint32_t {
        if (sz == 0)
            return off;
        max_align = std::max(max_align, sz);
        off = align_up(off, sz);
        const uint32_t start = off;
        off += sz * cnt;
        return start;
    };

    const uint32_t wgt_off = (wgt_fmt != 0) ? place(comp_size(wgt_fmt), wgt_cnt) : 0U;
    (void)wgt_off;
    const uint32_t tc_off = (tc_fmt != 0) ? place(comp_size(tc_fmt), 2U) : 0U;
    uint32_t col_sz = 0;
    if (col_fmt >= 4U && col_fmt <= 6U)
        col_sz = 2U;
    else if (col_fmt == 7U)
        col_sz = 4U;
    const uint32_t col_off = (col_sz != 0) ? place(col_sz, 1U) : 0U;
    const uint32_t nrm_off = (nrm_fmt != 0) ? place(comp_size(nrm_fmt), 3U) : 0U;
    (void)nrm_off;
    const uint32_t pos_off = (pos_fmt != 0) ? place(comp_size(pos_fmt), 3U) : 0U;
    const uint32_t vstride = align_up(off, max_align);
    if (vstride == 0U || pos_fmt == 0U)
        return;

    auto decode_vertex = [&](uint32_t vidx) -> dragon::gpu3d::Vertex3D {
        const uint32_t base = vaddr_ + vidx * vstride;
        dragon::gpu3d::Vertex3D v{};

        // Texture coordinates
        if (tc_fmt == 1U) {
            v.u = static_cast<float>(bus.read8(base + tc_off)) /
                  (through ? static_cast<float>(tex_width_) : 128.0f);
            v.v = static_cast<float>(bus.read8(base + tc_off + 1U)) /
                  (through ? static_cast<float>(tex_height_) : 128.0f);
        } else if (tc_fmt == 2U) {
            v.u = static_cast<float>(bus.read16(base + tc_off)) /
                  (through ? static_cast<float>(tex_width_) : 32768.0f);
            v.v = static_cast<float>(bus.read16(base + tc_off + 2U)) /
                  (through ? static_cast<float>(tex_height_) : 32768.0f);
        } else if (tc_fmt == 3U) {
            v.u = read_f32(bus, base + tc_off);
            v.v = read_f32(bus, base + tc_off + 4U);
            if (through) {
                if (tex_width_ > 0)
                    v.u /= static_cast<float>(tex_width_);
                if (tex_height_ > 0)
                    v.v /= static_cast<float>(tex_height_);
            }
        }
        if (!through) {
            v.u = v.u * tex_scale_u_ + tex_offset_u_;
            v.v = v.v * tex_scale_v_ + tex_offset_v_;
        }

        // Color
        uint32_t abgr = 0xFFFFFFFFU;
        if (col_fmt == 4U)
            abgr = conv_565_to_abgr(bus.read16(base + col_off));
        else if (col_fmt == 5U)
            abgr = conv_5551_to_abgr(bus.read16(base + col_off));
        else if (col_fmt == 6U)
            abgr = conv_4444_to_abgr(bus.read16(base + col_off));
        else if (col_fmt == 7U)
            abgr = bus.read32(base + col_off);
        v.r = static_cast<float>(abgr & 0xFFU) / 255.0f;
        v.g = static_cast<float>((abgr >> 8U) & 0xFFU) / 255.0f;
        v.b = static_cast<float>((abgr >> 16U) & 0xFFU) / 255.0f;
        v.a = static_cast<float>((abgr >> 24U) & 0xFFU) / 255.0f;

        // Position
        float px = 0.0f, py = 0.0f, pz = 0.0f;
        if (pos_fmt == 1U) {
            px = static_cast<float>(static_cast<int8_t>(bus.read8(base + pos_off))) /
                 (through ? 1.0f : 128.0f);
            py = static_cast<float>(static_cast<int8_t>(bus.read8(base + pos_off + 1U))) /
                 (through ? 1.0f : 128.0f);
            pz = static_cast<float>(static_cast<int8_t>(bus.read8(base + pos_off + 2U))) /
                 (through ? 1.0f : 128.0f);
        } else if (pos_fmt == 2U) {
            px = static_cast<float>(static_cast<int16_t>(bus.read16(base + pos_off))) /
                 (through ? 1.0f : 32768.0f);
            py = static_cast<float>(static_cast<int16_t>(bus.read16(base + pos_off + 2U))) /
                 (through ? 1.0f : 32768.0f);
            pz = static_cast<float>(static_cast<int16_t>(bus.read16(base + pos_off + 4U))) /
                 (through ? 1.0f : 32768.0f);
        } else {
            px = read_f32(bus, base + pos_off);
            py = read_f32(bus, base + pos_off + 4U);
            pz = read_f32(bus, base + pos_off + 8U);
        }

        if (through) {
            // Convert screen-space (0..480, 0..272, 0..65535) directly to NDC (-1..1)
            v.x = (px / (static_cast<float>(kScreenWidth) * 0.5f)) - 1.0f;
            v.y = 1.0f - (py / (static_cast<float>(kScreenHeight) * 0.5f));
            v.z = (std::clamp(pz, 0.0f, 65535.0f) / 65535.0f) * 2.0f - 1.0f;
            v.w = 1.0f;
        } else {
            float p0[4] = {px, py, pz, 1.0f};
            float p1[4], p2[4], p3[4];
            mul_mat4_vec4(world_mtx_, p0, p1);
            mul_mat4_vec4(view_mtx_, p1, p2);
            mul_mat4_vec4(proj_mtx_, p2, p3);
            const float w = (std::fabs(p3[3]) < 1e-6f) ? 1.0f : p3[3];
            // Apply the GE viewport and screen offset while still in clip space,
            // expressed relative to the rasterizer's full-screen viewport:
            //   screen.x = ndc.x * xscale + xcenter - offset_x
            //   depth    = (ndc.z * zscale + zcenter) / 65535
            constexpr float kHalfW = static_cast<float>(kScreenWidth) * 0.5f;
            constexpr float kHalfH = static_cast<float>(kScreenHeight) * 0.5f;
            v.x = p3[0] * (vp_xscale_ / kHalfW) + w * ((vp_xcenter_ - offset_x_) / kHalfW - 1.0f);
            v.y = -p3[1] * (vp_yscale_ / kHalfH) + w * (1.0f - (vp_ycenter_ - offset_y_) / kHalfH);
            v.z =
                p3[2] * (vp_zscale_ * 2.0f / 65535.0f) + w * (vp_zcenter_ * 2.0f / 65535.0f - 1.0f);
            v.w = w;
        }
        return v;
    };

    auto& verts = vertex_scratch_;
    verts.clear();
    verts.reserve(vertex_count);
    for (uint32_t i = 0; i < vertex_count; ++i) {
        uint32_t idx = i;
        if (idx_fmt == 1U)
            idx = bus.read8(iaddr_ + i);
        else if (idx_fmt == 2U)
            idx = bus.read16(iaddr_ + i * 2U);
        verts.push_back(decode_vertex(idx));
    }
    if (idx_fmt == 0U)
        vaddr_ += vertex_count * vstride;
    else
        iaddr_ += vertex_count * ((idx_fmt == 1U) ? 1U : 2U);

    const int32_t scissor_x = static_cast<int32_t>(scissor_tl_ & 0x3FFU);
    const int32_t scissor_y = static_cast<int32_t>((scissor_tl_ >> 10U) & 0x3FFU);
    gpu3d_.set_scissor({scissor_x, scissor_y,
                        static_cast<int32_t>(scissor_br_ & 0x3FFU) - scissor_x + 1,
                        static_cast<int32_t>((scissor_br_ >> 10U) & 0x3FFU) - scissor_y + 1});

    // Clear mode fast-path (GU_CLEAR_COLOR_BUFFER_BIT=1, STENCIL=2, DEPTH=4)
    if (clear_mode_) {
        if (!verts.empty()) {
            const auto& c = verts.back();
            if ((clear_flags_ & 1U) != 0U) {
                const uint32_t r = static_cast<uint32_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f);
                const uint32_t g = static_cast<uint32_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f);
                const uint32_t b = static_cast<uint32_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f);
                const uint32_t a = static_cast<uint32_t>(std::clamp(c.a, 0.0f, 1.0f) * 255.0f);
                const uint32_t abgr = (a << 24U) | (b << 16U) | (g << 8U) | r;
                gpu3d_.clear_color(abgr);
                has_ge_drawn_ = true;
            }
            if ((clear_flags_ & 4U) != 0U) {
                const float clear_z = std::clamp((c.z + 1.0f) * 0.5f, 0.0f, 1.0f);
                gpu3d_.clear_depth(clear_z);
            }
        }
        return;
    }

    dragon::gpu3d::DrawState state{};
    if (cull_enable_ && !through) {
        state.cull =
            (cull_dir_ == 0U) ? dragon::gpu3d::CullMode::Back : dragon::gpu3d::CullMode::Front;
    }
    state.depth_write = !depth_write_disable_;
    if (!depth_test_enable_) {
        state.depth_func = dragon::gpu3d::DepthFunc::Always;
    } else {
        switch (depth_func_) {
            case 0U:
                state.depth_func = dragon::gpu3d::DepthFunc::Never;
                break;
            case 1U:
                state.depth_func = dragon::gpu3d::DepthFunc::Always;
                break;
            case 2U:
                state.depth_func = dragon::gpu3d::DepthFunc::Equal;
                break;
            case 3U:
                state.depth_func = dragon::gpu3d::DepthFunc::NotEqual;
                break;
            case 4U:
                state.depth_func = dragon::gpu3d::DepthFunc::Less;
                break;
            case 5U:
                state.depth_func = dragon::gpu3d::DepthFunc::LessEqual;
                break;
            case 6U:
                state.depth_func = dragon::gpu3d::DepthFunc::Greater;
                break;
            case 7U:
                state.depth_func = dragon::gpu3d::DepthFunc::GreaterEqual;
                break;
            default:
                state.depth_func = dragon::gpu3d::DepthFunc::Less;
                break;
        }
    }
    if (alpha_blend_enable_) {
        apply_blend_func(blend_mode_, blend_fix_src_, blend_fix_dst_, state);
    }
    if (alpha_test_enable_) {
        state.alpha_test_ref = alpha_test_ref_;
        state.discard_zero_alpha = true;
    }

    dragon::gpu3d::Texture2D tex{};
    const dragon::gpu3d::Texture2D* tex_ptr = nullptr;
    if (texture_enable_ && tex_addr_ != 0U) {
        decode_texture(bus, tex);
        tex_ptr = &tex;
        state.textured = true;
        state.modulate = (tex_func_ != 1U);  // 1 = GU_TFX_DECAL / REPLACE
    }

    auto submit_tri = [&](const dragon::gpu3d::Vertex3D& a, const dragon::gpu3d::Vertex3D& b,
                          const dragon::gpu3d::Vertex3D& c) {
        gpu3d_.draw_triangle(a, b, c, state, tex_ptr);
        ++triangles_submitted_;
        has_ge_drawn_ = true;
    };

    switch (prim_type) {
        case 3:  // GU_TRIANGLES
            for (size_t i = 0; i + 2U < verts.size(); i += 3U) {
                submit_tri(verts[i], verts[i + 1U], verts[i + 2U]);
            }
            break;
        case 4:  // GU_TRIANGLE_STRIP
            for (size_t i = 0; i + 2U < verts.size(); ++i) {
                if ((i & 1U) == 0U)
                    submit_tri(verts[i], verts[i + 1U], verts[i + 2U]);
                else
                    submit_tri(verts[i + 1U], verts[i], verts[i + 2U]);
            }
            break;
        case 5:  // GU_TRIANGLE_FAN
            for (size_t i = 1; i + 1U < verts.size(); ++i) {
                submit_tri(verts[0], verts[i], verts[i + 1U]);
            }
            break;
        case 6:  // GU_SPRITES (axis-aligned rectangles defined by pairs of diagonal corners)
            // PSP GE uses the second vertex's color and Z for the entire sprite.
            for (size_t i = 0; i + 1U < verts.size(); i += 2U) {
                const auto& a = verts[i];
                const auto& b = verts[i + 1U];
                dragon::gpu3d::Vertex3D tl = a;
                tl.r = b.r;
                tl.g = b.g;
                tl.b = b.b;
                tl.a = b.a;
                tl.z = b.z;
                dragon::gpu3d::Vertex3D tr = b;
                tr.y = a.y;
                tr.v = a.v;
                dragon::gpu3d::Vertex3D bl = tl;
                bl.y = b.y;
                bl.v = b.v;
                submit_tri(tl, tr, b);
                submit_tri(tl, b, bl);
            }
            break;
        default:
            break;
    }
}

void PspGe::copy_gpu3d_to_vram(PspBus& bus) const {
    const uint32_t* src = gpu3d_.color_buffer();
    if (!src || fb_width_ == 0U)
        return;
    const uint32_t stride = fb_width_;
    for (uint32_t y = 0; y < kScreenHeight; ++y) {
        const uint32_t* row = src + static_cast<size_t>(y) * kScreenWidth;
        for (uint32_t x = 0; x < kScreenWidth; ++x) {
            const uint32_t abgr = row[x];
            if (fb_pixel_format_ == 3U) {
                bus.write32(fb_ptr_ + (y * stride + x) * 4U, abgr);
            } else if (fb_pixel_format_ == 0U) {
                bus.write16(fb_ptr_ + (y * stride + x) * 2U, conv_abgr_to_565(abgr));
            } else if (fb_pixel_format_ == 1U) {
                bus.write16(fb_ptr_ + (y * stride + x) * 2U, conv_abgr_to_5551(abgr));
            } else {
                bus.write16(fb_ptr_ + (y * stride + x) * 2U, conv_abgr_to_4444(abgr));
            }
        }
    }
}

void PspGe::execute_block_transfer(PspBus& bus, uint32_t arg) {
    if (std::getenv("DRAGON_PSP_GE_TRACE")) {
        std::fprintf(stderr, "BLT src=%08X dst=%08X srcw=%u dstw=%u size=%08X\n", xfer_src_,
                     xfer_dst_, xfer_src_w_, xfer_dst_w_, xfer_size_);
    }
    const uint32_t bpp = ((arg & 1U) != 0U) ? 4U : 2U;
    const uint32_t sx = xfer_src_pos_ & 0x3FFU;
    const uint32_t sy = (xfer_src_pos_ >> 10U) & 0x3FFU;
    const uint32_t dx = xfer_dst_pos_ & 0x3FFU;
    const uint32_t dy = (xfer_dst_pos_ >> 10U) & 0x3FFU;
    const uint32_t w = (xfer_size_ & 0x3FFU) + 1U;
    const uint32_t h = ((xfer_size_ >> 10U) & 0x3FFU) + 1U;

    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t s_addr = xfer_src_ + ((sy + y) * xfer_src_w_ + (sx + x)) * bpp;
            const uint32_t d_addr = xfer_dst_ + ((dy + y) * xfer_dst_w_ + (dx + x)) * bpp;
            if (bpp == 4U)
                bus.write32(d_addr, bus.read32(s_addr));
            else
                bus.write16(d_addr, bus.read16(s_addr));
        }
    }
}

void PspGe::present_frame(const PspBus& bus, uint32_t* out_abgr480x272) const {
    if (!out_abgr480x272)
        return;
    const uint32_t stride = (display_buf_width_ != 0U) ? display_buf_width_ : 512U;
    for (uint32_t y = 0; y < kScreenHeight; ++y) {
        uint32_t* dst = out_abgr480x272 + static_cast<size_t>(y) * kScreenWidth;
        for (uint32_t x = 0; x < kScreenWidth; ++x) {
            uint32_t abgr = 0xFF000000U;
            if (display_pixel_format_ == 3U) {
                abgr = bus.read32(display_top_addr_ + (y * stride + x) * 4U) | 0xFF000000U;
            } else if (display_pixel_format_ == 0U) {
                abgr = conv_565_to_abgr(bus.read16(display_top_addr_ + (y * stride + x) * 2U));
            } else if (display_pixel_format_ == 1U) {
                abgr = conv_5551_to_abgr(bus.read16(display_top_addr_ + (y * stride + x) * 2U)) |
                       0xFF000000U;
            } else {
                abgr = conv_4444_to_abgr(bus.read16(display_top_addr_ + (y * stride + x) * 2U)) |
                       0xFF000000U;
            }
            dst[x] = abgr;
        }
    }
}

void PspGe::save_state(dragon::StateWriter& w) const {
    w.write_u32(display_top_addr_);
    w.write_u32(display_buf_width_);
    w.write_u32(display_pixel_format_);

    w.write_u32(base_addr_);
    w.write_u32(offset_addr_);
    w.write_u32(vaddr_);
    w.write_u32(iaddr_);
    w.write_u32(vtype_);
    w.write_u32(fb_ptr_);
    w.write_u32(fb_width_);
    w.write_u32(fb_pixel_format_);
    w.write_u32(zbuf_ptr_);
    w.write_u32(zbuf_width_);

    w.write_bool(clear_mode_);
    w.write_u8(clear_flags_);
    w.write_bool(cull_enable_);
    w.write_u32(cull_dir_);
    w.write_bool(texture_enable_);
    w.write_bool(alpha_blend_enable_);
    w.write_bool(alpha_test_enable_);
    w.write_u8(alpha_test_ref_);
    w.write_bool(depth_test_enable_);
    w.write_u32(depth_func_);
    w.write_bool(depth_write_disable_);
    w.write_u32(blend_mode_);
    w.write_u32(tex_func_);

    w.write_blob(world_mtx_.data(), static_cast<uint32_t>(world_mtx_.size() * sizeof(float)));
    w.write_blob(view_mtx_.data(), static_cast<uint32_t>(view_mtx_.size() * sizeof(float)));
    w.write_blob(proj_mtx_.data(), static_cast<uint32_t>(proj_mtx_.size() * sizeof(float)));
    w.write_u32(world_idx_);
    w.write_u32(view_idx_);
    w.write_u32(proj_idx_);

    w.write_f32(vp_xscale_);
    w.write_f32(vp_yscale_);
    w.write_f32(vp_zscale_);
    w.write_f32(vp_xcenter_);
    w.write_f32(vp_ycenter_);
    w.write_f32(vp_zcenter_);
    w.write_f32(offset_x_);
    w.write_f32(offset_y_);
    w.write_f32(tex_scale_u_);
    w.write_f32(tex_scale_v_);
    w.write_f32(tex_offset_u_);
    w.write_f32(tex_offset_v_);

    w.write_u32(tex_addr_);
    w.write_u32(tex_buf_width_);
    w.write_u32(tex_width_);
    w.write_u32(tex_height_);
    w.write_u32(tex_format_);
    w.write_bool(tex_swizzled_);
    w.write_bool(tex_clamp_u_);
    w.write_bool(tex_clamp_v_);
    w.write_u32(clut_addr_);
    w.write_u32(clut_format_);
    w.write_blob(clut_rgba_.data(), static_cast<uint32_t>(clut_rgba_.size() * sizeof(uint32_t)));

    w.write_u32(xfer_src_);
    w.write_u32(xfer_src_w_);
    w.write_u32(xfer_dst_);
    w.write_u32(xfer_dst_w_);
    w.write_u32(xfer_src_pos_);
    w.write_u32(xfer_dst_pos_);
    w.write_u32(xfer_size_);

    w.write_u32(static_cast<uint32_t>(lists_.size()));
    for (const auto& list : lists_) {
        w.write_bool(list.active);
        w.write_bool(list.finished);
        w.write_u32(list.pc);
        w.write_u32(list.stall_addr);
        w.write_blob(list.call_stack.data(),
                      static_cast<uint32_t>(list.call_stack.size() * sizeof(uint32_t)));
        w.write_u8(list.call_depth);
    }
    w.write_i32(next_list_id_);
    w.write_u32(commands_executed_);
    w.write_u32(triangles_submitted_);
    w.write_bool(has_ge_drawn_);
}

void PspGe::save_extended_state(dragon::StateWriter& w) const {
    w.write_u32(blend_fix_src_);
    w.write_u32(blend_fix_dst_);
    w.write_u32(scissor_tl_);
    w.write_u32(scissor_br_);
}

bool PspGe::load_extended_state(dragon::StateReader& r) {
    uint32_t fix_src = 0, fix_dst = 0, tl = 0, br = 0;
    if (!r.read_u32(fix_src) || !r.read_u32(fix_dst) || !r.read_u32(tl) || !r.read_u32(br))
        return false;
    blend_fix_src_ = fix_src;
    blend_fix_dst_ = fix_dst;
    scissor_tl_ = tl;
    scissor_br_ = br;
    return true;
}

bool PspGe::load_state(dragon::StateReader& r) {
    uint32_t display_top_addr = 0, display_buf_width = 0, display_pixel_format = 0;
    if (!r.read_u32(display_top_addr) || !r.read_u32(display_buf_width) ||
        !r.read_u32(display_pixel_format))
        return false;

    uint32_t base_addr = 0, offset_addr = 0, vaddr = 0, iaddr = 0, vtype = 0, fb_ptr = 0,
             fb_width = 0, fb_pixel_format = 0, zbuf_ptr = 0, zbuf_width = 0;
    if (!r.read_u32(base_addr) || !r.read_u32(offset_addr) || !r.read_u32(vaddr) ||
        !r.read_u32(iaddr) || !r.read_u32(vtype) || !r.read_u32(fb_ptr) || !r.read_u32(fb_width) ||
        !r.read_u32(fb_pixel_format) || !r.read_u32(zbuf_ptr) || !r.read_u32(zbuf_width))
        return false;

    bool clear_mode = false, cull_enable = false, texture_enable = false,
         alpha_blend_enable = false, alpha_test_enable = false, depth_test_enable = false,
         depth_write_disable = false;
    uint8_t clear_flags = 0, alpha_test_ref = 0;
    uint32_t cull_dir = 0, depth_func = 0, blend_mode = 0, tex_func = 0;
    if (!r.read_bool(clear_mode) || !r.read_u8(clear_flags) || !r.read_bool(cull_enable) ||
        !r.read_u32(cull_dir) || !r.read_bool(texture_enable) ||
        !r.read_bool(alpha_blend_enable) || !r.read_bool(alpha_test_enable) ||
        !r.read_u8(alpha_test_ref) || !r.read_bool(depth_test_enable) || !r.read_u32(depth_func) ||
        !r.read_bool(depth_write_disable) || !r.read_u32(blend_mode) || !r.read_u32(tex_func))
        return false;

    std::vector<uint8_t> world_blob, view_blob, proj_blob, clut_blob;
    if (!r.read_blob(world_blob) || world_blob.size() != sizeof(float) * 16 ||
        !r.read_blob(view_blob) || view_blob.size() != sizeof(float) * 16 ||
        !r.read_blob(proj_blob) || proj_blob.size() != sizeof(float) * 16)
        return false;
    uint32_t world_idx = 0, view_idx = 0, proj_idx = 0;
    if (!r.read_u32(world_idx) || !r.read_u32(view_idx) || !r.read_u32(proj_idx))
        return false;

    float vp_xscale = 0, vp_yscale = 0, vp_zscale = 0, vp_xcenter = 0, vp_ycenter = 0,
          vp_zcenter = 0, offset_x = 0, offset_y = 0, tex_scale_u = 0, tex_scale_v = 0,
          tex_offset_u = 0, tex_offset_v = 0;
    if (!r.read_f32(vp_xscale) || !r.read_f32(vp_yscale) || !r.read_f32(vp_zscale) ||
        !r.read_f32(vp_xcenter) || !r.read_f32(vp_ycenter) || !r.read_f32(vp_zcenter) ||
        !r.read_f32(offset_x) || !r.read_f32(offset_y) || !r.read_f32(tex_scale_u) ||
        !r.read_f32(tex_scale_v) || !r.read_f32(tex_offset_u) || !r.read_f32(tex_offset_v))
        return false;

    uint32_t tex_addr = 0, tex_buf_width = 0, tex_width = 0, tex_height = 0, tex_format = 0,
             clut_addr = 0, clut_format = 0;
    bool tex_swizzled = false, tex_clamp_u = false, tex_clamp_v = false;
    if (!r.read_u32(tex_addr) || !r.read_u32(tex_buf_width) || !r.read_u32(tex_width) ||
        !r.read_u32(tex_height) || !r.read_u32(tex_format) || !r.read_bool(tex_swizzled) ||
        !r.read_bool(tex_clamp_u) || !r.read_bool(tex_clamp_v) || !r.read_u32(clut_addr) ||
        !r.read_u32(clut_format) || !r.read_blob(clut_blob) || clut_blob.size() != sizeof(uint32_t) * 256)
        return false;

    uint32_t xfer_src = 0, xfer_src_w = 0, xfer_dst = 0, xfer_dst_w = 0, xfer_src_pos = 0,
             xfer_dst_pos = 0, xfer_size = 0;
    if (!r.read_u32(xfer_src) || !r.read_u32(xfer_src_w) || !r.read_u32(xfer_dst) ||
        !r.read_u32(xfer_dst_w) || !r.read_u32(xfer_src_pos) || !r.read_u32(xfer_dst_pos) ||
        !r.read_u32(xfer_size))
        return false;

    uint32_t list_count = 0;
    if (!r.read_u32(list_count) || list_count != 16U)
        return false;
    std::array<GeListState, 16> lists{};
    for (auto& list : lists) {
        std::vector<uint8_t> stack_blob;
        if (!r.read_bool(list.active) || !r.read_bool(list.finished) || !r.read_u32(list.pc) ||
            !r.read_u32(list.stall_addr) || !r.read_blob(stack_blob) ||
            stack_blob.size() != sizeof(uint32_t) * 8)
            return false;
        std::memcpy(list.call_stack.data(), stack_blob.data(), stack_blob.size());
        if (!r.read_u8(list.call_depth))
            return false;
    }

    int32_t next_list_id = 1;
    uint32_t commands_executed = 0, triangles_submitted = 0;
    bool has_ge_drawn = false;
    if (!r.read_i32(next_list_id) || !r.read_u32(commands_executed) ||
        !r.read_u32(triangles_submitted) || !r.read_bool(has_ge_drawn))
        return false;

    // Everything decoded successfully: commit to live state.
    display_top_addr_ = display_top_addr;
    display_buf_width_ = display_buf_width;
    display_pixel_format_ = display_pixel_format;
    base_addr_ = base_addr;
    offset_addr_ = offset_addr;
    vaddr_ = vaddr;
    iaddr_ = iaddr;
    vtype_ = vtype;
    fb_ptr_ = fb_ptr;
    fb_width_ = fb_width;
    fb_pixel_format_ = fb_pixel_format;
    zbuf_ptr_ = zbuf_ptr;
    zbuf_width_ = zbuf_width;
    clear_mode_ = clear_mode;
    clear_flags_ = clear_flags;
    cull_enable_ = cull_enable;
    cull_dir_ = cull_dir;
    texture_enable_ = texture_enable;
    alpha_blend_enable_ = alpha_blend_enable;
    alpha_test_enable_ = alpha_test_enable;
    alpha_test_ref_ = alpha_test_ref;
    depth_test_enable_ = depth_test_enable;
    depth_func_ = depth_func;
    depth_write_disable_ = depth_write_disable;
    blend_mode_ = blend_mode;
    tex_func_ = tex_func;
    std::memcpy(world_mtx_.data(), world_blob.data(), world_blob.size());
    std::memcpy(view_mtx_.data(), view_blob.data(), view_blob.size());
    std::memcpy(proj_mtx_.data(), proj_blob.data(), proj_blob.size());
    world_idx_ = world_idx;
    view_idx_ = view_idx;
    proj_idx_ = proj_idx;
    vp_xscale_ = vp_xscale;
    vp_yscale_ = vp_yscale;
    vp_zscale_ = vp_zscale;
    vp_xcenter_ = vp_xcenter;
    vp_ycenter_ = vp_ycenter;
    vp_zcenter_ = vp_zcenter;
    offset_x_ = offset_x;
    offset_y_ = offset_y;
    tex_scale_u_ = tex_scale_u;
    tex_scale_v_ = tex_scale_v;
    tex_offset_u_ = tex_offset_u;
    tex_offset_v_ = tex_offset_v;
    tex_addr_ = tex_addr;
    tex_buf_width_ = tex_buf_width;
    tex_width_ = tex_width;
    tex_height_ = tex_height;
    tex_format_ = tex_format;
    tex_swizzled_ = tex_swizzled;
    tex_clamp_u_ = tex_clamp_u;
    tex_clamp_v_ = tex_clamp_v;
    clut_addr_ = clut_addr;
    // Older states stored only the format bits; restore the default index mask.
    clut_format_ = (clut_format <= 3U) ? (clut_format | 0xFF00U) : clut_format;
    ++tex_generation_;
    ++palette_generation_;
    std::memcpy(clut_rgba_.data(), clut_blob.data(), clut_blob.size());
    xfer_src_ = xfer_src;
    xfer_src_w_ = xfer_src_w;
    xfer_dst_ = xfer_dst;
    xfer_dst_w_ = xfer_dst_w;
    xfer_src_pos_ = xfer_src_pos;
    xfer_dst_pos_ = xfer_dst_pos;
    xfer_size_ = xfer_size;
    lists_ = lists;
    next_list_id_ = next_list_id;
    commands_executed_ = commands_executed;
    triangles_submitted_ = triangles_submitted;
    has_ge_drawn_ = has_ge_drawn;
    return true;
}

}  // namespace dragon::psp
