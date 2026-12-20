#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

#include "ps1/loader.h"
#include "ps1/runtime.h"

namespace {

using namespace dragon::ps1;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

void test_spu_adpcm_voice() {
    Ps1Runtime rt;
    auto& spu = rt.bus().spu();

    // Write a 16-byte ADPCM block at SPU RAM offset 0x1000 (reg = 0x0200)
    spu.write16(0x1F801DA6U, 0x0200U);  // Transfer addr = 0x1000
    spu.write16(0x1F801DA8U, 0x0200U);  // shift=0, filter=0, flags=0x02 (loop)
    for (int i = 0; i < 7; ++i) {
        spu.write16(0x1F801DA8U, 0x4444U);  // Positive nibbles -> non-zero audio
    }

    // Configure voice 0
    spu.write16(0x1F801C00U, 0x3FFFU);  // Vol L
    spu.write16(0x1F801C02U, 0x3FFFU);  // Vol R
    spu.write16(0x1F801C04U, 0x1000U);  // Pitch = 44.1 kHz
    spu.write16(0x1F801C06U, 0x0200U);  // Start addr = 0x1000
    spu.write16(0x1F801DAAU, 0xC000U);  // Enable SPU + unmute
    spu.write16(0x1F801D88U, 0x0001U);  // Key-On voice 0

    spu.step_samples(64U);
    CHECK(spu.queued_frames() == 64U);

    std::vector<int16_t> pcm(128U, 0);
    spu.pop_stereo(pcm.data(), 64U);
    bool nonzero = false;
    for (int16_t s : pcm) {
        if (s != 0) {
            nonzero = true;
            break;
        }
    }
    CHECK(nonzero);
}

void test_bios_hle_events_and_pad() {
    Ps1Runtime rt;
    auto& cpu = rt.cpu();
    auto& bios = rt.bios();

    // InitPAD + StartPAD via B(0x12) / B(0x13)
    const uint32_t pad_buf = 0x80050000U;
    cpu.gpr[9] = 0x12U;
    cpu.gpr[4] = pad_buf;
    cpu.gpr[5] = 34U;
    bios.handle_vector(rt, cpu, 0x800000B0U);
    CHECK(cpu.gpr[2] == 1U);

    cpu.gpr[9] = 0x13U;
    bios.handle_vector(rt, cpu, 0x800000B0U);

    rt.bus().set_pad_buttons(kPs1PadCross | kPs1PadStart);
    bios.on_vblank(rt);

    CHECK(rt.bus().read8(pad_buf + 0U) == 0x00U);
    CHECK(rt.bus().read8(pad_buf + 1U) == 0x41U);
    const uint16_t mask_low = static_cast<uint16_t>(rt.bus().read8(pad_buf + 2U)) |
                              (static_cast<uint16_t>(rt.bus().read8(pad_buf + 3U)) << 8U);
    CHECK(static_cast<uint16_t>(~mask_low) == (kPs1PadCross | kPs1PadStart));

    // OpenEvent + EnableEvent + VBlank delivery + TestEvent
    cpu.gpr[9] = 0x08U;
    cpu.gpr[4] = 0xF2000003U;  // VBlank event class
    cpu.gpr[5] = 0x0002U;
    bios.handle_vector(rt, cpu, 0x800000B0U);
    const uint32_t ev = cpu.gpr[2];
    CHECK(ev >= 0xF1000000U);

    cpu.gpr[9] = 0x0CU;
    cpu.gpr[4] = ev;
    bios.handle_vector(rt, cpu, 0x800000B0U);

    bios.on_vblank(rt);
    cpu.gpr[9] = 0x0BU;  // TestEvent
    cpu.gpr[4] = ev;
    bios.handle_vector(rt, cpu, 0x800000B0U);
    CHECK(cpu.gpr[2] == 1U);
}

void test_cue_path_traversal_rejected() {
    const auto root = std::filesystem::temp_directory_path() / "dragon_ps1_cue_traversal_test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const auto sub = root / "disc_dir";
    std::filesystem::create_directories(sub, ec);

    // Create a file outside `disc_dir` that a malicious .cue attempts to reference.
    const auto outside_bin = root / "outside_track.bin";
    {
        std::vector<uint8_t> dummy(18U * 2048U, 0U);
        std::ofstream out(outside_bin, std::ios::binary);
        out.write(reinterpret_cast<const char*>(dummy.data()),
                  static_cast<std::streamsize>(dummy.size()));
    }

    const char* bad_files[] = {
        "../outside_track.bin",
        "..\\outside_track.bin",
        "/etc/passwd",
        "C:\\Windows\\win.ini",
    };

    for (size_t i = 0; i < 4U; ++i) {
        const auto cue_path = sub / ("bad_" + std::to_string(i) + ".cue");
        {
            std::ofstream cue(cue_path);
            cue << "FILE \"" << bad_files[i] << "\" BINARY\n"
                << "  TRACK 01 MODE1/2048\n"
                << "    INDEX 01 00:00:00\n";
        }
        LoadedPs1Image img;
        std::string err;
        CHECK(!load_ps1_image(cue_path, img, err));

        std::string title;
        std::string boot_id;
        std::string sha1;
        CHECK(!probe_ps1_image(cue_path, title, boot_id, sha1));
    }

    std::filesystem::remove_all(root, ec);
}

}  // namespace

int main() {
    test_spu_adpcm_voice();
    test_bios_hle_events_and_pad();
    test_cue_path_traversal_rejected();
    if (g_failures == 0) {
        std::printf("ps1_spu_bios_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
