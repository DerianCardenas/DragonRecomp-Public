#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "dragon/state_io.h"
#include "ps1/cpu_state.h"

namespace dragon::ps1 {

class Ps1Runtime;

class Ps1BiosHle {
public:
    Ps1BiosHle();
    void reset();

    // Handle BIOS vector calls at 0x800000A0 (A), 0x800000B0 (B), 0x800000C0 (C).
    // Leaves cpu.pc/npc at the address to resume at: $ra, or another thread's
    // program counter after ChangeTh.
    void handle_vector(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t vector_addr);
    // Same, for callers in recompiled code, whose C stack cannot be switched:
    // after ChangeTh the other thread is interpreted until it switches back.
    void handle_vector_from_native(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t vector_addr);

    static constexpr uint32_t kMaxThreads = 8U;
    static constexpr uint32_t kMaxEvents = 64U;
    uint32_t current_thread() const noexcept { return current_thread_; }
    // Interrupt handler structures registered with SysEnqIntRP, newest first.
    // They are recorded only: this runtime does not deliver CPU exceptions.
    const std::vector<uint32_t>& irq_chain(uint32_t priority) const noexcept {
        return irq_chains_[priority & 3U];
    }

    // Handle R3000A SYSCALL instruction ($a0 = function: 1=EnterCrit, 2=ExitCrit, etc.)
    void handle_syscall(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t code);

    // Notify VBlank to update PAD buffer & deliver VBlank events
    void on_vblank(Ps1Runtime& rt);

    uint64_t calls_handled() const noexcept { return calls_handled_; }
    const std::string& console_output() const noexcept { return console_output_; }

    // Save State v2 peripheral serialization: registered events, open BIOS
    // files and pad-polling bookkeeping.
    void save_state(dragon::StateWriter& w) const;
    bool load_state(dragon::StateReader& r);
    // Heap, threads and root counter state, appended after the other
    // peripherals so that older save states still load.
    void save_extended_state(dragon::StateWriter& w) const;
    bool load_extended_state(dragon::StateReader& r);

private:
    struct BiosEvent {
        uint32_t handle = 0;
        uint32_t cls = 0;
        uint32_t spec = 0;
        uint32_t mode = 0;
        uint32_t handler_pc = 0;
        bool open = false;
        bool enabled = false;
        bool delivered = false;
    };

    struct BiosFile {
        int fd = 0;
        bool open = false;
        uint32_t iso_lba = 0;
        uint32_t size = 0;
        uint32_t cursor = 0;
    };

    struct HeapBlock {
        uint32_t offset = 0;
        uint32_t size = 0;
        bool used = false;
    };

    struct Thread {
        bool used = false;
        std::array<uint32_t, 32> gpr{};
        uint32_t pc = 0;
        uint32_t hi = 0;
        uint32_t lo = 0;
        uint32_t sr = 0;
    };

    uint32_t heap_alloc(uint32_t size);
    bool heap_release(uint32_t addr);
    uint32_t heap_block_size(uint32_t addr) const noexcept;
    uint32_t open_thread(uint32_t pc, uint32_t sp, uint32_t gp);
    bool change_thread(Ps1CpuState& cpu, uint32_t handle) noexcept;
    void deliver_event(Ps1Runtime& rt, Ps1CpuState& cpu, BiosEvent& ev);
    void call_guest(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t function);

    void handle_a_table(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t fn);
    void handle_b_table(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t fn);
    void handle_c_table(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t fn);

    std::vector<BiosEvent> events_;
    std::vector<BiosFile> files_;
    uint32_t pad_buf1_addr_ = 0;
    uint32_t pad_buf2_addr_ = 0;
    bool pad_started_ = false;
    uint64_t calls_handled_ = 0;
    std::string console_output_;

    // Heap bookkeeping lives on the host; the guest only sees the addresses.
    uint32_t heap_base_ = 0;
    std::vector<HeapBlock> heap_;
    std::array<Thread, kMaxThreads> threads_{};
    uint32_t current_thread_ = 0;
    std::array<bool, 4> auto_ack_rcnt_{};
    std::array<std::vector<uint32_t>, 4> irq_chains_{};
    bool in_critical_section_ = false;
    uint32_t callback_depth_ = 0;
};

}  // namespace dragon::ps1
