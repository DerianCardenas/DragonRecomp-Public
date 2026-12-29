#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dragon/state_io.h"
#include "psp/cpu_state.h"

namespace dragon::psp {

class PspRuntime;
struct LoadedPspImage;

// PSP controller button bitmask (matches sceCtrlData::Buttons)
enum PspCtrlButton : uint32_t {
    kPspCtrlSelect = 0x000001U,
    kPspCtrlStart = 0x000008U,
    kPspCtrlUp = 0x000010U,
    kPspCtrlRight = 0x000020U,
    kPspCtrlDown = 0x000040U,
    kPspCtrlLeft = 0x000080U,
    kPspCtrlLTrigger = 0x000100U,
    kPspCtrlRTrigger = 0x000200U,
    kPspCtrlTriangle = 0x001000U,
    kPspCtrlCircle = 0x002000U,
    kPspCtrlCross = 0x004000U,
    kPspCtrlSquare = 0x008000U,
    kPspCtrlHome = 0x010000U,
};

struct PspInputState {
    uint32_t buttons = 0;
    uint8_t lx = 128;  // Analog X: 0..255 (128 = center)
    uint8_t ly = 128;  // Analog Y: 0..255 (128 = center)
};

class PspHle {
public:
    static constexpr uint32_t kSyscallBase = 0x2000U;

    // Reserved guest stub executed when a thread returns: `syscall kModuleReturnSyscall`.
    // It lives just below the normal PRX load base (0x08804000) in unused user RAM.
    static constexpr uint32_t kModuleReturnStub = 0x088000F0U;
    static constexpr uint32_t kModuleReturnSyscall = 0x000FFFFFU;

    PspHle();
    void reset();
    void register_imports(const LoadedPspImage& img);
    void set_save_dir(const std::filesystem::path& dir) { save_dir_ = dir; }

    // Set current pad input (called each frame by frontend)
    void set_input(const PspInputState& input) noexcept;
    const PspInputState& input() const noexcept { return input_; }

    // Main syscall entry point (from interpreter or recompiled code)
    void handle_syscall(PspRuntime& rt, PspCpuState& cpu, uint32_t code);

    // Direct NID dispatch (also handy for unit tests)
    bool dispatch_nid(PspRuntime& rt, PspCpuState& cpu, uint32_t nid);

    // Cooperative thread scheduler hooks
    void init_main_thread(PspCpuState& cpu, uint32_t entry_pc, uint32_t sp, uint32_t gp);
    bool schedule_next_thread(PspCpuState& cpu);
    bool has_runnable_thread() const noexcept;
    void on_vblank(PspCpuState& cpu);

    // Called when the module_start thread (or any thread) returns to its stub.
    // Marks the module started, retires the thread and switches to the next one.
    void on_module_return(PspRuntime& rt, PspCpuState& cpu);
    bool module_return_pending() const noexcept { return module_return_pending_; }
    bool module_started() const noexcept { return module_started_; }
    uint32_t module_status() const noexcept { return module_status_; }

    uint32_t vblank_count() const noexcept { return vblank_count_; }
    uint64_t syscalls_handled() const noexcept { return syscalls_handled_; }
    bool exit_requested() const noexcept { return exit_requested_; }

    // Resolve a known PSP user-mode NID to its canonical name (or nullptr).
    static const char* nid_name(uint32_t nid) noexcept;

    // Save State v2 peripheral serialization: threads (incl. saved register
    // context), sync primitives (semas/evflags/mutexes/fpls), alarms/vtimers,
    // scheduler bookkeeping and vblank/input counters. Open file/directory
    // handles are NOT reconstructed on load (see tasks.md Spec 007 item 1):
    // their accounting fields are preserved for inspection, but the host
    // fstream is left closed after a load_state(), same as a freshly booted
    // runtime would have it before the guest reopens the file.
    void save_state(dragon::StateWriter& w) const;
    bool load_state(dragon::StateReader& r);

private:
    enum class ThreadState : uint8_t {
        Dormant = 0,
        Ready,
        Running,
        Waiting,
        Dead,
    };

    struct HleThread {
        int id = 0;
        std::string name;
        ThreadState state = ThreadState::Dormant;
        int init_priority = 32;
        int priority = 32;
        uint32_t attr = 0;
        uint32_t entry_pc = 0;
        uint32_t stack_base = 0;
        uint32_t stack_addr = 0;
        uint32_t stack_size = 0;
        uint64_t wake_time_us = 0;
        int wait_sema = 0;
        int wait_sema_need = 0;
        int wait_evflag = 0;
        uint32_t wait_evflag_bits = 0;
        uint32_t wait_evflag_mode = 0;
        uint32_t wait_evflag_out_addr = 0;
        PspCpuState saved_ctx{};
    };

    struct HleVTimer {
        int uid = 0;
        std::string name;
        bool active = false;
        bool running = false;
        uint64_t start_us = 0;
        uint64_t elapsed_us = 0;
    };

    struct HleMemBlock {
        int uid = 0;
        std::string name;
        uint32_t addr = 0;
        uint32_t size = 0;
        bool active = false;
    };

    struct HleSema {
        int uid = 0;
        std::string name;
        int count = 0;
        int max_count = 1;
        bool active = false;
    };

    struct HleEventFlag {
        int uid = 0;
        std::string name;
        uint32_t bits = 0;
        bool active = false;
    };

    struct HleMutex {
        int uid = 0;
        std::string name;
        int count = 0;
        int owner_tid = 0;
        bool active = false;
    };

    struct HleFpl {
        int uid = 0;
        std::string name;
        uint32_t base_addr = 0;
        uint32_t block_size = 0;
        uint32_t block_stride = 0;
        std::vector<bool> allocated;
        bool active = false;
    };

    struct HleAlarm {
        int uid = 0;
        int thread_uid = 0;
        int resume_thread_uid = 0;
        uint64_t deadline_us = 0;
        bool active = false;
    };

    struct HleFile {
        int fd = 0;
        bool open = false;
        bool is_disc = false;
        uint64_t disc_offset = 0;
        uint64_t disc_size = 0;
        uint64_t cursor = 0;
        int64_t async_result = 0;
        bool has_async_result = false;
        std::filesystem::path host_path;
        std::fstream host_stream;
    };

    struct HleDir {
        int dd = 0;
        bool open = false;
        std::vector<std::pair<std::string, uint32_t>> entries;  // name, size
        size_t index = 0;
    };

    void save_active_thread(const PspCpuState& cpu);
    void restore_active_thread(PspCpuState& cpu);
    void wake_waiting_threads(PspRuntime& rt);
    bool yield_current_thread_for(PspCpuState& cpu, uint32_t delay_us);
    void sleep_current_thread_until_vblank(PspCpuState& cpu, uint32_t delay_us);
    bool has_timer_waiting_thread(int exclude_idx) const noexcept;
    uint64_t current_time_us(const PspCpuState& cpu) const noexcept;
    std::filesystem::path resolve_ms0_path(const std::string& guest_path) const;

    std::unordered_map<uint32_t, uint32_t> syscall_to_nid_;
    std::unordered_map<uint32_t, std::string> syscall_to_module_;

    std::vector<HleThread> threads_;
    int current_thread_idx_ = -1;
    int next_uid_ = 0x100;

    std::vector<HleMemBlock> mem_blocks_;
    std::vector<HleSema> semas_;
    std::vector<HleEventFlag> evflags_;
    std::vector<HleMutex> mutexes_;
    std::vector<HleFpl> fpls_;
    std::vector<HleAlarm> alarms_;
    std::vector<HleVTimer> vtimers_;
    std::vector<std::unique_ptr<HleFile>> files_;
    std::vector<HleDir> dirs_;
    int next_fd_ = 3;  // 0=stdin, 1=stdout, 2=stderr

    PspInputState input_{};
    uint32_t prev_buttons_ = 0;
    uint32_t sampling_cycle_ = 0;
    uint32_t sampling_mode_ = 1;
    uint32_t display_mode_ = 0;
    uint32_t vblank_count_ = 0;
    uint64_t syscalls_handled_ = 0;
    uint32_t cpu_freq_mhz_ = 222U;
    uint32_t bus_freq_mhz_ = 111U;
    bool exit_requested_ = false;
    bool module_return_pending_ = false;
    bool module_started_ = false;
    uint32_t module_status_ = 0U;
    int module_thread_id_ = 0;
    uint32_t savedata_status_ = 0U;
    uint32_t msgdialog_status_ = 0U;
    std::string cwd_ = "ms0:/";
    std::filesystem::path save_dir_;
    std::unordered_set<uint32_t> logged_unimplemented_;  // NIDs already reported
};

}  // namespace dragon::psp
