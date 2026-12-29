#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <vector>

#include "dragon/gpu3d.h"

using namespace dragon::gpu3d;

namespace {

void test_basic_triangle_and_zbuffer() {
    std::printf("Running test_basic_triangle_and_zbuffer...\n");
    SoftGpu3d gpu(64, 64);
    gpu.clear(0xFF000000U, 1.0f);

    DrawState st{};
    st.depth_func = DepthFunc::Less;
    st.depth_write = true;

    // Far red triangle covering center (z = 0.5)
    Vertex3D r0{-0.8f, -0.8f, 0.5f, 1.0f, 0, 0, 1, 0, 0, 1};
    Vertex3D r1{0.8f, -0.8f, 0.5f, 1.0f, 0, 0, 1, 0, 0, 1};
    Vertex3D r2{0.0f, 0.8f, 0.5f, 1.0f, 0, 0, 1, 0, 0, 1};
    gpu.draw_triangle(r0, r1, r2, st);

    const uint32_t center_px = gpu.color_buffer()[32 * 64 + 32];
    assert((center_px & 0xFFU) == 255U);         // Red
    assert(((center_px >> 8U) & 0xFFU) == 0U);   // Green
    assert(((center_px >> 16U) & 0xFFU) == 0U);  // Blue

    // Near green triangle covering center (z = 0.0 -> closer)
    Vertex3D g0{-0.5f, -0.5f, 0.0f, 1.0f, 0, 0, 0, 1, 0, 1};
    Vertex3D g1{0.5f, -0.5f, 0.0f, 1.0f, 0, 0, 0, 1, 0, 1};
    Vertex3D g2{0.0f, 0.5f, 0.0f, 1.0f, 0, 0, 0, 1, 0, 1};
    gpu.draw_triangle(g0, g1, g2, st);

    const uint32_t center_after = gpu.color_buffer()[32 * 64 + 32];
    assert((center_after & 0xFFU) == 0U);
    assert(((center_after >> 8U) & 0xFFU) == 255U);

    // Behind blue triangle (z = 0.8) must NOT overwrite green
    Vertex3D b0{-0.9f, -0.9f, 0.8f, 1.0f, 0, 0, 0, 0, 1, 1};
    Vertex3D b1{0.9f, -0.9f, 0.8f, 1.0f, 0, 0, 0, 0, 1, 1};
    Vertex3D b2{0.0f, 0.9f, 0.8f, 1.0f, 0, 0, 0, 0, 1, 1};
    gpu.draw_triangle(b0, b1, b2, st);
    assert(((gpu.color_buffer()[32 * 64 + 32] >> 8U) & 0xFFU) == 255U);
    std::printf("  passed!\n");
}

void test_textured_quad_and_alpha_blend() {
    std::printf("Running test_textured_quad_and_alpha_blend...\n");
    SoftGpu3d gpu(32, 32);
    gpu.clear(0xFF000000U, 1.0f);

    // 2x2 checkerboard texture: (0,0)=white, (1,0)=blue, (0,1)=green, (1,1)=red
    const uint32_t texels[4] = {0xFFFFFFFFU, 0xFFFF0000U, 0xFF00FF00U, 0xFF0000FFU};
    Texture2D tex{texels, 2, 2, true, true, false, false};

    DrawState st{};
    st.textured = true;
    st.modulate = true;

    Vertex3D v0{-1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1, 1, 1, 1};
    Vertex3D v1{1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1, 1, 1, 1};
    Vertex3D v2{1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1, 1, 1, 1};
    Vertex3D v3{-1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1, 1, 1, 1};
    gpu.draw_triangle(v0, v1, v2, st, &tex);
    gpu.draw_triangle(v0, v2, v3, st, &tex);

    assert(gpu.color_buffer()[4 * 32 + 4] == 0xFFFFFFFFU);    // top-left: white
    assert(gpu.color_buffer()[4 * 32 + 24] == 0xFFFF0000U);   // top-right: blue
    assert(gpu.color_buffer()[24 * 32 + 4] == 0xFF00FF00U);   // bottom-left: green
    assert(gpu.color_buffer()[24 * 32 + 24] == 0xFF0000FFU);  // bottom-right: red
    std::printf("  passed!\n");
}

void test_reversed_depth_and_selective_clear() {
    std::printf("Running test_reversed_depth_and_selective_clear...\n");
    SoftGpu3d gpu(32, 32);
    gpu.clear_color(0xFF112233U);
    gpu.clear_depth(0.0f);  // Reversed-Z far plane

    // Depth-only clear must preserve color buffer
    assert(gpu.color_buffer()[16 * 32 + 16] == 0xFF112233U);
    assert(gpu.depth_buffer()[16 * 32 + 16] == 0.0f);

    DrawState st{};
    st.depth_func = DepthFunc::GreaterEqual;
    st.depth_write = true;

    // z = 0.0 in NDC maps to 0.5 in depth buffer (>= 0.0 -> passes)
    Vertex3D a{-0.8f, -0.8f, 0.0f, 1.0f, 0, 0, 1, 0, 0, 1};
    Vertex3D b{0.8f, -0.8f, 0.0f, 1.0f, 0, 0, 1, 0, 0, 1};
    Vertex3D c{0.0f, 0.8f, 0.0f, 1.0f, 0, 0, 1, 0, 0, 1};
    gpu.draw_triangle(a, b, c, st);
    assert((gpu.color_buffer()[16 * 32 + 16] & 0x00FFFFFFU) == 0x000000FFU);

    // Further triangle (z = -0.5 -> depth 0.25 < 0.5) must NOT overwrite red
    Vertex3D d{-0.8f, -0.8f, -0.5f, 1.0f, 0, 0, 0, 1, 0, 1};
    Vertex3D e{0.8f, -0.8f, -0.5f, 1.0f, 0, 0, 0, 1, 0, 1};
    Vertex3D f{0.0f, 0.8f, -0.5f, 1.0f, 0, 0, 0, 1, 0, 1};
    gpu.draw_triangle(d, e, f, st);
    assert((gpu.color_buffer()[16 * 32 + 16] & 0x00FFFFFFU) == 0x000000FFU);
    std::printf("  passed!\n");
}

// Quad covering NDC [x0,x1] x [y0,y1] split along the diagonal.
void draw_quad(SoftGpu3d& gpu, float x0, float y0, float x1, float y1, const DrawState& st, float r,
               float g, float b, float a) {
    const Vertex3D tl{x0, y1, 0.0f, 1.0f, 0, 0, r, g, b, a};
    const Vertex3D tr{x1, y1, 0.0f, 1.0f, 0, 0, r, g, b, a};
    const Vertex3D br{x1, y0, 0.0f, 1.0f, 0, 0, r, g, b, a};
    const Vertex3D bl{x0, y0, 0.0f, 1.0f, 0, 0, r, g, b, a};
    gpu.draw_triangle(tl, tr, br, st);
    gpu.draw_triangle(tl, br, bl, st);
}

void test_top_left_rule_draws_shared_edges_once() {
    std::printf("Running test_top_left_rule_draws_shared_edges_once...\n");
    SoftGpu3d gpu(16, 16);
    gpu.clear(0xFF000000U, 1.0f);
    DrawState st{};
    st.depth_func = DepthFunc::Always;
    st.blend = BlendMode::Additive;

    // Two quads that meet at x = 8.5 px, a column of pixel centres, and whose
    // diagonals cross pixel centres too: any double hit would add up to 200.
    const float mid = 8.5f / 8.0f - 1.0f;
    draw_quad(gpu, -1.0f, -1.0f, mid, 1.0f, st, 100.0f / 255.0f, 0, 0, 1);
    draw_quad(gpu, mid, -1.0f, 1.0f, 1.0f, st, 100.0f / 255.0f, 0, 0, 1);
    for (int i = 0; i < 16 * 16; ++i) {
        assert((gpu.color_buffer()[i] & 0xFFU) == 100U);
    }
    std::printf("  passed!\n");
}

void test_viewport_and_scissor_clip_pixels() {
    std::printf("Running test_viewport_and_scissor_clip_pixels...\n");
    SoftGpu3d gpu(32, 32);
    gpu.clear(0xFF000000U, 1.0f);
    DrawState st{};
    st.depth_func = DepthFunc::Always;

    // Geometry twice the size of clip space must stay inside the viewport.
    gpu.set_viewport({8, 8, 16, 16});
    draw_quad(gpu, -2.0f, -2.0f, 2.0f, 2.0f, st, 1, 1, 1, 1);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
            assert((gpu.color_buffer()[y * 32 + x] == 0xFFFFFFFFU) == inside);
        }
    }

    gpu.clear(0xFF000000U, 1.0f);
    gpu.set_scissor({10, 12, 4, 2});
    draw_quad(gpu, -2.0f, -2.0f, 2.0f, 2.0f, st, 1, 1, 1, 1);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const bool inside = x >= 10 && x < 14 && y >= 12 && y < 14;
            assert((gpu.color_buffer()[y * 32 + x] == 0xFFFFFFFFU) == inside);
        }
    }

    // Empty rectangles draw nothing; reset restores the whole framebuffer.
    gpu.clear(0xFF000000U, 1.0f);
    gpu.set_scissor({0, 0, 0, 0});
    draw_quad(gpu, -1.0f, -1.0f, 1.0f, 1.0f, st, 1, 1, 1, 1);
    assert(gpu.color_buffer()[16 * 32 + 16] == 0xFF000000U);
    gpu.reset_scissor();
    gpu.set_viewport({0, 0, 32, 32});
    draw_quad(gpu, -1.0f, -1.0f, 1.0f, 1.0f, st, 1, 1, 1, 1);
    assert(gpu.color_buffer()[0] == 0xFFFFFFFFU);
    assert(gpu.color_buffer()[32 * 32 - 1] == 0xFFFFFFFFU);
    std::printf("  passed!\n");
}

void test_zero_alpha_depends_on_blend_and_state() {
    std::printf("Running test_zero_alpha_depends_on_blend_and_state...\n");
    SoftGpu3d gpu(16, 16);
    DrawState st{};
    st.depth_func = DepthFunc::Always;
    const size_t centre = 8 * 16 + 8;

    // Opaque without the flag writes the color even when alpha is 0.
    gpu.clear(0xFF000000U, 1.0f);
    draw_quad(gpu, -1.0f, -1.0f, 1.0f, 1.0f, st, 1, 0, 0, 0);
    assert(gpu.color_buffer()[centre] == 0x000000FFU);

    gpu.clear(0xFF000000U, 1.0f);
    st.discard_zero_alpha = true;
    draw_quad(gpu, -1.0f, -1.0f, 1.0f, 1.0f, st, 1, 0, 0, 0);
    assert(gpu.color_buffer()[centre] == 0xFF000000U);

    st.discard_zero_alpha = false;
    st.blend = BlendMode::AlphaBlend;
    draw_quad(gpu, -1.0f, -1.0f, 1.0f, 1.0f, st, 1, 0, 0, 0);
    assert(gpu.color_buffer()[centre] == 0xFF000000U);
    std::printf("  passed!\n");
}

void test_blend_factors_and_equations() {
    std::printf("Running test_blend_factors_and_equations...\n");
    SoftGpu3d gpu(8, 8);
    DrawState st{};
    st.depth_func = DepthFunc::Always;
    st.blend = BlendMode::Factors;
    const size_t centre = 4 * 8 + 4;

    const auto draw_over = [&](uint32_t dst, float r, float a) {
        gpu.clear(dst, 1.0f);
        draw_quad(gpu, -1.0f, -1.0f, 1.0f, 1.0f, st, r, 0, 0, a);
        return gpu.color_buffer()[centre] & 0xFFU;
    };
    const float r200 = 200.0f / 255.0f;

    // Constant factors: a full-white pair is additive even when alpha is 0.
    st.src_factor = st.dst_factor = BlendFactor::Constant;
    st.src_constant = st.dst_constant = 0x00FFFFFFU;
    assert(draw_over(0xFF000032U, r200, 0.0f) == 250U);
    st.equation = BlendEquation::Subtract;
    assert(draw_over(0xFF000032U, r200, 1.0f) == 150U);
    st.equation = BlendEquation::ReverseSubtract;
    assert(draw_over(0xFF000032U, r200, 1.0f) == 0U);
    st.equation = BlendEquation::Max;
    assert(draw_over(0xFF000032U, r200, 1.0f) == 200U);
    st.equation = BlendEquation::Min;
    assert(draw_over(0xFF000032U, r200, 1.0f) == 50U);
    st.equation = BlendEquation::AbsDiff;
    assert(draw_over(0xFF000032U, r200, 1.0f) == 150U);

    // Modulate by the destination color: 200 * 128 / 255 = 100.
    st.equation = BlendEquation::Add;
    st.src_factor = BlendFactor::DstColor;
    st.dst_constant = 0;
    assert(draw_over(0xFF000080U, r200, 1.0f) == 100U);
    std::printf("  passed!\n");
}

void test_scissored_clear() {
    std::printf("Running test_scissored_clear...\n");
    SoftGpu3d gpu(16, 16);
    gpu.clear(0xFF000000U, 1.0f);
    gpu.set_scissor({4, 4, 8, 8});
    gpu.clear_color(0xFF00FF00U);
    gpu.clear_depth(0.25f);
    assert(gpu.color_buffer()[0] == 0xFF000000U);
    assert(gpu.color_buffer()[4 * 16 + 4] == 0xFF00FF00U);
    assert(gpu.color_buffer()[12 * 16 + 12] == 0xFF000000U);
    assert(gpu.depth_buffer()[0] == 1.0f);
    assert(gpu.depth_buffer()[11 * 16 + 11] == 0.25f);
    std::printf("  passed!\n");
}

void test_perspective_correct_color() {
    std::printf("Running test_perspective_correct_color...\n");
    SoftGpu3d gpu(64, 64);
    gpu.clear(0xFF000000U, 1.0f);
    DrawState st{};
    st.depth_func = DepthFunc::Always;

    // Left edge black at w = 1, right edge red at w = 3. Halfway across the
    // screen the perspective-correct value is 1/4, not the affine 1/2.
    const Vertex3D tl{-1.0f, 1.0f, 0.0f, 1.0f, 0, 0, 0, 0, 0, 1};
    const Vertex3D bl{-1.0f, -1.0f, 0.0f, 1.0f, 0, 0, 0, 0, 0, 1};
    const Vertex3D tr{3.0f, 3.0f, 0.0f, 3.0f, 0, 0, 1, 0, 0, 1};
    const Vertex3D br{3.0f, -3.0f, 0.0f, 3.0f, 0, 0, 1, 0, 0, 1};
    gpu.draw_triangle(tl, tr, br, st);
    gpu.draw_triangle(tl, br, bl, st);

    const uint32_t red = gpu.color_buffer()[32 * 64 + 32] & 0xFFU;
    assert(red >= 63U && red <= 66U);
    std::printf("  passed!\n");
}

void test_huge_and_invalid_vertices() {
    std::printf("Running test_huge_and_invalid_vertices...\n");
    SoftGpu3d gpu(32, 32);
    gpu.clear(0xFF000000U, 1.0f);
    DrawState st{};
    st.depth_func = DepthFunc::Always;

    // Far outside the guard band the covered area must still be exact.
    draw_quad(gpu, -1e9f, -1e9f, 0.0f, 1e9f, st, 1, 1, 1, 1);
    assert(gpu.color_buffer()[16 * 32 + 15] == 0xFFFFFFFFU);
    assert(gpu.color_buffer()[16 * 32 + 16] == 0xFF000000U);

    gpu.clear(0xFF000000U, 1.0f);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    draw_quad(gpu, -1.0f, -1.0f, nan, 1.0f, st, 1, 1, 1, 1);
    draw_quad(gpu, -inf, -1.0f, 1.0f, 1.0f, st, 1, 1, 1, 1);
    assert(gpu.color_buffer()[16 * 32 + 16] == 0xFF000000U);
    std::printf("  passed!\n");
}

void test_texture_wrap_modes() {
    std::printf("Running test_texture_wrap_modes...\n");
    // 4 texels wide (power of two) and 3 wide (not), sampled from u = -1 to 2.
    const uint32_t texels[4] = {0xFF000001U, 0xFF000002U, 0xFF000003U, 0xFF000004U};
    for (const uint32_t size : {3U, 4U}) {
        for (const bool flip : {false, true}) {
            SoftGpu3d gpu(size * 3U, 1);
            gpu.clear(0xFF000000U, 1.0f);
            const Texture2D tex{texels, size, 1, true, true, flip, false};
            DrawState st{};
            st.depth_func = DepthFunc::Always;
            st.textured = true;
            st.modulate = false;
            const Vertex3D tl{-1.0f, 1.0f, 0.0f, 1.0f, -1.0f, 0.5f, 1, 1, 1, 1};
            const Vertex3D tr{1.0f, 1.0f, 0.0f, 1.0f, 2.0f, 0.5f, 1, 1, 1, 1};
            const Vertex3D br{1.0f, -1.0f, 0.0f, 1.0f, 2.0f, 0.5f, 1, 1, 1, 1};
            const Vertex3D bl{-1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.5f, 1, 1, 1, 1};
            gpu.draw_triangle(tl, tr, br, st, &tex);
            gpu.draw_triangle(tl, br, bl, st, &tex);
            for (uint32_t x = 0; x < size * 3U; ++x) {
                const uint32_t i = x % size;
                const bool mirrored = flip && (x / size) != 1U;
                assert(gpu.color_buffer()[x] == texels[mirrored ? size - 1U - i : i]);
            }
        }
    }
    std::printf("  passed!\n");
}

}  // namespace

int main() {
    test_basic_triangle_and_zbuffer();
    test_textured_quad_and_alpha_blend();
    test_reversed_depth_and_selective_clear();
    test_top_left_rule_draws_shared_edges_once();
    test_viewport_and_scissor_clip_pixels();
    test_zero_alpha_depends_on_blend_and_state();
    test_perspective_correct_color();
    test_blend_factors_and_equations();
    test_scissored_clear();
    test_huge_and_invalid_vertices();
    test_texture_wrap_modes();
    std::printf("All dragon_gpu3d unit tests passed!\n");
    return 0;
}
