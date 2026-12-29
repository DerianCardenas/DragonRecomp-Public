// Signal-based diagnosis (ADR-001 option 2). No ROM and no compiler needed: the games
// are stand-ins (a shell script for the process probe, a fake probe for the pipeline).

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "studio/pipeline.h"
#include "studio/signal_diagnosis.h"

namespace {

using namespace dragon::studio;
namespace fs = std::filesystem;

void write_ppm(const fs::path& path, const std::string& pixels) {
    std::ofstream(path, std::ios::binary) << "P6\n2 2\n255\n" << pixels;
}

RunSignals run_of(bool blank, uint64_t early, uint64_t late) {
    RunSignals run;
    run.started = true;
    run.exit_code = 0;
    run.early = {true, blank, early};
    run.late = {true, blank, late};
    return run;
}

void test_frame_signals(const fs::path& dir) {
    write_ppm(dir / "flat.ppm", std::string(12, '\x40'));
    write_ppm(dir / "busy.ppm", std::string("abcdefghijkl"));
    const FrameSignals flat = read_ppm_signals(dir / "flat.ppm");
    const FrameSignals busy = read_ppm_signals(dir / "busy.ppm");
    assert(flat.valid && flat.blank);
    assert(busy.valid && !busy.blank && busy.hash != flat.hash);
    assert(!read_ppm_signals(dir / "missing.ppm").valid);
}

void test_verdicts() {
    const RunSignals ok = run_of(false, 1, 2);
    const RunSignals blank = run_of(true, 3, 3);
    const RunSignals still = run_of(false, 4, 4);
    RunSignals crashed = ok;
    crashed.exit_code = 139;
    RunSignals hung = ok;
    hung.timed_out = true;

    assert(classify_run(ok) == RunHealth::Ok);
    assert(classify_run(blank) == RunHealth::Blank);
    assert(classify_run(still) == RunHealth::Frozen);
    assert(classify_run(crashed) == RunHealth::Crashed);
    assert(classify_run(hung) == RunHealth::Hung);

    assert(compare_runs(ok, crashed) == SignalVerdict::NotReproduced);
    assert(compare_runs(blank, ok) == SignalVerdict::RecompiledFault);
    assert(compare_runs(still, ok) == SignalVerdict::RecompiledFault);
    assert(compare_runs(blank, blank) == SignalVerdict::SharedFault);
    assert(compare_runs(still, still) == SignalVerdict::Inconclusive);
}

#if !defined(_WIN32)
// A shell script stands in for the game: it writes the frame it is asked for.
void test_probe_process(const fs::path& dir) {
    const fs::path rom = dir / "game.nes";
    std::ofstream(rom) << "rom";
    const fs::path game = dir / "game.sh";
    std::ofstream(game) << "#!/bin/sh\n"
                           "# --rom R --headlessframes N --dump-ppm P [--interp]\n"
                           "echo 'FALLBACK addr=$8000' >&2\n"
                           "touch \"$2.sav\"\n"
                           "printf 'P6\\n2 2\\n255\\nabcdefghi%03d' \"$4\" > \"$6\"\n"
                           "[ \"$7\" = --interp ] && exit 3\n"
                           "exit 0\n";
    fs::permissions(game, fs::perms::owner_all);

    const RunSignals run = probe_game(game, rom, dir / "probe", false);
    assert(classify_run(run) == RunHealth::Ok);
    assert(run.fallbacks == 2U);
    assert(!fs::exists(dir / "game.nes.sav"));  // saves stay with the copy

    assert(classify_run(probe_game(game, rom, dir / "probe", true)) == RunHealth::Crashed);

    std::ofstream(game) << "#!/bin/sh\nexec sleep 30\n";
    const RunSignals hung = probe_game(game, rom, dir / "probe", false, std::chrono::seconds(1));
    assert(classify_run(hung) == RunHealth::Hung);
}
#endif

void test_pipeline_flag(const fs::path& dir) {
    Pipeline off;
    assert(!off.signal_diagnosis());  // off unless asked for

    const fs::path ws = dir / "ws";
    fs::create_directories(ws);
    RomInfo rom{};
    rom.platform = RomPlatform::NES;
    rom.clean_name = "Signal Test";
    rom.file_path = dir / "signal.nes";
    rom.sha1 = "aaaabbbbccccddddeeeeffff0000111122223333";
    std::ofstream(rom.file_path) << "rom";
    std::ofstream(dir / "binary") << "bin";

    int probes = 0;
    const GameProbe healthy = [&](const fs::path&, const fs::path&, const fs::path&, bool) {
        ++probes;
        return run_of(false, 1, 2);
    };

    // Flag off: the probe is never used and the old answer is given.
    off.set_active_rom_for_testing(rom, ws);
    off.set_output_binary_for_testing(dir / "binary");
    off.set_game_probe_for_testing(healthy);
    const DiagnosticResult legacy = off.diagnose_and_repair(DiagnosticSymptom::BlueScreen);
    assert(probes == 0);
    assert(legacy.summary == "No hay una reparacion automatica para este sintoma.");

    Pipeline on;
    on.set_signal_diagnosis(true);
    on.set_active_rom_for_testing(rom, ws);
    on.set_output_binary_for_testing(dir / "binary");
    on.set_game_probe_for_testing(healthy);
    const DiagnosticResult fine = on.diagnose_and_repair(DiagnosticSymptom::BlueScreen);
    assert(probes == 1 && !fine.success);
    assert(fine.summary.find("no se cambio nada") != std::string::npos);

    // A symptom a boot probe cannot see falls through to the old path.
    const DiagnosticResult sound = on.diagnose_and_repair(DiagnosticSymptom::ControlsUnresponsive);
    assert(probes == 1 && !sound.summary.empty());

    // Fails in both runs: blame the runtime and leave the config alone.
    std::ofstream(ws / "game.toml") << "[game]\nname = \"x\"\n";
    on.set_game_probe_for_testing(
        [](const fs::path&, const fs::path&, const fs::path&, bool) { return run_of(true, 7, 7); });
    const DiagnosticResult shared = on.diagnose_and_repair(DiagnosticSymptom::GrayScreen);
    assert(!shared.success && shared.summary.find("emulacion") != std::string::npos);
    std::ifstream untouched(ws / "game.toml");
    const std::string before((std::istreambuf_iterator<char>(untouched)),
                             std::istreambuf_iterator<char>());
    assert(before.find("interpreter_only") == std::string::npos);

    // Only the recompiled build fails: switch that game to the interpreter.
    on.set_game_probe_for_testing(
        [](const fs::path&, const fs::path&, const fs::path&, bool interpreter) {
            return interpreter ? run_of(false, 1, 2) : run_of(true, 7, 7);
        });
    const DiagnosticResult fixed = on.diagnose_and_repair(DiagnosticSymptom::FreezeOnBoot);
    assert(fixed.details.find("interprete: arranca") != std::string::npos);
    std::ifstream changed(ws / "game.toml");
    const std::string after((std::istreambuf_iterator<char>(changed)),
                            std::istreambuf_iterator<char>());
    assert(after.find("interpreter_only = true") != std::string::npos);
    on.cancel();
}

}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "dragon_signal_diagnosis";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    // Keep the pipeline's learned knowledge out of the real user profile.
    const std::string knowledge = (dir / "knowledge").string();
#if defined(_WIN32)
    _putenv_s("DRAGON_USER_KNOWLEDGE_DIR", knowledge.c_str());
    _putenv_s("DRAGON_SIGNAL_DIAGNOSIS", "");
#else
    setenv("DRAGON_USER_KNOWLEDGE_DIR", knowledge.c_str(), 1);
    unsetenv("DRAGON_SIGNAL_DIAGNOSIS");
#endif

    test_frame_signals(dir);
    test_verdicts();
#if !defined(_WIN32)
    test_probe_process(dir);
#endif
    test_pipeline_flag(dir);

    fs::remove_all(dir, ec);
    std::cout << "studio_signal_diagnosis_tests: all tests passed\n";
    return 0;
}
