#include <cstdio>
#include <cstring>
#include <vector>

#include "psp/runtime.h"

namespace {

using namespace dragon::psp;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

inline uint32_t ge_cmd(uint8_t op, uint32_t arg) {
    return (static_cast<uint32_t>(op) << 24U) | (arg & 0x00FFFFFFU);
}

void write_f32(PspBus& bus, uint32_t addr, float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    bus.write32(addr, u);
}

void test_ge_3d_triangle_and_present() {
    PspRuntime rt;
    PspBus& bus = rt.bus();
    PspGe& ge = rt.ge();

    // Put 3 float vertices (color RGBA8888 + float XYZ) at 0x08900000
    // VTYPE: col_fmt=7 (bits 2..4 = 7 -> 0x1C), pos_fmt=3 (bits 7..8 = 3 -> 0x180), through=1 (bit
    // 23)
    const uint32_t vtype = (7U << 2U) | (3U << 7U) | (1U << 23U);
    const uint32_t vaddr = 0x08900000U;

    auto write_vert = [&](uint32_t idx, uint32_t abgr, float x, float y, float z) {
        const uint32_t base = vaddr + idx * 16U;
        bus.write32(base + 0U, abgr);
        write_f32(bus, base + 4U, x);
        write_f32(bus, base + 8U, y);
        write_f32(bus, base + 12U, z);
    };

    // Large green triangle covering center of 480x272 screen
    write_vert(0, 0xFF00FF00U, 100.0f, 50.0f, 0.0f);
    write_vert(1, 0xFF00FF00U, 380.0f, 50.0f, 0.0f);
    write_vert(2, 0xFF00FF00U, 240.0f, 220.0f, 0.0f);

    // Build GE display list at 0x08901000
    const uint32_t list_addr = 0x08901000U;
    const std::vector<uint32_t> dl = {
        ge_cmd(0x10, (vaddr >> 8U) & 0x000F0000U),  // BASE = 0x08000000
        ge_cmd(0x9C, 0x000000U),                    // FRAMEBUF PTR low
        ge_cmd(0x9D, 0x040200U),                    // FRAMEBUF PTR high=0x04, width=512
        ge_cmd(0xD2, 3U),                           // PIXEL FORMAT = RGBA8888
        ge_cmd(0x12, vtype),                        // VERTEXTYPE
        ge_cmd(0x01, vaddr & 0x00FFFFFFU),          // VADDR
        ge_cmd(0x04, (3U << 16U) | 3U),             // PRIM = GU_TRIANGLES, 3 verts
        ge_cmd(0x0F, 0U),                           // FINISH
        ge_cmd(0x0C, 0U),                           // END
    };
    for (size_t i = 0; i < dl.size(); ++i) {
        bus.write32(list_addr + static_cast<uint32_t>(i) * 4U, dl[i]);
    }

    ge.set_display_framebuf(0x04000000U, 512U, 3U);
    const int qid = ge.enqueue_list(bus, list_addr, 0U, -1);
    CHECK(qid > 0);
    CHECK(ge.triangles_submitted() == 1U);

    std::vector<uint32_t> fb(PspGe::kScreenWidth * PspGe::kScreenHeight, 0U);
    ge.present_frame(bus, fb.data());

    // Center pixel (240, 120) must be bright green (ABGR = 0xFF00FF00)
    const uint32_t center = fb[120U * PspGe::kScreenWidth + 240U];
    CHECK((center & 0x00FFFFFFU) == 0x0000FF00U);
    // Corner pixel (10, 10) must remain black
    const uint32_t corner = fb[10U * PspGe::kScreenWidth + 10U];
    CHECK((corner & 0x00FFFFFFU) == 0x00000000U);
}

void test_ge_depth_only_clear_reversed_z_sprite_and_swizzle_stride() {
    PspRuntime rt;
    PspBus& bus = rt.bus();
    PspGe& ge = rt.ge();

    // Build a 32x16 T8 swizzled texture stored with tex_buf_width=32 inside tex_width=64:
    // Row 0..7 = color index 1 (red), Row 8..15 = color index 2 (blue).
    // With PSP 16x8 swizzle and stride=32 (2 blocks per row), block 0..1 are rows 0..7,
    // block 2..3 are rows 8..15. (Using max(stride, tex_width) would wrongly jump to block 4!)
    const uint32_t clut_addr = 0x08910000U;
    bus.write32(clut_addr + 0U, 0x00000000U);
    bus.write32(clut_addr + 4U, 0xFF0000FFU);  // idx 1: red
    bus.write32(clut_addr + 8U, 0xFFFF0000U);  // idx 2: blue

    const uint32_t tex_addr = 0x08911000U;
    for (uint32_t i = 0; i < 256U; ++i)
        bus.write8(tex_addr + i, 1U);  // blocks 0..1 -> y=0..7
    for (uint32_t i = 256U; i < 512U; ++i)
        bus.write8(tex_addr + i, 2U);  // blocks 2..3 -> y=8..15

    // Vertices:
    // 1) Color clear sprite (0..480, 0..272) -> solid green (0xFF00FF00)
    // 2) Depth-only clear sprite (0..480, 0..272, z=0) -> must NOT overwrite green color!
    // 3) Textured GU_SPRITES quad (100,100)-(132,116) with vertex 0 color=0 and vertex 1 color=white,
    //    z=32768 tested with GU_GEQUAL (7) against z=0.
    const uint32_t clr_vtype = (7U << 2U) | (3U << 7U) | (1U << 23U);
    const uint32_t spr_vtype = (2U << 0U) | (7U << 2U) | (3U << 7U) | (1U << 23U);  // u16 UV + rgba8888 + f32 xyz

    const uint32_t v_clr = 0x08912000U;
    auto put_clr = [&](uint32_t idx, uint32_t abgr, float x, float y, float z) {
        const uint32_t p = v_clr + idx * 16U;
        bus.write32(p + 0U, abgr);
        write_f32(bus, p + 4U, x);
        write_f32(bus, p + 8U, y);
        write_f32(bus, p + 12U, z);
    };
    put_clr(0, 0xFF00FF00U, 0.0f, 0.0f, 0.0f);
    put_clr(1, 0xFF00FF00U, 480.0f, 272.0f, 0.0f);
    put_clr(2, 0x00000000U, 0.0f, 0.0f, 0.0f);
    put_clr(3, 0x00000000U, 480.0f, 272.0f, 0.0f);

    const uint32_t v_spr = 0x08912100U;
    // Stride = 20 bytes: u16 u, u16 v, u32 col, f32 x, f32 y, f32 z
    bus.write16(v_spr + 0U, 0U);
    bus.write16(v_spr + 2U, 0U);
    bus.write32(v_spr + 4U, 0x00000000U);  // vertex 0 color ignored by PSP GU_SPRITES
    write_f32(bus, v_spr + 8U, 100.0f);
    write_f32(bus, v_spr + 12U, 100.0f);
    write_f32(bus, v_spr + 16U, 0.0f);

    bus.write16(v_spr + 20U, 32U);
    bus.write16(v_spr + 22U, 16U);
    bus.write32(v_spr + 24U, 0xFFFFFFFFU);  // vertex 1 color used for entire sprite
    write_f32(bus, v_spr + 28U, 132.0f);
    write_f32(bus, v_spr + 32U, 116.0f);
    write_f32(bus, v_spr + 36U, 32768.0f);

    const uint32_t list_addr = 0x08913000U;
    const std::vector<uint32_t> dl = {
        ge_cmd(0x10, 0x080000U),            // BASE = 0x08000000
        ge_cmd(0x9C, 0x000000U),            // FBP = 0x04000000
        ge_cmd(0x9D, 0x040200U),            // FBW = 512
        ge_cmd(0xD2, 3U),                   // RGBA8888
        ge_cmd(0x23, 1U),                   // ZTE = 1 (depth test enabled)
        ge_cmd(0xDE, 7U),                   // ZTEST = GU_GEQUAL (PSP reversed Z)
        // 1) Color clear to green
        ge_cmd(0xD3, 0x000101U),            // CLEARMODE: color bit only
        ge_cmd(0x12, clr_vtype),
        ge_cmd(0x01, v_clr & 0xFFFFFFU),
        ge_cmd(0x04, (6U << 16U) | 2U),
        // 2) Depth-only clear to z=0 (must keep green color!)
        ge_cmd(0xD3, 0x000401U),            // CLEARMODE: depth bit only
        ge_cmd(0x01, (v_clr + 32U) & 0xFFFFFFU),
        ge_cmd(0x04, (6U << 16U) | 2U),
        ge_cmd(0xD3, 0x000000U),            // CLEARMODE off
        // 3) Load CLUT + draw swizzled sprite with tex_buf_width=32 < tex_width=64
        ge_cmd(0xC5, 0x00FF03U),            // CLUTFORMAT = RGBA8888
        ge_cmd(0xB1, 0x080000U),
        ge_cmd(0xB0, clut_addr & 0xFFFFFFU),
        ge_cmd(0xC4, 1U),                   // LOADCLUT 1 block (8 RGBA8888 entries)
        ge_cmd(0x1E, 1U),                   // TEXTURE_2D enable
        ge_cmd(0xC2, 1U),                   // swizzled = 1
        ge_cmd(0xC3, 5U),                   // T8
        ge_cmd(0xA8, 0x080020U),            // TEXBUFWIDTH0 = 32, high=0x08
        ge_cmd(0xA0, tex_addr & 0xFFFFFFU),
        ge_cmd(0xB8, (4U << 8U) | 6U),      // tex_width=64 (1<<6), tex_height=16 (1<<4)
        ge_cmd(0x12, spr_vtype),
        ge_cmd(0x01, v_spr & 0xFFFFFFU),
        ge_cmd(0x04, (6U << 16U) | 2U),     // GU_SPRITES, 2 verts
        ge_cmd(0x0F, 0U),
        ge_cmd(0x0C, 0U),
    };
    for (size_t i = 0; i < dl.size(); ++i)
        bus.write32(list_addr + static_cast<uint32_t>(i) * 4U, dl[i]);

    ge.set_display_framebuf(0x04000000U, 512U, 3U);
    CHECK(ge.enqueue_list(bus, list_addr, 0U, -1) > 0);

    std::vector<uint32_t> fb(PspGe::kScreenWidth * PspGe::kScreenHeight, 0U);
    ge.present_frame(bus, fb.data());

    // Outside sprite must still be green (depth-only clear did not wipe color!)
    CHECK((fb[10U * PspGe::kScreenWidth + 10U] & 0x00FFFFFFU) == 0x0000FF00U);
    // Top half of sprite (y=102, x=110) must be red (idx 1)
    CHECK((fb[102U * PspGe::kScreenWidth + 110U] & 0x00FFFFFFU) == 0x000000FFU);
    // Bottom half of sprite (y=112, x=110) must be blue (idx 2, proves stride=32 not 64!)
    CHECK((fb[112U * PspGe::kScreenWidth + 110U] & 0x00FFFFFFU) == 0x00FF0000U);
}

// A runtime with a display list builder: 3D float vertices (color + xyz) by default.
struct GeHarness {
    static constexpr uint32_t kList = 0x08901000U;
    static constexpr uint32_t kVerts = 0x08900000U;
    static constexpr uint32_t kFb = 0x04000000U;

    PspRuntime rt;
    std::vector<uint32_t> dl{ge_cmd(0x10, 0x080000U), ge_cmd(0x9C, 0U), ge_cmd(0x9D, 0x040200U),
                             ge_cmd(0xD2, 3U)};
    std::vector<uint32_t> fb = std::vector<uint32_t>(PspGe::kScreenWidth * PspGe::kScreenHeight);

    void cmd(uint8_t op, uint32_t arg) { dl.push_back(ge_cmd(op, arg)); }

    // Axis-aligned rectangle as two triangles, in model or (through mode) screen space.
    void rect(float x0, float y0, float x1, float y1, uint32_t abgr, uint32_t through) {
        const uint32_t vtype = (7U << 2U) | (3U << 7U) | (through << 23U);
        const uint32_t base = kVerts + used_vertices_ * 16U;
        const float xs[6] = {x0, x1, x1, x0, x1, x0};
        const float ys[6] = {y0, y0, y1, y0, y1, y1};
        for (uint32_t i = 0; i < 6U; ++i) {
            rt.bus().write32(base + i * 16U, abgr);
            write_f32(rt.bus(), base + i * 16U + 4U, xs[i]);
            write_f32(rt.bus(), base + i * 16U + 8U, ys[i]);
            write_f32(rt.bus(), base + i * 16U + 12U, 0.0f);
        }
        used_vertices_ += 6U;
        cmd(0x12, vtype);
        cmd(0x01, base & 0xFFFFFFU);
        cmd(0x04, (3U << 16U) | 6U);
    }

    int run() {
        std::vector<uint32_t> list = dl;
        list.push_back(ge_cmd(0x0F, 0U));
        list.push_back(ge_cmd(0x0C, 0U));
        for (size_t i = 0; i < list.size(); ++i)
            rt.bus().write32(kList + static_cast<uint32_t>(i) * 4U, list[i]);
        rt.ge().set_display_framebuf(kFb, 512U, 3U);
        const int id = rt.ge().enqueue_list(rt.bus(), kList, 0U, -1);
        rt.ge().present_frame(rt.bus(), fb.data());
        return id;
    }

    uint32_t rgb(uint32_t x, uint32_t y) const {
        return fb[y * PspGe::kScreenWidth + x] & 0x00FFFFFFU;
    }

private:
    uint32_t used_vertices_ = 0;
};

// GE float registers keep the top 24 bits of an IEEE 754 single.
uint32_t ge_f24(float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return u >> 8U;
}

void test_ge_viewport_and_offset_registers() {
    GeHarness h;
    // Identity matrices: model space is NDC. A half-size viewport centred at
    // screen (120, 68) covers x 0..240 and y 0..136.
    h.cmd(0x42, ge_f24(120.0f));
    h.cmd(0x43, ge_f24(-68.0f));
    h.cmd(0x45, ge_f24(2048.0f));
    h.cmd(0x46, ge_f24(2048.0f));
    h.cmd(0x4C, (2048U - 120U) * 16U);
    h.cmd(0x4D, (2048U - 68U) * 16U);
    h.rect(-1.0f, -1.0f, 1.0f, 1.0f, 0xFF0000FFU, 0U);
    h.run();
    CHECK(h.rgb(2, 2) == 0x0000FFU);
    CHECK(h.rgb(237, 133) == 0x0000FFU);
    CHECK(h.rgb(243, 68) == 0U);
    CHECK(h.rgb(120, 139) == 0U);
}

void test_ge_scissor_registers() {
    GeHarness h;
    h.cmd(0xD4, 100U | (50U << 10U));
    h.cmd(0xD5, 199U | (99U << 10U));
    h.rect(0.0f, 0.0f, 480.0f, 272.0f, 0xFF00FF00U, 1U);
    h.run();
    CHECK(h.rgb(100, 50) == 0x00FF00U);
    CHECK(h.rgb(199, 99) == 0x00FF00U);
    CHECK(h.rgb(99, 50) == 0U);
    CHECK(h.rgb(200, 99) == 0U);
    CHECK(h.rgb(150, 100) == 0U);
}

void test_ge_blend_function_and_fixed_colors() {
    GeHarness h;
    h.rect(0.0f, 0.0f, 480.0f, 272.0f, 0xFF404040U, 1U);
    h.cmd(0x21, 1U);
    // FIX + FIX with white constants: additive even though source alpha is 0.
    h.cmd(0xDF, 10U | (10U << 4U));
    h.cmd(0xE0, 0xFFFFFFU);
    h.cmd(0xE1, 0xFFFFFFU);
    h.rect(0.0f, 0.0f, 100.0f, 100.0f, 0x00000020U, 1U);
    // dst - src
    h.cmd(0xDF, 10U | (10U << 4U) | (2U << 8U));
    h.rect(200.0f, 0.0f, 300.0f, 100.0f, 0xFF000010U, 1U);
    h.run();
    CHECK(h.rgb(50, 50) == 0x404060U);
    CHECK(h.rgb(250, 50) == 0x404030U);
    CHECK(h.rgb(150, 50) == 0x404040U);
}

void test_ge_clut_index_and_texture_cache() {
    GeHarness h;
    PspBus& bus = h.rt.bus();
    const uint32_t clut = 0x08910000U;
    const uint32_t tex = 0x08911000U;
    for (uint32_t i = 0; i < 32U; ++i)
        bus.write32(clut + i * 4U, 0xFF000000U | i);
    for (uint32_t i = 0; i < 64U; ++i)
        bus.write8(tex + i, 0x34U);  // T8 index 0x34

    // index = ((0x34 >> 2) & 0x7) | (1 << 4) = 0x15
    h.cmd(0xC5, 3U | (2U << 2U) | (7U << 8U) | (1U << 16U));
    h.cmd(0xB1, 0x080000U);
    h.cmd(0xB0, clut & 0xFFFFFFU);
    h.cmd(0xC4, 4U);  // 32 RGBA8888 entries
    h.cmd(0x1E, 1U);
    h.cmd(0xC3, 5U);
    h.cmd(0xA8, 0x080008U);
    h.cmd(0xA0, tex & 0xFFFFFFU);
    h.cmd(0xB8, (3U << 8U) | 3U);  // 8x8
    h.cmd(0xC9, 1U);               // decal
    h.rect(0.0f, 0.0f, 100.0f, 100.0f, 0xFFFFFFFFU, 1U);
    h.rect(200.0f, 0.0f, 300.0f, 100.0f, 0xFFFFFFFFU, 1U);
    h.cmd(0xC4, 4U);  // reloading the same palette keeps the cache valid
    h.rect(0.0f, 100.0f, 100.0f, 200.0f, 0xFFFFFFFFU, 1U);
    h.run();
    CHECK(h.rgb(50, 50) == 0x000015U);
    CHECK(h.rgb(250, 50) == 0x000015U);
    CHECK(h.rgb(50, 150) == 0x000015U);
    CHECK(h.rt.ge().textures_decoded() == 1U);

    // A new kick decodes again: the CPU may have rewritten the texels.
    for (uint32_t i = 0; i < 64U; ++i)
        bus.write8(tex + i, 0x38U);  // index becomes 0x16
    h.run();
    CHECK(h.rgb(50, 50) == 0x000016U);
    CHECK(h.rt.ge().textures_decoded() == 2U);
}

void test_ge_rejects_unknown_list_ids() {
    GeHarness h;
    const int id = h.run();
    PspGe& ge = h.rt.ge();
    const int invalid = static_cast<int>(0x80000100U);
    CHECK(ge.list_sync(id) == 0);
    CHECK(ge.list_sync(-1) == invalid);
    CHECK(ge.list_sync(id + 1) == invalid);
    CHECK(ge.update_stall_addr(h.rt.bus(), -1, 0U) == invalid);
    CHECK(ge.update_stall_addr(h.rt.bus(), 0, 0U) == invalid);
    CHECK(ge.update_stall_addr(h.rt.bus(), id, 0U) == 0);
}

}  // namespace

int main() {
    test_ge_3d_triangle_and_present();
    test_ge_viewport_and_offset_registers();
    test_ge_scissor_registers();
    test_ge_blend_function_and_fixed_colors();
    test_ge_clut_index_and_texture_cache();
    test_ge_rejects_unknown_list_ids();
    test_ge_depth_only_clear_reversed_z_sprite_and_swizzle_stride();
    if (g_failures == 0) {
        std::printf("psp_ge_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
