#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "studio/rom_detector.h"
#include "studio/signal_diagnosis.h"

namespace dragon::studio {

enum class PipelineStage {
    Idle,
    Analyzing,
    Disassembling,
    Emitting,
    CompilingNative,
    Ready,
    Failed,
};

struct RecompStats {
    size_t functions = 0;
    size_t blocks = 0;
    size_t instructions = 0;
    double compilation_time_sec = 0.0;
};

struct FallbackEvent {
    uint8_t bank = 0;
    uint32_t addr = 0;
    uint8_t mode = 0;
    uint32_t from_addr = 0;
};

enum class DiagnosticSymptom {
    GrayScreen,            // Pantalla gris
    BlueScreen,            // Pantalla azul
    FreezeOnBoot,          // Juego congelado al cargar (Pantalla de inicio)
    FreezeInGame,          // Juego congelado al jugar (Durante la partida)
    CrashOnLaunch,         // Juego no abre / Se cierra de golpe
    NoSound,               // Sin sonido
    DistortedSound,        // Sonido diferente / Distorsionado
    WrongColors,           // Colores diferentes / Paleta extraña
    ControlsUnresponsive,  // Controles no responden
    CorruptGraphics,       // Gráficos corruptos / Sprites parpadeando o invisibles
    AbnormalSpeed,         // Velocidad anormal (Muy rápido / Muy lento)
};

struct DiagnosticResult {
    bool success = false;
    std::string summary;
    std::string details;
};

enum class CompileOptLevel {
    None,        // -O0: no optimization
    Fast,        // -O1: 3-5x faster compilation, low RAM usage (default)
    Balanced,    // -O2: heavier optimization passes
    Aggressive,  // -O3: aggressive vectorization & inlining
};

enum class LogLevel {
    Info,
    Message,
    Success,
    Warning,
};

struct CompileLogEntry {
    std::string time;
    LogLevel level = LogLevel::Message;
    std::string message;
};

class Pipeline {
public:
    static constexpr unsigned int kDefaultCompileThreads = 2U;

    Pipeline();
    ~Pipeline();

    // Compilation resource & speed controls (exposed for upcoming Settings UI)
    void set_max_compile_threads(unsigned int threads);
    unsigned int max_compile_threads() const;
    void set_compile_opt_level(CompileOptLevel level);
    CompileOptLevel compile_opt_level() const;

    // Start recompilation asynchronously
    bool start_pipeline(const RomInfo& rom);

    // Cancel current pipeline if running
    void cancel();

    // Query current status
    PipelineStage stage() const;
    float progress() const;
    std::string current_step_description() const;
    std::string error_message() const;
    std::vector<CompileLogEntry> compile_log() const;

    // Output artifacts
    std::filesystem::path output_binary() const;
    std::filesystem::path output_binary_windows() const;
    std::filesystem::path workspace_dir() const;
    std::filesystem::path config_file_path() const;
    RecompStats stats() const;

    // Configures active ROM and isolated workspace directory without starting a background worker
    // (used by deterministic unit tests for diagnostics/repair).
    void set_active_rom_for_testing(const RomInfo& rom,
                                    const std::filesystem::path& workspace_dir = {});

    // Launch game and monitor fallbacks
    bool launch_game(bool fullscreen = false, bool crt_filter = false,
                     bool auto_save_state = false);
    void stop_game();
    bool is_game_running() const;
    std::string last_game_error() const;
    void clear_last_game_error();

    // Learning loop & autonomous diagnostics
    std::vector<FallbackEvent> learned_fallbacks() const;
    size_t pending_learn_count() const;
    bool optimize_and_recompile();
    DiagnosticResult diagnose_and_repair(DiagnosticSymptom symptom);

    // Feature flag (default: DRAGON_SIGNAL_DIAGNOSIS=1). When on, boot symptoms are
    // diagnosed by probing the compiled game; see studio/signal_diagnosis.h.
    void set_signal_diagnosis(bool enabled) { signal_diagnosis_ = enabled; }
    bool signal_diagnosis() const { return signal_diagnosis_.load(); }
    void set_game_probe_for_testing(GameProbe probe) { game_probe_ = std::move(probe); }
    void set_output_binary_for_testing(const std::filesystem::path& binary) {
        std::lock_guard<std::mutex> lock(mutex_);
        output_binary_ = binary;
    }

    // Auto-learner building blocks, static so tests can drive them directly.
    // Parses one stderr line of a running game (the `FALLBACK` record of
    // dragon/fallback.h, identical for all ten consoles).
    static std::optional<FallbackEvent> parse_fallback_line(std::string_view line);
    // True when the address can seed a recompiled function for this ROM.
    // `rom_bytes` is only consulted for GBA and may be empty.
    static bool is_learnable_fallback(const RomInfo& rom, const FallbackEvent& ev,
                                      const std::vector<uint8_t>& rom_bytes = {});
    // The `[[entry_points]]` block appended to game.toml for a learned address.
    static std::string format_learned_entry(RomPlatform platform, const FallbackEvent& ev);

    // Incremental builds (Spec 008, task 5.2). The recompiler emits into
    // `staging`; only files whose bytes differ replace those in `gen_dir`, so
    // the object files of unchanged sources stay newer than them. Sources that
    // are no longer emitted are removed with their objects, and so is
    // `staging`. Returns the number of files written.
    static size_t sync_generated_sources(const std::filesystem::path& staging,
                                         const std::filesystem::path& gen_dir);
    // Removes the objects in `gen_dir` when they were built by another compiler
    // command or against other runtime headers than `flags` + `include_dirs`.
    static void discard_objects_if_build_changed(
        const std::filesystem::path& gen_dir, const std::string& flags,
        const std::vector<std::filesystem::path>& include_dirs);

    // Pipeline steps (public for testing and direct invocation)
    bool generate_initial_toml(const RomInfo& rom, const std::filesystem::path& toml_path);
    bool compile_c_to_binary(const RomInfo& rom, const std::filesystem::path& gen_dir,
                             const std::filesystem::path& out_bin);
    bool compile_windows_binary(const RomInfo& rom, const std::filesystem::path& gen_dir,
                                const std::filesystem::path& out_bin);

private:
    void run_worker(RomInfo rom);
    void monitor_game_process(int pid, int stderr_fd);
    void append_log(LogLevel level, const std::string& msg);

    enum class InterpreterSwitch { Changed, AlreadyOn, Failed };
    InterpreterSwitch switch_to_interpreter(const RomInfo& rom,
                                            const std::filesystem::path& toml_path);
    // Returns false when signals cannot judge this symptom, leaving `res` untouched.
    bool diagnose_from_signals(DiagnosticSymptom symptom, const RomInfo& rom,
                               const std::filesystem::path& cache_base, DiagnosticResult& res);
    // Relaunches the stopped game if nothing is recompiling and records the attempt.
    void finish_diagnosis(const DiagnosticResult& res, const RomInfo& rom,
                          const std::filesystem::path& toml_path, bool was_running);
    bool is_busy() const;

    mutable std::mutex mutex_;
    std::atomic<PipelineStage> stage_{PipelineStage::Idle};
    std::atomic<float> progress_{0.0f};
    std::string step_desc_;
    std::string error_msg_;
    std::string last_game_error_;
    std::chrono::steady_clock::time_point pipeline_start_time_{};
    std::vector<CompileLogEntry> compile_log_;

    std::filesystem::path workspace_dir_;
    std::filesystem::path output_binary_;
    std::filesystem::path output_binary_windows_;
    std::filesystem::path toml_path_;
    RecompStats stats_;
    RomInfo active_rom_;

    std::thread worker_thread_;
    std::thread game_monitor_thread_;
    std::atomic<bool> cancel_requested_{false};
    std::atomic<int> running_game_pid_{-1};
    bool last_fullscreen_ = false;
    bool last_crt_ = false;
    bool last_autosave_ = false;
    std::atomic<bool> relaunch_after_compile_{false};
    std::atomic<unsigned int> max_compile_threads_{kDefaultCompileThreads};
    std::atomic<CompileOptLevel> compile_opt_level_{CompileOptLevel::Fast};

    std::vector<FallbackEvent> captured_fallbacks_;
    std::vector<FallbackEvent> unapplied_fallbacks_;
    std::atomic<bool> signal_diagnosis_{false};
    GameProbe game_probe_;
};

}  // namespace dragon::studio
