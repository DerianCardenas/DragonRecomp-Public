#include "dragon/gpu3d.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace dragon::gpu3d {

namespace {

// 28.4 sub-pixel precision for edge functions.
constexpr int32_t kSubShift = 4;
constexpr int32_t kSubOne = 1 << kSubShift;
// Triangles reaching further than this many viewport widths from the centre are
// clipped, so fixed-point coordinates cannot overflow.
constexpr float kGuardBand = 256.0f;
constexpr int64_t kMaxFixed = int64_t{1} << 26;
// A triangle gains at most one vertex per clip plane (w, near, 4 x guard band).
constexpr int kMaxClipVerts = 12;

// NaN maps to 0, so converting the result to an integer is always defined.
inline float clamp01(float x) noexcept {
    return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f;
}

inline uint32_t to_unorm8(float x) noexcept {
    return static_cast<uint32_t>(clamp01(x) * 255.0f + 0.5f);
}

// std::floor without the libm call; the caller keeps x within int32 range.
inline int32_t floor_to_int(float x) noexcept {
    const int32_t i = static_cast<int32_t>(x);
    return i - (x < static_cast<float>(i) ? 1 : 0);
}

// Rounded a*b/255.
inline uint32_t mul_unorm8(uint32_t a, uint32_t b) noexcept {
    return (a * b + 127U) / 255U;
}

inline uint32_t blend_unorm8(uint32_t src, uint32_t dst, uint32_t alpha) noexcept {
    return (src * alpha + dst * (255U - alpha) + 127U) / 255U;
}

inline uint32_t factor_weight(BlendFactor factor, uint32_t src, uint32_t dst, uint32_t src_a,
                              uint32_t dst_a, uint32_t constant) noexcept {
    switch (factor) {
        case BlendFactor::SrcColor:
            return src;
        case BlendFactor::InvSrcColor:
            return 255U - src;
        case BlendFactor::DstColor:
            return dst;
        case BlendFactor::InvDstColor:
            return 255U - dst;
        case BlendFactor::SrcAlpha:
            return src_a;
        case BlendFactor::InvSrcAlpha:
            return 255U - src_a;
        case BlendFactor::DstAlpha:
            return dst_a;
        case BlendFactor::InvDstAlpha:
            return 255U - dst_a;
        case BlendFactor::DoubleSrcAlpha:
            return std::min(255U, src_a * 2U);
        case BlendFactor::InvDoubleSrcAlpha:
            return 255U - std::min(255U, src_a * 2U);
        case BlendFactor::DoubleDstAlpha:
            return std::min(255U, dst_a * 2U);
        case BlendFactor::InvDoubleDstAlpha:
            return 255U - std::min(255U, dst_a * 2U);
        case BlendFactor::Constant:
            return constant;
    }
    return 255U;
}

// One color channel of BlendMode::Factors; `shift` selects the channel.
inline uint32_t blend_channel(const DrawState& state, uint32_t src, uint32_t dst_abgr,
                              uint32_t src_a, uint32_t shift) noexcept {
    const uint32_t dst = (dst_abgr >> shift) & 0xFFU;
    switch (state.equation) {
        case BlendEquation::Min:
            return std::min(src, dst);
        case BlendEquation::Max:
            return std::max(src, dst);
        case BlendEquation::AbsDiff:
            return src > dst ? src - dst : dst - src;
        default:
            break;
    }
    const uint32_t dst_a = dst_abgr >> 24U;
    const uint32_t s = mul_unorm8(src, factor_weight(state.src_factor, src, dst, src_a, dst_a,
                                                     (state.src_constant >> shift) & 0xFFU));
    const uint32_t d = mul_unorm8(dst, factor_weight(state.dst_factor, src, dst, src_a, dst_a,
                                                     (state.dst_constant >> shift) & 0xFFU));
    if (state.equation == BlendEquation::Subtract) {
        return s > d ? s - d : 0U;
    }
    if (state.equation == BlendEquation::ReverseSubtract) {
        return d > s ? d - s : 0U;
    }
    return std::min(255U, s + d);
}

inline int64_t to_fixed(float screen) noexcept {
    const float scaled = screen * static_cast<float>(kSubOne);
    if (!(scaled > static_cast<float>(-kMaxFixed))) {
        return -kMaxFixed;
    }
    if (!(scaled < static_cast<float>(kMaxFixed))) {
        return kMaxFixed;
    }
    return std::llround(scaled);
}

inline uint32_t pack_rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a) noexcept {
    return r | (g << 8U) | (b << 16U) | (a << 24U);
}

inline Vertex3D lerp_vertex(const Vertex3D& a, const Vertex3D& b, float t) noexcept {
    Vertex3D o{};
    o.x = a.x + (b.x - a.x) * t;
    o.y = a.y + (b.y - a.y) * t;
    o.z = a.z + (b.z - a.z) * t;
    o.w = a.w + (b.w - a.w) * t;
    o.u = a.u + (b.u - a.u) * t;
    o.v = a.v + (b.v - a.v) * t;
    o.r = a.r + (b.r - a.r) * t;
    o.g = a.g + (b.g - a.g) * t;
    o.b = a.b + (b.b - a.b) * t;
    o.a = a.a + (b.a - a.a) * t;
    return o;
}

// Sutherland-Hodgman step: keeps the part of `src` where `distance(v) >= 0`.
template <typename Distance>
int clip_polygon(const Vertex3D* src, int count, Vertex3D* dst, Distance distance) noexcept {
    int out = 0;
    for (int i = 0; i < count; ++i) {
        const Vertex3D& a = src[i];
        const Vertex3D& b = src[(i + 1) % count];
        const float da = distance(a);
        const float db = distance(b);
        const bool ina = da >= 0.0f;
        const bool inb = db >= 0.0f;
        if (ina) {
            dst[out++] = a;
        }
        if (ina != inb) {
            const float t = da / (da - db);
            dst[out++] = lerp_vertex(a, b, t);
        }
    }
    return out;
}

inline bool finite_position(const Vertex3D& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}

inline bool inside_guard_band(const Vertex3D& v) noexcept {
    return std::fabs(v.x) <= kGuardBand * v.w && std::fabs(v.y) <= kGuardBand * v.w;
}

inline int32_t wrap_coord(int32_t coord, int32_t size, bool repeat, bool flip) noexcept {
    if (size <= 0)
        return 0;
    if (!repeat) {
        return std::clamp(coord, 0, size - 1);
    }
    const int32_t period = flip ? size * 2 : size;
    int32_t m = 0;
    if ((period & (period - 1)) == 0) {
        m = coord & (period - 1);  // also correct for negative coordinates
    } else {
        m = coord % period;
        if (m < 0)
            m += period;
    }
    return (m < size) ? m : (period - 1 - m);
}

inline bool pass_depth(DepthFunc fn, float z, float old_z) noexcept {
    switch (fn) {
        case DepthFunc::Never:
            return false;
        case DepthFunc::Less:
            return z < old_z;
        case DepthFunc::LessEqual:
            return z <= old_z;
        case DepthFunc::Equal:
            return std::fabs(z - old_z) <= 1e-5f;
        case DepthFunc::NotEqual:
            return std::fabs(z - old_z) > 1e-5f;
        case DepthFunc::Greater:
            return z > old_z;
        case DepthFunc::GreaterEqual:
            return z >= old_z;
        case DepthFunc::Always:
            return true;
    }
    return z < old_z;
}

}  // namespace

SoftGpu3d::SoftGpu3d(uint32_t width, uint32_t height) {
    resize(width, height);
}

void SoftGpu3d::resize(uint32_t width, uint32_t height) {
    width_ = std::max(1U, width);
    height_ = std::max(1U, height);
    viewport_ = Viewport{0, 0, static_cast<int32_t>(width_), static_cast<int32_t>(height_)};
    reset_scissor();
    color_.assign(static_cast<size_t>(width_) * height_, 0x00000000U);
    depth_.assign(static_cast<size_t>(width_) * height_, 1.0f);
}

void SoftGpu3d::reset_scissor() noexcept {
    scissor_ = Viewport{0, 0, static_cast<int32_t>(width_), static_cast<int32_t>(height_)};
}

void SoftGpu3d::clear(uint32_t clear_rgba, float clear_depth) noexcept {
    std::fill(color_.begin(), color_.end(), clear_rgba);
    std::fill(depth_.begin(), depth_.end(), clear_depth);
}

template <typename T>
void SoftGpu3d::fill_scissor(std::vector<T>& buffer, T value) noexcept {
    const int64_t x0 = std::max<int64_t>(0, scissor_.x);
    const int64_t y0 = std::max<int64_t>(0, scissor_.y);
    const int64_t x1 = std::min<int64_t>(width_, int64_t{scissor_.x} + scissor_.width);
    const int64_t y1 = std::min<int64_t>(height_, int64_t{scissor_.y} + scissor_.height);
    if (x0 >= x1) {
        return;
    }
    for (int64_t y = y0; y < y1; ++y) {
        std::fill_n(buffer.begin() + static_cast<ptrdiff_t>(y * width_ + x0), x1 - x0, value);
    }
}

void SoftGpu3d::clear_color(uint32_t clear_rgba) noexcept {
    fill_scissor(color_, clear_rgba);
}

void SoftGpu3d::clear_depth(float clear_depth) noexcept {
    fill_scissor(depth_, clear_depth);
}

uint32_t SoftGpu3d::sample_texture(const Texture2D& tex, float u, float v) noexcept {
    if (!tex.rgba || tex.width == 0U || tex.height == 0U) {
        return 0xFFFFFFFFU;
    }
    float fu = u * static_cast<float>(tex.width);
    float fv = v * static_cast<float>(tex.height);
    constexpr float kMaxTexel = 1e9f;
    if (!(fu > -kMaxTexel && fu < kMaxTexel))
        fu = 0.0f;
    if (!(fv > -kMaxTexel && fv < kMaxTexel))
        fv = 0.0f;
    const int32_t iu = floor_to_int(fu);
    const int32_t iv = floor_to_int(fv);
    const int32_t tx = wrap_coord(iu, static_cast<int32_t>(tex.width), tex.repeat_u, tex.flip_u);
    const int32_t ty = wrap_coord(iv, static_cast<int32_t>(tex.height), tex.repeat_v, tex.flip_v);
    return tex.rgba[static_cast<size_t>(ty) * tex.width + static_cast<size_t>(tx)];
}

void SoftGpu3d::draw_triangle(const Vertex3D& v0, const Vertex3D& v1, const Vertex3D& v2,
                              const DrawState& state, const Texture2D* tex) noexcept {
    if (!finite_position(v0) || !finite_position(v1) || !finite_position(v2)) {
        return;
    }
    constexpr float kNearEps = 1e-4f;
    const Vertex3D input[3] = {v0, v1, v2};
    Vertex3D first[kMaxClipVerts];
    Vertex3D second[kMaxClipVerts];

    // w >= epsilon, then the near plane z + w >= 0.
    int count =
        clip_polygon(input, 3, first, [](const Vertex3D& v) noexcept { return v.w - kNearEps; });
    if (count < 3)
        return;
    count =
        clip_polygon(first, count, second, [](const Vertex3D& v) noexcept { return v.z + v.w; });
    if (count < 3)
        return;

    const Vertex3D* poly = second;
    bool needs_guard_clip = false;
    for (int i = 0; i < count; ++i) {
        needs_guard_clip = needs_guard_clip || !inside_guard_band(second[i]);
    }
    if (needs_guard_clip) {
        count = clip_polygon(second, count, first,
                             [](const Vertex3D& v) noexcept { return kGuardBand * v.w - v.x; });
        count = clip_polygon(first, count, second,
                             [](const Vertex3D& v) noexcept { return kGuardBand * v.w + v.x; });
        count = clip_polygon(second, count, first,
                             [](const Vertex3D& v) noexcept { return kGuardBand * v.w - v.y; });
        count = clip_polygon(first, count, second,
                             [](const Vertex3D& v) noexcept { return kGuardBand * v.w + v.y; });
        if (count < 3)
            return;
    }

    // Fan-triangulate clipped polygon
    for (int i = 1; i + 1 < count; ++i) {
        rasterize_clipped(poly[0], poly[i], poly[i + 1], state, tex);
    }
}

void SoftGpu3d::rasterize_clipped(const Vertex3D& v0, const Vertex3D& v1, const Vertex3D& v2,
                                  const DrawState& state, const Texture2D* tex) noexcept {
    const float half_w = static_cast<float>(viewport_.width) * 0.5f;
    const float half_h = static_cast<float>(viewport_.height) * 0.5f;
    const float vp_x = static_cast<float>(viewport_.x);
    const float vp_y = static_cast<float>(viewport_.y);

    struct ScreenVertex {
        int64_t x, y;    // 28.4 fixed point
        float z, inv_w;  // depth and 1/w
        float uw, vw;    // attributes divided by w
        float rw, gw, bw, aw;
    };
    const auto project = [&](const Vertex3D& v) noexcept {
        const float inv_w = 1.0f / v.w;
        return ScreenVertex{to_fixed(vp_x + (v.x * inv_w + 1.0f) * half_w),
                            to_fixed(vp_y + (1.0f - v.y * inv_w) * half_h),
                            (v.z * inv_w + 1.0f) * 0.5f,
                            inv_w,
                            v.u * inv_w,
                            v.v * inv_w,
                            v.r * inv_w,
                            v.g * inv_w,
                            v.b * inv_w,
                            v.a * inv_w};
    };

    ScreenVertex s0 = project(v0);
    ScreenVertex s1 = project(v1);
    ScreenVertex s2 = project(v2);

    // Signed area in screen space (Y-down: CCW in NDC gives area < 0)
    int64_t area = (s1.x - s0.x) * (s2.y - s0.y) - (s2.x - s0.x) * (s1.y - s0.y);
    if (area == 0) {
        return;
    }
    if (state.cull == CullMode::Back && area > 0) {
        return;
    }
    if (state.cull == CullMode::Front && area < 0) {
        return;
    }
    // Normalize winding so edge functions are >= 0 inside
    if (area < 0) {
        std::swap(s1, s2);
        area = -area;
    }

    // Pixel rectangle: framebuffer, viewport and scissor intersected with the bbox.
    int64_t min_x = 0;
    int64_t min_y = 0;
    int64_t max_x = static_cast<int64_t>(width_) - 1;
    int64_t max_y = static_cast<int64_t>(height_) - 1;
    for (const Viewport* rect : {&viewport_, &scissor_}) {
        min_x = std::max<int64_t>(min_x, rect->x);
        min_y = std::max<int64_t>(min_y, rect->y);
        max_x = std::min<int64_t>(max_x, int64_t{rect->x} + rect->width - 1);
        max_y = std::min<int64_t>(max_y, int64_t{rect->y} + rect->height - 1);
    }
    min_x = std::max<int64_t>(min_x, std::min({s0.x, s1.x, s2.x}) >> kSubShift);
    min_y = std::max<int64_t>(min_y, std::min({s0.y, s1.y, s2.y}) >> kSubShift);
    max_x = std::min<int64_t>(max_x, std::max({s0.x, s1.x, s2.x}) >> kSubShift);
    max_y = std::min<int64_t>(max_y, std::max({s0.y, s1.y, s2.y}) >> kSubShift);
    if (min_x > max_x || min_y > max_y) {
        return;
    }

    // Edge function of a -> b, evaluated at the first pixel centre and then stepped.
    // Pixels exactly on an edge belong to the triangle only for top and left edges.
    struct Edge {
        int64_t row, step_x, step_y, bias;
    };
    const int64_t start_x = (min_x << kSubShift) + kSubOne / 2;
    const int64_t start_y = (min_y << kSubShift) + kSubOne / 2;
    const auto make_edge = [&](const ScreenVertex& a, const ScreenVertex& b) noexcept {
        const int64_t dx = b.x - a.x;
        const int64_t dy = b.y - a.y;
        const bool top_left = (dy == 0 && dx > 0) || dy < 0;
        return Edge{dx * (start_y - a.y) - dy * (start_x - a.x), -dy * kSubOne, dx * kSubOne,
                    top_left ? int64_t{0} : int64_t{-1}};
    };
    Edge edge0 = make_edge(s1, s2);
    Edge edge1 = make_edge(s2, s0);
    Edge edge2 = make_edge(s0, s1);

    const float inv_area = 1.0f / static_cast<float>(area);
    const bool textured = state.textured && tex != nullptr && tex->rgba != nullptr;
    const bool skip_zero_alpha = state.discard_zero_alpha || state.blend == BlendMode::AlphaBlend ||
                                 state.blend == BlendMode::Additive;
    // Most triangles are flat shaded; their color needs no per-pixel interpolation.
    const bool flat = v0.r == v1.r && v0.r == v2.r && v0.g == v1.g && v0.g == v2.g &&
                      v0.b == v1.b && v0.b == v2.b && v0.a == v1.a && v0.a == v2.a;
    const uint32_t flat_r = to_unorm8(v0.r);
    const uint32_t flat_g = to_unorm8(v0.g);
    const uint32_t flat_b = to_unorm8(v0.b);
    const uint32_t flat_a = to_unorm8(v0.a);

    for (int64_t py = min_y; py <= max_y; ++py) {
        int64_t e0 = edge0.row;
        int64_t e1 = edge1.row;
        int64_t e2 = edge2.row;
        size_t idx = static_cast<size_t>(py) * width_ + static_cast<size_t>(min_x);

        for (int64_t px = min_x; px <= max_x;
             ++px, ++idx, e0 += edge0.step_x, e1 += edge1.step_x, e2 += edge2.step_x) {
            // Sign bit of the OR is set when any biased edge value is negative.
            if (((e0 + edge0.bias) | (e1 + edge1.bias) | (e2 + edge2.bias)) < 0) {
                continue;
            }

            const float b0 = static_cast<float>(e0) * inv_area;
            const float b1 = static_cast<float>(e1) * inv_area;
            const float b2 = static_cast<float>(e2) * inv_area;

            // w is recovered only for pixels that need it: after the depth test.
            const auto view_w = [&]() noexcept {
                const float interp_w = b0 * s0.inv_w + b1 * s1.inv_w + b2 * s2.inv_w;
                return (interp_w > 0.0f) ? (1.0f / interp_w) : 1e9f;
            };
            float z = 0.0f;
            if (state.w_buffer) {
                z = view_w();
            } else {
                z = b0 * s0.z + b1 * s1.z + b2 * s2.z;
                if (z < -1e-4f || z > 1.0001f) {
                    continue;
                }
            }

            if (!pass_depth(state.depth_func, z, depth_[idx])) {
                continue;
            }

            const float w = state.w_buffer ? z : view_w();
            uint32_t out_r = flat_r;
            uint32_t out_g = flat_g;
            uint32_t out_b = flat_b;
            uint32_t out_a = flat_a;
            if (!flat) {
                out_r = to_unorm8((b0 * s0.rw + b1 * s1.rw + b2 * s2.rw) * w);
                out_g = to_unorm8((b0 * s0.gw + b1 * s1.gw + b2 * s2.gw) * w);
                out_b = to_unorm8((b0 * s0.bw + b1 * s1.bw + b2 * s2.bw) * w);
                out_a = to_unorm8((b0 * s0.aw + b1 * s1.aw + b2 * s2.aw) * w);
            }

            if (textured) {
                const float u = (b0 * s0.uw + b1 * s1.uw + b2 * s2.uw) * w;
                const float v = (b0 * s0.vw + b1 * s1.vw + b2 * s2.vw) * w;
                const uint32_t texel = sample_texture(*tex, u, v);
                if (state.modulate) {
                    out_r = mul_unorm8(out_r, texel & 0xFFU);
                    out_g = mul_unorm8(out_g, (texel >> 8U) & 0xFFU);
                    out_b = mul_unorm8(out_b, (texel >> 16U) & 0xFFU);
                    out_a = mul_unorm8(out_a, texel >> 24U);
                } else {
                    out_r = texel & 0xFFU;
                    out_g = (texel >> 8U) & 0xFFU;
                    out_b = (texel >> 16U) & 0xFFU;
                    out_a = texel >> 24U;
                }
            }

            if (out_a == 0U && skip_zero_alpha) {
                continue;
            }
            if (state.alpha_test_ref > 0U && out_a <= state.alpha_test_ref) {
                continue;
            }

            if (state.blend == BlendMode::AlphaBlend && out_a < 255U) {
                const uint32_t dst = color_[idx];
                out_r = blend_unorm8(out_r, dst & 0xFFU, out_a);
                out_g = blend_unorm8(out_g, (dst >> 8U) & 0xFFU, out_a);
                out_b = blend_unorm8(out_b, (dst >> 16U) & 0xFFU, out_a);
            } else if (state.blend == BlendMode::Additive) {
                const uint32_t dst = color_[idx];
                out_r = std::min<uint32_t>(255U, out_r + (dst & 0xFFU));
                out_g = std::min<uint32_t>(255U, out_g + ((dst >> 8U) & 0xFFU));
                out_b = std::min<uint32_t>(255U, out_b + ((dst >> 16U) & 0xFFU));
            } else if (state.blend == BlendMode::Factors) {
                const uint32_t dst = color_[idx];
                out_r = blend_channel(state, out_r, dst, out_a, 0U);
                out_g = blend_channel(state, out_g, dst, out_a, 8U);
                out_b = blend_channel(state, out_b, dst, out_a, 16U);
            }

            color_[idx] = pack_rgba(out_r, out_g, out_b, out_a);
            if (state.depth_write) {
                depth_[idx] = z;
            }
        }

        edge0.row += edge0.step_y;
        edge1.row += edge1.step_y;
        edge2.row += edge2.step_y;
    }
}

}  // namespace dragon::gpu3d
