#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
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

uint32_t bios(Ps1Runtime& rt, uint32_t table, uint32_t fn, uint32_t a0 = 0U, uint32_t a1 = 0U,
              uint32_t a2 = 0U, uint32_t a3 = 0U) {
    auto& cpu = rt.cpu();
    cpu.gpr[9] = fn;
    cpu.gpr[4] = a0;
    cpu.gpr[5] = a1;
    cpu.gpr[6] = a2;
    cpu.gpr[7] = a3;
    rt.bios().handle_vector(rt, cpu, table);
    return cpu.gpr[2];
}
constexpr uint32_t kA = 0x800000A0U;
constexpr uint32_t kB = 0x800000B0U;
constexpr uint32_t kC = 0x800000C0U;

void test_bios_heap() {
    Ps1Runtime rt;
    auto& bus = rt.bus();
    CHECK(bios(rt, kA, 0x33U, 16U) == 0U);  // malloc before InitHeap fails
    bios(rt, kA, 0x39U, 0x80100000U, 0x100U);

    const uint32_t a = bios(rt, kA, 0x33U, 10U);
    const uint32_t b = bios(rt, kA, 0x33U, 16U);
    CHECK(a == 0x80100000U);
    CHECK(b == 0x8010000CU);  // sizes round up to 4
    CHECK(bios(rt, kA, 0x33U, 0x100U) == 0U);

    bus.write32(a, 0x12345678U);
    const uint32_t moved = bios(rt, kA, 0x38U, a, 64U);  // realloc copies
    CHECK(moved != 0U && moved != a);
    CHECK(bus.read32(moved) == 0x12345678U);

    // calloc clears, and freed neighbours merge back into one block.
    bios(rt, kA, 0x34U, moved);
    bios(rt, kA, 0x34U, b);
    bus.write32(0x80100000U, 0xFFFFFFFFU);
    const uint32_t all = bios(rt, kA, 0x37U, 4U, 0x40U);
    CHECK(all == 0x80100000U);
    CHECK(bus.read32(all) == 0U);
}

void test_bios_events_callbacks_and_reuse() {
    Ps1Runtime rt;
    auto& bus = rt.bus();
    auto& cpu = rt.cpu();

    // handler: lui $t0,0x8002; sw $ra,0($t0); jr $ra; nop
    const uint32_t handler = 0x80010000U;
    bus.write32(handler + 0U, 0x3C088002U);
    bus.write32(handler + 4U, 0xAD1F0000U);
    bus.write32(handler + 8U, 0x03E00008U);
    bus.write32(handler + 12U, 0U);

    const uint32_t ev = bios(rt, kB, 0x08U, 0xF2000003U, 2U, 0x1000U, handler);
    bios(rt, kB, 0x0CU, ev);
    cpu.gpr[31] = 0x80012344U;
    cpu.gpr[29] = 0x801FFF00U;
    cpu.gpr[8] = 0x55U;
    rt.bios().on_vblank(rt);
    CHECK(bus.read32(0x80020000U) != 0U);  // the handler ran
    CHECK(cpu.gpr[31] == 0x80012344U);     // and left the registers alone
    CHECK(cpu.gpr[8] == 0x55U);
    CHECK(bios(rt, kB, 0x0BU, ev) == 0U);  // callback events are never "ready"

    // EnterCriticalSection holds callbacks back.
    bus.write32(0x80020000U, 0U);
    cpu.gpr[4] = 1U;
    rt.bios().handle_syscall(rt, cpu, 0U);
    rt.bios().on_vblank(rt);
    CHECK(bus.read32(0x80020000U) == 0U);
    cpu.gpr[4] = 2U;
    rt.bios().handle_syscall(rt, cpu, 0U);

    // Mode 0x2000 events are polled; UnDeliverEvent clears them; closed slots
    // are reused and the table is bounded.
    const uint32_t polled = bios(rt, kB, 0x08U, 0xF4000001U, 4U, 0x2000U);
    bios(rt, kB, 0x0CU, polled);
    bios(rt, kB, 0x07U, 0xF4000001U, 4U);
    bios(rt, kB, 0x20U, 0xF4000001U, 4U);
    CHECK(bios(rt, kB, 0x0BU, polled) == 0U);
    bios(rt, kB, 0x07U, 0xF4000001U, 4U);
    CHECK(bios(rt, kB, 0x0BU, polled) == 1U);
    bios(rt, kB, 0x09U, polled);
    CHECK(bios(rt, kB, 0x08U, 1U, 1U, 0x2000U) == polled);
    for (uint32_t i = 0; i < Ps1BiosHle::kMaxEvents; ++i)
        bios(rt, kB, 0x08U, 1U, 1U, 0x2000U);
    CHECK(bios(rt, kB, 0x08U, 1U, 1U, 0x2000U) == 0xFFFFFFFFU);
}

void test_bios_threads() {
    Ps1Runtime rt;
    auto& cpu = rt.cpu();

    cpu.gpr[31] = 0x80011000U;
    const uint32_t thread = bios(rt, kB, 0x0EU, 0x80030000U, 0x801F0000U, 0x80040000U);
    CHECK(thread == 0xFF000001U);
    cpu.gpr[16] = 111U;
    bios(rt, kB, 0x10U, thread);
    CHECK(cpu.pc == 0x80030000U);
    CHECK(cpu.gpr[29] == 0x801F0000U);
    CHECK(cpu.gpr[28] == 0x80040000U);
    CHECK(cpu.gpr[16] == 0U);

    // Switching back resumes after the original call, with ChangeTh returning 1.
    cpu.gpr[31] = 0x80030100U;
    bios(rt, kB, 0x10U, 0xFF000000U);
    CHECK(cpu.pc == 0x80011000U);
    CHECK(cpu.gpr[16] == 111U);
    CHECK(cpu.gpr[2] == 1U);
    CHECK(rt.bios().current_thread() == 0U);

    CHECK(bios(rt, kB, 0x10U, 0xFF000005U) == 0U);  // never opened
    CHECK(bios(rt, kB, 0x0FU, thread) == 1U);
    CHECK(bios(rt, kB, 0x10U, thread) == 0U);
}

void test_bios_thread_switch_from_recompiled_code() {
    Ps1Runtime rt;
    auto& bus = rt.bus();
    auto& cpu = rt.cpu();

    // The thread stores a marker and switches back:
    //   lui $t0,0x8002; li $t1,7; sw $t1,0($t0); lui $a0,0xFF00; li $t1,0x10;
    //   li $t2,0xB0; jr $t2; nop
    const uint32_t code = 0x80030000U;
    const uint32_t words[] = {0x3C088002U, 0x24090007U, 0xAD090000U, 0x3C04FF00U,
                              0x24090010U, 0x240A00B0U, 0x01400008U, 0x00000000U};
    for (uint32_t i = 0; i < 8U; ++i)
        bus.write32(code + i * 4U, words[i]);

    const uint32_t thread = bios(rt, kB, 0x0EU, code, 0x801F0000U, 0U);
    cpu.gpr[31] = 0x80011000U;
    cpu.gpr[9] = 0x10U;
    cpu.gpr[4] = thread;
    rt.bios().handle_vector_from_native(rt, cpu, kB);
    CHECK(rt.bios().current_thread() == 0U);
    CHECK(bus.read32(0x80020000U) == 7U);
    CHECK(cpu.gpr[2] == 1U);
}

void test_bios_timers_and_irq_chains() {
    Ps1Runtime rt;
    auto& bus = rt.bus();
    CHECK(bios(rt, kB, 0x02U, 2U, 0x1234U, 0x1000U) == 1U);
    CHECK(bus.read16(0x1F801128U) == 0x1234U);
    CHECK(bus.read16(0x1F801124U) == 0x0158U);
    CHECK(bios(rt, kB, 0x02U, 3U, 1U, 0U) == 0U);
    CHECK(bios(rt, kB, 0x04U, 2U) == 1U);
    CHECK((bus.i_mask() & 0x40U) != 0U);
    CHECK(bios(rt, kB, 0x05U, 2U) == 1U);
    CHECK((bus.i_mask() & 0x40U) == 0U);
    CHECK(bios(rt, kB, 0x04U, 3U) == 0U);
    CHECK((bus.i_mask() & 0x01U) != 0U);

    CHECK(bios(rt, kC, 0x0AU, 3U, 1U) == 0U);
    CHECK(bios(rt, kC, 0x0AU, 3U, 0U) == 1U);

    bios(rt, kC, 0x02U, 1U, 0x80050000U);
    bios(rt, kC, 0x02U, 1U, 0x80060000U);
    CHECK(rt.bios().irq_chain(1U).front() == 0x80060000U);
    CHECK(bios(rt, kC, 0x03U, 1U, 0x80050000U) == 0x80050000U);
    CHECK(bios(rt, kC, 0x03U, 1U, 0x80050000U) == 0U);
    CHECK(rt.bios().irq_chain(1U).size() == 1U);
}

// Raw data track of four sectors (sector n filled with n, sector 2 is XA audio)
// followed by a three-sector audio track after a two-second pregap.
struct TestDisc {
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "dragon_ps1_cdrom_test";
    LoadedPs1Image image;

    TestDisc() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        std::ofstream data(dir / "data.bin", std::ios::binary);
        for (uint32_t n = 0; n < 4U; ++n) {
            std::vector<uint8_t> sector(2352U, static_cast<uint8_t>(n));
            sector[12] = 0x00U;
            sector[13] = 0x02U;
            sector[14] = static_cast<uint8_t>(n);
            sector[15] = 0x02U;
            sector[16] = 1U;                         // file
            sector[17] = 3U;                         // channel
            sector[18] = (n == 2U) ? 0x64U : 0x08U;  // submode: real-time audio or data
            sector[19] = 0x01U;                      // stereo, 37800 Hz, 4-bit
            if (n == 2U) {
                // Shift 0 and filter 0: nibble 1 decodes to 4096 in every unit.
                for (size_t i = 24U; i < sector.size(); ++i)
                    sector[i] = 0x11U;
                for (uint32_t g = 0; g < 18U; ++g)
                    for (uint32_t h = 0; h < 16U; ++h)
                        sector[24U + g * 128U + h] = 0x00U;
            }
            data.write(reinterpret_cast<const char*>(sector.data()), 2352);
        }
        std::ofstream audio(dir / "audio.bin", std::ios::binary);
        std::vector<int16_t> pcm(1176U * 3U, 1000);
        audio.write(reinterpret_cast<const char*>(pcm.data()),
                    static_cast<std::streamsize>(pcm.size() * 2U));
        data.close();
        audio.close();  // the cue parser reads the file sizes
        std::ofstream cue(dir / "disc.cue");
        cue << "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
            << "FILE \"audio.bin\" BINARY\n  TRACK 02 AUDIO\n    PREGAP 00:02:00\n"
            << "    INDEX 01 00:00:00\n";
        cue.close();

        image.disc_bin_path = dir / "data.bin";
        image.sector_size = 2352U;
        image.sector_data_offset = 24U;
        image.total_sectors = 4U;
        image.tracks = parse_ps1_cue_tracks(dir / "disc.cue");
    }
    ~TestDisc() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

struct CdHarness {
    Ps1Cdrom& cd;
    CdHarness(Ps1Runtime& rt, const LoadedPs1Image& image) : cd(rt.bus().cdrom()) {
        cd.attach_image(&image);
        cd.write8(0x1F801800U, 1U);
        cd.write8(0x1F801802U, 0x1FU);  // enable all causes
        cd.write8(0x1F801800U, 0U);
    }
    void command(uint8_t op, std::initializer_list<uint8_t> params = {}) {
        for (uint8_t p : params)
            cd.write8(0x1F801802U, p);
        cd.write8(0x1F801801U, op);
    }
    uint32_t irq() {
        cd.write8(0x1F801800U, 1U);
        const uint32_t v = cd.read8(0x1F801803U) & 0x1FU;
        cd.write8(0x1F801800U, 0U);
        return v;
    }
    void ack() {
        cd.write8(0x1F801800U, 1U);
        cd.write8(0x1F801803U, 0x07U);
        cd.write8(0x1F801800U, 0U);
    }
    std::vector<uint8_t> response() {
        std::vector<uint8_t> out;
        while ((cd.read8(0x1F801800U) & 0x20U) != 0U)
            out.push_back(cd.read8(0x1F801801U));
        return out;
    }
};

void test_cue_track_table() {
    TestDisc disc;
    const auto& img = disc.image;
    CHECK(img.track_count() == 2U);
    CHECK(img.track_start(1U) == 0U);
    CHECK(img.track_start(2U) == 4U + 150U);  // second file plus PREGAP
    CHECK(img.track_at(3U) == 1U);
    CHECK(img.track_at(154U) == 2U);
    CHECK(img.lead_out() == 157U);
    std::vector<uint8_t> raw(2352U);
    CHECK(img.read_raw_sector(3U, raw.data()) && raw[100] == 3U);
    CHECK(!img.read_raw_sector(4U, raw.data()));  // inside the pregap
    CHECK(img.read_raw_sector(155U, raw.data()));
    CHECK(!img.read_raw_sector(157U, raw.data()));
}

void test_cdrom_two_part_responses() {
    TestDisc disc;
    Ps1Runtime rt;
    CdHarness h(rt, disc.image);

    h.command(0x1AU);  // GetID
    CHECK(h.irq() == 3U);
    h.cd.step(1000000U);
    CHECK(h.irq() == 3U);  // the second response waits for the acknowledge
    h.response();
    h.ack();
    h.cd.step(1U);
    CHECK(h.irq() == 2U);
    CHECK((h.response() == std::vector<uint8_t>{2, 0, 0x20, 0, 'S', 'C', 'E', 'A'}));
    h.ack();

    h.command(0x13U);  // GetTN
    CHECK((h.response() == std::vector<uint8_t>{0x02, 0x01, 0x02}));
    h.ack();
    h.command(0x14U, {0x02U});  // GetTD: track 2 starts at 154 + 150 frames = 00:04
    CHECK((h.response() == std::vector<uint8_t>{0x02, 0x00, 0x04}));
    h.ack();
    h.command(0x14U, {0x09U});
    CHECK(h.irq() == 5U);
    h.ack();

    h.command(0x09U);  // Pause while idle
    CHECK(h.irq() == 3U);
    h.ack();
    h.cd.step(100U);
    CHECK(h.irq() == 0U);
    h.cd.step(10000U);
    CHECK(h.irq() == 2U);
}

void test_cdrom_read_delivers_sectors_and_streams_xa() {
    TestDisc disc;
    Ps1Runtime rt;
    CdHarness h(rt, disc.image);
    auto& spu = rt.bus().spu();
    spu.write16(0x1F801DAAU, 0x0001U);  // CD audio on

    h.command(0x0EU, {0x40U});  // Setmode: XA-ADPCM
    h.ack();
    h.command(0x02U, {0x00U, 0x02U, 0x01U});  // Setloc 00:02:01 = LBA 1
    h.ack();
    h.command(0x06U);  // ReadN
    CHECK(h.irq() == 3U);
    h.ack();

    h.cd.step(Ps1Cdrom::kCyclesPerSector1x);
    CHECK(h.irq() == 1U);
    CHECK(h.cd.read8(0x1F801802U) == 1U);
    h.ack();

    // LBA 2 is real-time audio: no interrupt, the samples go to the SPU.
    h.cd.step(Ps1Cdrom::kCyclesPerSector1x);
    CHECK(h.irq() == 0U);
    std::vector<int16_t> pcm(200U, 0);
    spu.step_samples(100U);
    spu.pop_stereo(pcm.data(), 100U);
    CHECK(pcm[100] > 0 && pcm[101] > 0);

    h.cd.step(Ps1Cdrom::kCyclesPerSector1x);
    CHECK(h.irq() == 1U);
    CHECK(h.cd.read8(0x1F801802U) == 3U);

    h.ack();
    h.command(0x10U);  // GetlocL: header and subheader of LBA 3
    CHECK((h.response() == std::vector<uint8_t>{0x00, 0x02, 0x03, 0x02, 1, 3, 0x08, 0x01}));
}

void test_cdrom_xa_filter_skips_other_channels() {
    TestDisc disc;
    Ps1Runtime rt;
    CdHarness h(rt, disc.image);
    auto& spu = rt.bus().spu();
    spu.write16(0x1F801DAAU, 0x0001U);

    h.command(0x0EU, {0x48U});  // XA-ADPCM + filter
    h.ack();
    h.command(0x0DU, {1U, 7U});  // file 1, channel 7: not the one on disc
    h.ack();
    h.command(0x02U, {0x00U, 0x02U, 0x02U});
    h.ack();
    h.command(0x1BU);  // ReadS
    h.ack();
    h.cd.step(Ps1Cdrom::kCyclesPerSector1x);
    std::vector<int16_t> pcm(200U, 0);
    spu.step_samples(100U);
    spu.pop_stereo(pcm.data(), 100U);
    CHECK(h.irq() == 0U);
    CHECK(pcm[100] == 0);
}

void test_cdrom_plays_cdda() {
    TestDisc disc;
    Ps1Runtime rt;
    CdHarness h(rt, disc.image);
    auto& spu = rt.bus().spu();
    spu.write16(0x1F801DAAU, 0x0001U);
    spu.write16(0x1F801DB0U, 0x7FFFU);
    spu.write16(0x1F801DB2U, 0x7FFFU);

    h.command(0x03U, {0x02U});  // Play track 2
    CHECK(h.irq() == 3U);
    CHECK((h.cd.status() & 0x80U) != 0U);
    h.ack();
    h.cd.step(Ps1Cdrom::kCyclesPerSector1x);
    std::vector<int16_t> pcm(588U * 2U, 0);
    spu.step_samples(588U);
    spu.pop_stereo(pcm.data(), 588U);
    CHECK(pcm[0] > 400 && pcm[1175] > 400);

    // The disc ends after three audio sectors.
    for (int i = 0; i < 4; ++i)
        h.cd.step(Ps1Cdrom::kCyclesPerSector1x);
    CHECK(h.irq() == 4U);
    CHECK((h.cd.status() & 0x80U) == 0U);
}

}  // namespace

int main() {
    test_spu_adpcm_voice();
    test_bios_hle_events_and_pad();
    test_cue_path_traversal_rejected();
    test_bios_heap();
    test_bios_events_callbacks_and_reuse();
    test_bios_threads();
    test_bios_thread_switch_from_recompiled_code();
    test_bios_timers_and_irq_chains();
    test_cue_track_table();
    test_cdrom_two_part_responses();
    test_cdrom_read_delivers_sectors_and_streams_xa();
    test_cdrom_xa_filter_skips_other_channels();
    test_cdrom_plays_cdda();
    if (g_failures == 0) {
        std::printf("ps1_spu_bios_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
