#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "psp/loader.h"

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

void w16(std::vector<uint8_t>& d, size_t off, uint16_t v) {
    d[off + 0] = static_cast<uint8_t>(v & 0xFFU);
    d[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
}

void w32(std::vector<uint8_t>& d, size_t off, uint32_t v) {
    d[off + 0] = static_cast<uint8_t>(v & 0xFFU);
    d[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    d[off + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    d[off + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

constexpr uint32_t kPayOff = 0x100U;  // file offset -> vaddr 0
constexpr uint32_t kModInfoVa = 0x200U;
constexpr uint32_t kEntTopVa = 0x240U;
constexpr uint32_t kTableVa = 0x260U;
constexpr uint32_t kShstrVa = 0x280U;
constexpr uint32_t kShOff = 0x400U;

size_t vfile(uint32_t va) { return kPayOff + va; }

std::vector<uint8_t> make_prx(bool with_module_export) {
    std::vector<uint8_t> d(0x500, 0);
    d[0] = 0x7F;
    d[1] = 'E';
    d[2] = 'L';
    d[3] = 'F';
    d[4] = 1;  // ELFCLASS32
    d[5] = 1;  // little endian
    d[6] = 1;  // EV_CURRENT
    w16(d, 16, 0xFFA0U);  // PRX
    w16(d, 18, 8U);       // EM_MIPS
    w32(d, 20, 1U);
    w32(d, 24, 0x120U);  // e_entry
    w32(d, 28, 52U);     // e_phoff
    w32(d, 32, kShOff);  // e_shoff
    w16(d, 40, 52U);
    w16(d, 42, 32U);  // e_phentsize
    w16(d, 44, 1U);   // e_phnum
    w16(d, 46, 40U);  // e_shentsize
    w16(d, 48, 3U);   // e_shnum
    w16(d, 50, 2U);   // e_shstrndx

    // PT_LOAD: vaddr 0 -> base 0x08804000
    w32(d, 52, 1U);
    w32(d, 56, kPayOff);
    w32(d, 60, 0U);
    w32(d, 64, 0U);
    w32(d, 68, 0x300U);
    w32(d, 72, 0x300U);
    w32(d, 76, 5U);

    // SceModuleInfo
    w16(d, vfile(kModInfoVa) + 0x00U, 0x1000U);
    d[vfile(kModInfoVa) + 0x02U] = 1;
    std::memcpy(d.data() + vfile(kModInfoVa) + 0x04U, "TESTMOD", 7);
    w32(d, vfile(kModInfoVa) + 0x20U, 0xC150U);  // gp
    w32(d, vfile(kModInfoVa) + 0x24U, kEntTopVa);
    w32(d, vfile(kModInfoVa) + 0x28U, with_module_export ? kEntTopVa + 16U : kEntTopVa);
    w32(d, vfile(kModInfoVa) + 0x2CU, 0U);
    w32(d, vfile(kModInfoVa) + 0x30U, 0U);

    if (with_module_export) {
        // Module export entry
        w32(d, vfile(kEntTopVa) + 0x00U, 0U);
        w32(d, vfile(kEntTopVa) + 0x04U, 0x80000000U);
        d[vfile(kEntTopVa) + 0x08U] = 4;
        d[vfile(kEntTopVa) + 0x09U] = 0;
        w16(d, vfile(kEntTopVa) + 0x0AU, 1U);
        w32(d, vfile(kEntTopVa) + 0x0CU, kTableVa);
        w32(d, vfile(kTableVa) + 0x00U, 0xD632ACDBU);  // module_start NID
        w32(d, vfile(kTableVa) + 0x04U, 0x120U);       // relative address
    }

    const std::string shstr = std::string("\0.shstrtab\0.rodata.sceModuleInfo\0", 1 + 10 + 22);
    std::memcpy(d.data() + vfile(kShstrVa), shstr.data(), shstr.size());

    // Section 0 (null) is already zeroed.
    // Section 1: .rodata.sceModuleInfo
    w32(d, kShOff + 40U + 0U, 11U);  // name offset
    w32(d, kShOff + 40U + 4U, 1U);   // SHT_PROGBITS
    w32(d, kShOff + 40U + 12U, kModInfoVa);
    w32(d, kShOff + 40U + 16U, vfile(kModInfoVa));
    w32(d, kShOff + 40U + 20U, 52U);
    w32(d, kShOff + 40U + 32U, 4U);
    // Section 2: .shstrtab
    w32(d, kShOff + 80U + 0U, 1U);
    w32(d, kShOff + 80U + 4U, 3U);  // SHT_STRTAB
    w32(d, kShOff + 80U + 12U, kShstrVa);
    w32(d, kShOff + 80U + 16U, vfile(kShstrVa));
    w32(d, kShOff + 80U + 20U, static_cast<uint32_t>(shstr.size()));
    w32(d, kShOff + 80U + 32U, 1U);
    return d;
}

void test_module_export_resolves_start() {
    const auto prx = make_prx(true);
    LoadedPspImage img{};
    std::string err;
    CHECK(load_psp_elf_buffer(prx.data(), prx.size(), img, err));
    CHECK(img.is_prx);
    CHECK(img.module_start == 0x08804120U);
    CHECK(img.entry_point == 0x08804120U);
    CHECK(img.elf_entry_point == 0x08804120U);
    CHECK(img.module_info_addr == 0x08804200U);
    CHECK(img.gp_value == 0xC150U);
}

void test_missing_export_falls_back_to_elf_entry() {
    const auto prx = make_prx(false);
    LoadedPspImage img{};
    std::string err;
    CHECK(load_psp_elf_buffer(prx.data(), prx.size(), img, err));
    CHECK(img.module_start == 0U);
    CHECK(img.entry_point == img.elf_entry_point);
    CHECK(img.entry_point == 0x08804120U);
    CHECK(img.gp_value == 0xC150U);
}

uint32_t read_seg_u32(const LoadedPspImage& img, uint32_t va) {
    for (const auto& s : img.segments) {
        if (va >= s.vaddr && va + 4U <= s.vaddr + s.data.size()) {
            const size_t off = static_cast<size_t>(va - s.vaddr);
            return static_cast<uint32_t>(s.data[off + 0]) |
                   (static_cast<uint32_t>(s.data[off + 1]) << 8U) |
                   (static_cast<uint32_t>(s.data[off + 2]) << 16U) |
                   (static_cast<uint32_t>(s.data[off + 3]) << 24U);
        }
    }
    return 0U;
}

std::vector<uint8_t> make_relocated_prx(bool include_ph_reloc, bool include_sh_reloc) {
    // 2 PT_LOAD segments:
    //   seg 0: vaddr 0x0000 -> 0x08804000, size 0x100
    //   seg 1: vaddr 0x1000 -> 0x08805000, size 0x100
    // Relocations at file offset 0x300 (6 entries = 48 bytes):
    //   [0] r_off=0x00 R_MIPS_HI16 (0->0): lui $a0, 0x000C  (consecutive HI16 #1)
    //   [1] r_off=0x04 R_MIPS_HI16 (0->0): lui $a1, 0x000C  (consecutive HI16 #2)
    //   [2] r_off=0x08 R_MIPS_LO16 (0->0): addiu $a0, $a0, 0xD3BC (-0x2C44)
    //       orig = 0x000BD3BC, + 0x08804000 = 0x088C13BC -> hi=0x088C, lo=0x13BC
    //   [3] r_off=0x0C R_MIPS_26   (0->0): jal 0x0009C688 -> jal 0x088A0688
    //   [4] r_off=0x10 R_MIPS_HI16 (0->1): lui $t0, 0x0001
    //   [5] r_off=0x14 R_MIPS_LO16 (0->1): lw $t0, 0x4000($t0)
    //       orig = 0x00014000, + 0x08805000 = 0x08819000 -> lo=0x9000 (-0x7000), hi=0x0882
    //   [6] r_off=0x18 R_MIPS_32   (0->1): 0x00000020 -> 0x08805020
    //   [7] r_off=0x1C R_MIPS_16   (0->0): ori $v0, $zero, 0x0040 -> 0x4040
    const uint32_t kSeg0Off = 0x100U;
    const uint32_t kSeg1Off = 0x200U;
    const uint32_t kRelOff = 0x300U;
    const uint32_t kRelSize = 8U * 8U;
    const uint32_t kShTableOff = 0x380U;

    std::vector<uint8_t> d(0x480U, 0U);
    d[0] = 0x7F;
    d[1] = 'E';
    d[2] = 'L';
    d[3] = 'F';
    d[4] = 1;
    d[5] = 1;
    d[6] = 1;
    w16(d, 16, 0xFFA0U);  // PRX
    w16(d, 18, 8U);       // EM_MIPS
    w32(d, 20, 1U);
    w32(d, 24, 0U);  // e_entry
    w32(d, 28, 52U);
    w32(d, 32, include_sh_reloc ? kShTableOff : 0U);
    w16(d, 40, 52U);
    w16(d, 42, 32U);
    w16(d, 44, include_ph_reloc ? 3U : 2U);
    w16(d, 46, 40U);
    w16(d, 48, include_sh_reloc ? 2U : 0U);
    w16(d, 50, 0U);

    // Program headers: deliberately put PT_PRXRELOC BEFORE PT_LOAD[1] when enabled
    // to also verify multi-pass segment loading.
    size_t ph = 52U;
    // PT_LOAD[0]
    w32(d, ph + 0U, 1U);
    w32(d, ph + 4U, kSeg0Off);
    w32(d, ph + 8U, 0x0000U);
    w32(d, ph + 16U, 0x100U);
    w32(d, ph + 20U, 0x100U);
    ph += 32U;

    if (include_ph_reloc) {
        w32(d, ph + 0U, 0x700000A0U);
        w32(d, ph + 4U, kRelOff);
        w32(d, ph + 16U, kRelSize);
        ph += 32U;
    }

    // PT_LOAD[1]
    w32(d, ph + 0U, 1U);
    w32(d, ph + 4U, kSeg1Off);
    w32(d, ph + 8U, 0x1000U);
    w32(d, ph + 16U, 0x100U);
    w32(d, ph + 20U, 0x100U);

    // Raw instructions in seg 0
    w32(d, kSeg0Off + 0x00U, 0x3C04000CU);  // lui $a0, 0x000C
    w32(d, kSeg0Off + 0x04U, 0x3C05000CU);  // lui $a1, 0x000C
    w32(d, kSeg0Off + 0x08U, 0x2484D3BCU);  // addiu $a0, $a0, 0xD3BC
    w32(d, kSeg0Off + 0x0CU, 0x0C0271A2U);  // jal 0x0009C688
    w32(d, kSeg0Off + 0x10U, 0x3C080001U);  // lui $t0, 0x0001
    w32(d, kSeg0Off + 0x14U, 0x8D084000U);  // lw $t0, 0x4000($t0)
    w32(d, kSeg0Off + 0x18U, 0x00000020U);  // data pointer -> seg 1 + 0x20
    w32(d, kSeg0Off + 0x1CU, 0x34020040U);  // ori $v0, $zero, 0x0040

    auto put_rel = [&](uint32_t idx, uint32_t r_off, uint8_t type, uint8_t ofs_seg,
                       uint8_t addr_seg) {
        w32(d, kRelOff + idx * 8U, r_off);
        w32(d, kRelOff + idx * 8U + 4U,
            static_cast<uint32_t>(type) | (static_cast<uint32_t>(ofs_seg) << 8U) |
                (static_cast<uint32_t>(addr_seg) << 16U));
    };
    put_rel(0, 0x00U, 5U, 0U, 0U);
    put_rel(1, 0x04U, 5U, 0U, 0U);
    put_rel(2, 0x08U, 6U, 0U, 0U);
    put_rel(3, 0x0CU, 4U, 0U, 0U);
    put_rel(4, 0x10U, 5U, 0U, 1U);
    put_rel(5, 0x14U, 6U, 0U, 1U);
    put_rel(6, 0x18U, 2U, 0U, 1U);
    put_rel(7, 0x1CU, 1U, 0U, 0U);

    if (include_sh_reloc) {
        // Section 1: SHT_PRXRELOC covering the exact same relocation table
        w32(d, kShTableOff + 40U + 4U, 0x700000A0U);
        w32(d, kShTableOff + 40U + 16U, kRelOff);
        w32(d, kShTableOff + 40U + 20U, kRelSize);
    }
    return d;
}

void verify_relocated_words(const LoadedPspImage& img) {
    // Both consecutive HI16s must be relocated to 0x088C, LO16 to 0x13BC
    CHECK(read_seg_u32(img, 0x08804000U) == 0x3C04088CU);
    CHECK(read_seg_u32(img, 0x08804004U) == 0x3C05088CU);
    CHECK(read_seg_u32(img, 0x08804008U) == 0x248413BCU);
    // R_MIPS_26: 0x0009C688 + 0x08804000 = 0x088A0688 -> 0x0E2281A2
    CHECK(read_seg_u32(img, 0x0880400CU) == 0x0E2281A2U);
    // Seg 1 HI16/LO16 with signed negative LO16 carry: 0x08819000 -> hi=0x0882, lo=0x9000
    CHECK(read_seg_u32(img, 0x08804010U) == 0x3C080882U);
    CHECK(read_seg_u32(img, 0x08804014U) == 0x8D089000U);
    // R_MIPS_32 -> seg 1 (0x08805000) + 0x20
    CHECK(read_seg_u32(img, 0x08804018U) == 0x08805020U);
    // R_MIPS_16 -> (0x0040 + 0x08804000) & 0xFFFF = 0x4040
    CHECK(read_seg_u32(img, 0x0880401CU) == 0x34024040U);
}

void test_prx_relocations_multi_hi16_and_dedup() {
    // 1. Section-header-only relocations (Capcom Classics pattern)
    {
        const auto prx = make_relocated_prx(false, true);
        LoadedPspImage img{};
        std::string err;
        CHECK(load_psp_elf_buffer(prx.data(), prx.size(), img, err));
        verify_relocated_words(img);
    }
    // 2. Both PT_PRXRELOC and SHT_PRXRELOC present (Corpse Party EBOOT.OLD pattern):
    //    must apply relocations exactly once, never double-relocating.
    {
        const auto prx = make_relocated_prx(true, true);
        LoadedPspImage img{};
        std::string err;
        CHECK(load_psp_elf_buffer(prx.data(), prx.size(), img, err));
        verify_relocated_words(img);
    }
}

}  // namespace

int main() {
    test_module_export_resolves_start();
    test_missing_export_falls_back_to_elf_entry();
    test_prx_relocations_multi_hi16_and_dedup();
    if (g_failures == 0) {
        std::printf("psp_loader_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
