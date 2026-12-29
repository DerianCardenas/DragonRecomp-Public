#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "snes/apu.h"
#include "snes/bus.h"

namespace {

using dragon::snes::Apu;
using dragon::snes::Bus;

void test_spc_instructions_and_timers() {
    Apu apu;
    apu.reset();

    // 1. Timers
    // Set Timer 2 target = 2 (divider 16 * 2 = 32 cycles per tick)
    apu.aram()[0x00FCU] = 0x02U;
    apu.aram()[0x00F1U] = 0x04U;  // enable Timer 2

    // Run 64 cycles -> should increment Timer 2 counter twice
    apu.step_cycles(64ULL);

    std::printf("test_spc_instructions_and_timers passed\n");
}

void test_ipl_rom_handshake() {
    Bus bus;
    bus.reset();

    // The SPC700 boots in IPL ROM ($FFC0).
    // Initial handshake: SPC700 writes $AA to $2140 and $BB to $2141.
    for (uint64_t cyc = 0; cyc < 2000ULL; ++cyc) {
        bus.apu().step_cycles(10ULL);
        if (bus.read(0x2140U) == 0xAAU && bus.read(0x2141U) == 0xBBU) {
            break;
        }
    }
    assert(bus.read(0x2140U) == 0xAAU);
    assert(bus.read(0x2141U) == 0xBBU);

    // Nintendo IPL protocol handshake:
    // 1. Host writes target load address to $2142-$2143 (e.g. $0200)
    // 2. Host writes $01 to $2141 (mode = 1: transfer block)
    // 3. Host writes $CC to $2140 (handshake trigger)
    bus.write(0x2142U, 0x00U);
    bus.write(0x2143U, 0x02U);
    bus.write(0x2141U, 0x01U);
    bus.write(0x2140U, 0xCCU);

    // Step SPC700 until it echoes $CC back on $2140
    bool ack = false;
    for (uint64_t cyc = 0; cyc < 2000ULL; ++cyc) {
        bus.apu().step_cycles(10ULL);
        if (bus.read(0x2140U) == 0xCCU) {
            ack = true;
            break;
        }
    }
    assert(ack);

    // Transfer 5 bytes of code into ARAM at $0200:
    // Byte 0: $E8 (MOV A, #imm)
    // Byte 1: $77
    // Byte 2: $8F (MOV dp, #imm)
    // Byte 3: $55
    // Byte 4: $F4 (writes $55 to $F4 / $2140)
    const std::array<uint8_t, 5> payload = {0xE8U, 0x77U, 0x8FU, 0x55U, 0xF4U};
    for (uint8_t i = 0; i < payload.size(); ++i) {
        bus.write(0x2141U, payload[i]);
        bus.write(0x2140U, i);
        bool byte_ack = false;
        for (uint64_t cyc = 0; cyc < 2000ULL; ++cyc) {
            bus.apu().step_cycles(10ULL);
            if (bus.read(0x2140U) == i) {
                bus.apu().step_cycles(5ULL);  // allow MOV [$00]+Y, A to complete
                byte_ack = true;
                break;
            }
        }
        assert(byte_ack);
        assert(bus.apu().aram()[0x0200U + i] == payload[i]);
    }

    // Terminate transfer and jump to entry point $0200:
    // Mode = 0 on $2141, entry address on $2142-$2143, index on $2140
    bus.write(0x2142U, 0x00U);
    bus.write(0x2143U, 0x02U);
    bus.write(0x2141U, 0x00U);
    bus.write(0x2140U, static_cast<uint8_t>(payload.size() + 2U));

    // Step SPC700 to execute jumped code at $0200
    bool finished = false;
    for (uint64_t cyc = 0; cyc < 2000ULL; ++cyc) {
        bus.apu().step_cycles(10ULL);
        if (bus.read(0x2140U) == 0x55U) {
            finished = true;
            break;
        }
    }
    assert(finished);
    assert(bus.apu().a() == 0x77U);

    std::printf("test_ipl_rom_handshake passed\n");
}

void test_brr_decoding_and_audio_render() {
    Apu apu;
    apu.reset();

    // Build a test BRR block in ARAM:
    // Range=1, Filter=0, Loop=1, End=1 -> header = (1 << 4) | 0x03 = 0x13
    // Nibbles with non-zero values (e.g. alternating +3 and -3 -> 0x3D)
    const uint16_t sample_addr = 0x1000U;
    apu.aram()[sample_addr + 0U] = 0x13U;  // Header: range 1, filter 0, loop 1, end 1
    for (size_t i = 1; i < 9; ++i) {
        apu.aram()[sample_addr + i] = 0x3DU;
    }

    // Setup sample directory at page $08 ($0800):
    // Sample 0: start = $1000, loop = $1000
    apu.write_dsp_register(0x5DU, 0x08U);  // DIR = $08
    apu.aram()[0x0800U] = 0x00U;
    apu.aram()[0x0801U] = 0x10U;
    apu.aram()[0x0802U] = 0x00U;
    apu.aram()[0x0803U] = 0x10U;

    // Configure Voice 0:
    // Volume left = 100, right = 100
    // Pitch = 0x1000 (32 kHz)
    // SRCN = 0
    apu.write_dsp_register(0x00U, 100U);   // VOL_L
    apu.write_dsp_register(0x01U, 100U);   // VOL_R
    apu.write_dsp_register(0x02U, 0x00U);  // PITCH_L
    apu.write_dsp_register(0x03U, 0x10U);  // PITCH_H = 0x1000
    apu.write_dsp_register(0x04U, 0x00U);  // SRCN = 0
    apu.write_dsp_register(0x07U, 0x7FU);  // direct GAIN, maximum
    apu.write_dsp_register(0x0CU, 127U);   // MVOL_L
    apu.write_dsp_register(0x1CU, 127U);   // MVOL_R

    // Trigger Key-On for Voice 0
    apu.write_dsp_register(0x4CU, 0x01U);

    // Render 48 kHz stereo PCM samples
    std::vector<int16_t> audio_buf(960, 0);  // 480 stereo pairs = 10ms at 48 kHz
    apu.render_samples(audio_buf);

    // Verify non-zero PCM audio is produced
    bool found_audio = false;
    for (int16_t s : audio_buf) {
        if (s != 0) {
            found_audio = true;
            break;
        }
    }
    assert(found_audio);

    std::printf("test_brr_decoding_and_audio_render passed\n");
}

// Loads `code` at $0200 and runs it instruction by instruction.
void load_program(Apu& apu, std::initializer_list<uint8_t> code) {
    uint16_t addr = 0x0200U;
    for (const uint8_t byte : code) {
        apu.aram()[addr++] = byte;
    }
    apu.set_pc(0x0200U);
}

void run_instructions(Apu& apu, int count) {
    for (int i = 0; i < count; ++i) {
        apu.step_instruction();
    }
}

// Renders exactly `dsp_samples` 32 kHz samples (48 kHz output, 3 pairs per 2 samples).
std::vector<int16_t> render(Apu& apu, size_t dsp_samples) {
    std::vector<int16_t> out(dsp_samples / 2U * 3U * 2U, 0);
    apu.render_samples(out);
    return out;
}

// One looping BRR block at $1000 (directory at $0800) on voice 0 at full volume.
void setup_voice(Apu& apu, uint8_t header, uint8_t data) {
    apu.aram()[0x1000U] = header;
    for (size_t i = 1; i < 9; ++i) {
        apu.aram()[0x1000U + i] = data;
    }
    apu.aram()[0x0801U] = 0x10U;
    apu.aram()[0x0803U] = 0x10U;
    apu.write_dsp_register(0x5DU, 0x08U);
    apu.write_dsp_register(0x00U, 127U);
    apu.write_dsp_register(0x01U, 127U);
    apu.write_dsp_register(0x03U, 0x10U);  // pitch $1000
    apu.write_dsp_register(0x0CU, 127U);
    apu.write_dsp_register(0x1CU, 127U);
    apu.write_dsp_register(0x07U, 0x7FU);  // direct GAIN, maximum
}

// A timer target of 0 counts 256 ticks: https://snes.nesdev.org/wiki/S-SMP
void test_timer_target_zero() {
    Apu apu;
    load_program(apu, {0x8FU, 0x00U, 0xFCU,  // MOV $FC,#0
                       0x8FU, 0x04U, 0xF1U,  // MOV $F1,#4
                       0x2FU, 0xFEU});       // BRA *
    run_instructions(apu, 2);
    apu.step_cycles(16ULL * 256ULL * 3ULL + 32ULL);
    load_program(apu, {0xE4U, 0xFFU});  // MOV A,$FF
    run_instructions(apu, 1);
    assert(apu.a() == 3U);
}

// Enabling a timer (0 -> 1) resets its counters: https://snes.nesdev.org/wiki/S-SMP
void test_timer_enable_resets() {
    Apu apu;
    load_program(apu, {0x8FU, 0x01U, 0xFCU, 0x8FU, 0x04U, 0xF1U, 0x2FU, 0xFEU});
    run_instructions(apu, 2);
    apu.step_cycles(160ULL);
    load_program(apu, {0x8FU, 0x00U, 0xF1U,  // disable
                       0x8FU, 0x04U, 0xF1U,  // enable again
                       0xE4U, 0xFFU});       // MOV A,$FF
    run_instructions(apu, 3);
    assert(apu.a() == 0U);
}

// Write-only I/O registers read back as $00: https://snes.nesdev.org/wiki/S-SMP
void test_timer_target_is_write_only() {
    Apu apu;
    load_program(apu, {0x8FU, 0x55U, 0xFAU, 0xE4U, 0xFAU});
    run_instructions(apu, 2);
    assert(apu.a() == 0U);
}

// https://snes.nesdev.org/wiki/SPC-700_instruction_set
void test_spc_cycle_counts() {
    Apu apu;
    apu.aram()[0x0010U] = 2U;
    load_program(apu, {0x6EU, 0x10U, 0x00U});  // DBNZ $10 (taken)
    assert(apu.step_instruction() == 7U);
    load_program(apu, {0x6EU, 0x10U, 0x00U});  // DBNZ $10 (not taken)
    assert(apu.step_instruction() == 5U);
    load_program(apu, {0x8DU, 0x02U, 0xFEU, 0x00U, 0xFEU, 0x00U});  // MOV Y,#2; DBNZ Y x2
    run_instructions(apu, 1);
    assert(apu.step_instruction() == 6U);
    assert(apu.step_instruction() == 4U);
    load_program(apu, {0x2EU, 0x20U, 0x00U});  // CBNE $20, A == mem
    assert(apu.step_instruction() == 5U);
    load_program(apu, {0xDEU, 0x20U, 0x00U});  // CBNE $20+X, A == mem
    assert(apu.step_instruction() == 6U);
    load_program(apu, {0xD7U, 0x30U});  // MOV [$30]+Y,A
    assert(apu.step_instruction() == 7U);
}

// BRK sets B and clears I; P is untouched: https://problemkaputt.de/fullsnes.htm
void test_spc_brk_flags() {
    Apu apu;
    load_program(apu, {0x40U, 0xA0U, 0x0FU});  // SETP; EI; BRK
    run_instructions(apu, 3);
    assert((apu.psw() & 0x34U) == 0x30U);
}

// V is bit 8 of the quotient: https://snes.nesdev.org/wiki/SPC-700_instruction_set
void test_spc_div_overflow_flag() {
    Apu apu;
    load_program(apu, {0xCDU, 0x01U, 0x8DU, 0x01U, 0xE8U, 0x00U, 0x9EU});  // $0100 / 1
    run_instructions(apu, 4);
    assert(apu.a() == 0U);
    assert((apu.psw() & 0x40U) != 0U);
}

// Catching up in small slices must not lose or invent time.
void test_catchup_keeps_time() {
    Apu big;
    big.catchup(21477ULL * 20ULL);  // 20480 SPC cycles
    Apu small;
    for (uint64_t master = 14ULL; master <= 21477ULL * 20ULL; master += 14ULL) {
        small.catchup(master);
    }
    small.catchup(21477ULL * 20ULL);
    assert(big.spc_cycles_executed() >= 20480U && big.spc_cycles_executed() < 20500U);
    assert(small.spc_cycles_executed() >= 20480U && small.spc_cycles_executed() < 20500U);
}

// End+loop blocks set ENDX, and any write to $7C clears it:
// https://problemkaputt.de/fullsnes.htm
void test_dsp_endx() {
    Apu apu;
    setup_voice(apu, 0xC3U, 0x11U);
    apu.write_dsp_register(0x4CU, 0x01U);
    render(apu, 64U);
    assert((apu.read_dsp_register(0x7CU) & 0x01U) != 0U);
    apu.write_dsp_register(0x4CU, 0x00U);
    apu.write_dsp_register(0x7CU, 0xFFU);
    assert(apu.read_dsp_register(0x7CU) == 0U);
}

// Pitch 0 halts the sample: https://snes.nesdev.org/wiki/S-DSP_registers
void test_dsp_pitch_zero() {
    Apu apu;
    setup_voice(apu, 0xC3U, 0x11U);
    apu.write_dsp_register(0x03U, 0x00U);
    apu.write_dsp_register(0x4CU, 0x01U);
    render(apu, 8U);
    assert(apu.voices()[0].sample_pos == 0U);
}

// Filter output is clamped to 16 bits and then wraps to 15:
// https://problemkaputt.de/fullsnes.htm
void test_brr_15bit_wrap() {
    Apu apu;
    setup_voice(apu, 0xC7U, 0x77U);  // shift 12, filter 1
    apu.write_dsp_register(0x4CU, 0x01U);
    assert(apu.voices()[0].decoded_samples[0] == 14336);
    assert(apu.voices()[0].decoded_samples[1] == -4992);
}

// voice = sample*env >> 11, *VOL >> 6, sum*MVOL >> 7; OUTX is the top 8 of 15 bits:
// https://problemkaputt.de/fullsnes.htm
void test_dsp_output_scale() {
    Apu apu;
    setup_voice(apu, 0xC3U, 0x77U);
    apu.write_dsp_register(0x4CU, 0x01U);
    const std::vector<int16_t> out = render(apu, 8U);
    assert(out.back() > 27500 && out.back() < 28500);
    assert(apu.read_dsp_register(0x09U) == 111U);
}

// ADSR and GAIN drive the envelope: https://snes.nesdev.org/wiki/DSP_envelopes
void test_dsp_envelopes() {
    Apu apu;
    setup_voice(apu, 0xC3U, 0x11U);
    apu.write_dsp_register(0x05U, 0xFFU);  // ADSR on, decay 7, attack 15
    apu.write_dsp_register(0x06U, 0x00U);  // sustain level 0, sustain rate 0
    apu.write_dsp_register(0x4CU, 0x01U);
    render(apu, 2U);
    assert(apu.read_dsp_register(0x08U) == 0x7FU);
    render(apu, 4000U);
    const uint8_t held = apu.read_dsp_register(0x08U);
    assert(held == 0x0FU || held == 0x10U);  // decayed to $100 and held
    render(apu, 200U);
    assert(apu.read_dsp_register(0x08U) == held);

    apu.write_dsp_register(0x05U, 0x00U);
    apu.write_dsp_register(0x07U, 0x20U);  // direct GAIN
    render(apu, 2U);
    assert(apu.read_dsp_register(0x08U) == 0x20U);
    apu.write_dsp_register(0x07U, 0xDFU);  // linear increase, every sample
    render(apu, 4U);
    assert(apu.read_dsp_register(0x08U) == 0x28U);
}

// A voice keyed on while its KOFF bit is held stays released:
// https://problemkaputt.de/fullsnes.htm
void test_dsp_koff_is_level() {
    Apu apu;
    setup_voice(apu, 0xC3U, 0x11U);
    apu.write_dsp_register(0x5CU, 0x01U);
    apu.write_dsp_register(0x4CU, 0x01U);
    render(apu, 16U);
    assert(apu.read_dsp_register(0x08U) == 0U);
}

struct NamedTest {
    const char* name;
    void (*run)();
};

constexpr NamedTest kRegressionTests[] = {
    {"timer0", test_timer_target_zero},
    {"timer_reset", test_timer_enable_resets},
    {"wo", test_timer_target_is_write_only},
    {"cycles", test_spc_cycle_counts},
    {"brk", test_spc_brk_flags},
    {"div", test_spc_div_overflow_flag},
    {"catchup", test_catchup_keeps_time},
    {"endx", test_dsp_endx},
    {"pitch0", test_dsp_pitch_zero},
    {"wrap", test_brr_15bit_wrap},
    {"scale", test_dsp_output_scale},
    {"env", test_dsp_envelopes},
    {"koff", test_dsp_koff_is_level},
};

}  // namespace

int main() {
    // SNES_APU_ONLY=<name> runs a single regression test.
    const char* only = std::getenv("SNES_APU_ONLY");
    for (const NamedTest& test : kRegressionTests) {
        if (only == nullptr || std::strcmp(only, test.name) == 0) {
            test.run();
        }
    }
    if (only != nullptr) {
        return 0;
    }
    test_spc_instructions_and_timers();
    test_ipl_rom_handshake();
    test_brr_decoding_and_audio_render();
    std::printf("All snes_apu_unit_tests passed!\n");
    return 0;
}
