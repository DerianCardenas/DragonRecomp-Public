#include "ps1/bios_hle.h"

#include <algorithm>
#include <cstring>

#include "ps1/interpreter.h"
#include "ps1/runtime.h"

namespace dragon::ps1 {

namespace {

std::string read_ram_cstr(Ps1Bus& bus, uint32_t addr, size_t max_len = 256U) {
    std::string out;
    for (size_t i = 0; i < max_len; ++i) {
        const uint8_t c = bus.read8(addr + static_cast<uint32_t>(i));
        if (c == 0U)
            break;
        out.push_back(static_cast<char>(c));
    }
    return out;
}

// psx-spx "BIOS Event Functions" / "Timer Functions" / "Thread Functions":
// https://psx-spx.consoledev.net/kernelbios/
constexpr uint32_t kEventHandleBase = 0xF1000000U;
constexpr uint32_t kThreadHandleBase = 0xFF000000U;
constexpr uint32_t kFailed = 0xFFFFFFFFU;
constexpr uint32_t kEventModeCallback = 0x1000U;
// Return address planted when the HLE calls into guest code.
constexpr uint32_t kCallbackReturn = 0xBFC00DE0U;
constexpr uint64_t kMaxCallbackInstructions = 200000U;
constexpr uint64_t kMaxThreadInstructions = 4000000U;
constexpr size_t kMaxHeapBlocks = 4096U;
constexpr size_t kMaxIrqChain = 32U;
constexpr uint32_t kRootCounterBase = 0x1F801100U;
constexpr uint32_t kIrqMaskReg = 0x1F801074U;

}  // namespace

Ps1BiosHle::Ps1BiosHle() {
    reset();
}

void Ps1BiosHle::reset() {
    events_.clear();
    files_.clear();
    pad_buf1_addr_ = 0;
    pad_buf2_addr_ = 0;
    pad_started_ = false;
    calls_handled_ = 0;
    console_output_.clear();
    heap_base_ = 0;
    heap_.clear();
    threads_ = {};
    threads_[0].used = true;  // the boot thread
    current_thread_ = 0;
    auto_ack_rcnt_ = {};
    for (auto& chain : irq_chains_)
        chain.clear();
    in_critical_section_ = false;
    callback_depth_ = 0;
}

void Ps1BiosHle::on_vblank(Ps1Runtime& rt) {
    Ps1Bus& bus = rt.bus();
    // Update BIOS PAD buffer if InitPAD + StartPAD was used
    if (pad_started_ && pad_buf1_addr_ != 0U) {
        const uint16_t btns_low = static_cast<uint16_t>(~bus.pad_buttons());
        bus.write8(pad_buf1_addr_ + 0U, 0x00U);  // Status OK
        bus.write8(pad_buf1_addr_ + 1U, 0x41U);  // Digital pad ID
        bus.write8(pad_buf1_addr_ + 2U, static_cast<uint8_t>(btns_low & 0xFFU));
        bus.write8(pad_buf1_addr_ + 3U, static_cast<uint8_t>(btns_low >> 8U));
    }
    // Deliver enabled VBlank events (class 0xF2000003 or RCnt3). Indexed loop:
    // a callback may open or close events.
    for (size_t i = 0; i < events_.size(); ++i) {
        BiosEvent& ev = events_[i];
        if (ev.open && ev.enabled && (ev.cls == 0xF2000003U || ev.cls == 0xF0000001U)) {
            deliver_event(rt, rt.cpu(), ev);
        }
    }
}

void Ps1BiosHle::deliver_event(Ps1Runtime& rt, Ps1CpuState& cpu, BiosEvent& ev) {
    // Mode 0x1000 runs the handler and leaves the event busy; any other mode
    // marks it ready for TestEvent/WaitEvent.
    if (ev.mode == kEventModeCallback && ev.handler_pc != 0U) {
        if (!in_critical_section_) {
            call_guest(rt, cpu, ev.handler_pc);
        }
        return;
    }
    ev.delivered = true;
}

void Ps1BiosHle::call_guest(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t function) {
    if (callback_depth_ >= 4U) {
        return;
    }
    ++callback_depth_;
    const Ps1CpuState saved = cpu;
    cpu.gpr[29] -= 0x40U;  // keep the caller's frame intact
    cpu.gpr[31] = kCallbackReturn;
    cpu.vblank_yield = 0U;
    Ps1Interpreter::run_until_return(rt, cpu, function, kCallbackReturn, kMaxCallbackInstructions);
    const uint64_t cycles = cpu.cycles;
    cpu = saved;
    cpu.cycles = cycles;
    --callback_depth_;
}

uint32_t Ps1BiosHle::heap_alloc(uint32_t size) {
    if (size > 0x00800000U) {
        return 0U;
    }
    size = (std::max(size, 1U) + 3U) & ~3U;
    for (size_t i = 0; i < heap_.size(); ++i) {
        if (heap_[i].used || heap_[i].size < size) {
            continue;
        }
        const uint32_t rest = heap_[i].size - size;
        const uint32_t offset = heap_[i].offset;
        heap_[i].used = true;
        if (rest > 0U && heap_.size() < kMaxHeapBlocks) {
            heap_[i].size = size;
            heap_.insert(heap_.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                         HeapBlock{offset + size, rest, false});
        }
        return heap_base_ + offset;
    }
    return 0U;
}

uint32_t Ps1BiosHle::heap_block_size(uint32_t addr) const noexcept {
    for (const auto& block : heap_) {
        if (block.used && heap_base_ + block.offset == addr) {
            return block.size;
        }
    }
    return 0U;
}

bool Ps1BiosHle::heap_release(uint32_t addr) {
    for (size_t i = 0; i < heap_.size(); ++i) {
        if (!heap_[i].used || heap_base_ + heap_[i].offset != addr) {
            continue;
        }
        heap_[i].used = false;
        if (i + 1U < heap_.size() && !heap_[i + 1U].used) {
            heap_[i].size += heap_[i + 1U].size;
            heap_.erase(heap_.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        }
        if (i > 0U && !heap_[i - 1U].used) {
            heap_[i - 1U].size += heap_[i].size;
            heap_.erase(heap_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        return true;
    }
    return false;
}

uint32_t Ps1BiosHle::open_thread(uint32_t pc, uint32_t sp, uint32_t gp) {
    for (uint32_t i = 0; i < kMaxThreads; ++i) {
        Thread& t = threads_[i];
        if (t.used) {
            continue;
        }
        t = Thread{};
        t.used = true;
        t.pc = pc;
        t.gpr[28] = gp;
        t.gpr[29] = sp;
        t.gpr[30] = sp;
        t.sr = 0x0401U;
        return kThreadHandleBase + i;
    }
    return kFailed;
}

bool Ps1BiosHle::change_thread(Ps1CpuState& cpu, uint32_t handle) noexcept {
    const uint32_t next = handle - kThreadHandleBase;
    if (next >= kMaxThreads || !threads_[next].used) {
        return false;
    }
    if (next == current_thread_) {
        return true;
    }
    Thread& old = threads_[current_thread_];
    for (size_t i = 0; i < 32U; ++i)
        old.gpr[i] = cpu.gpr[i];
    old.gpr[2] = 1U;  // ChangeTh's return value when this thread resumes
    old.pc = cpu.pc;
    old.hi = cpu.hi;
    old.lo = cpu.lo;
    old.sr = cpu.cop0[12];

    const Thread& t = threads_[next];
    for (size_t i = 0; i < 32U; ++i)
        cpu.gpr[i] = t.gpr[i];
    cpu.pc = t.pc;
    cpu.npc = t.pc + 4U;
    cpu.hi = t.hi;
    cpu.lo = t.lo;
    cpu.cop0[12] = t.sr;
    current_thread_ = next;
    return true;
}

void Ps1BiosHle::handle_syscall(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t code) {
    (void)rt;
    (void)code;
    ++calls_handled_;
    const uint32_t fn = cpu.gpr[4];  // $a0
    switch (fn) {
        case 1U:  // EnterCriticalSection: disable interrupts in COP0 SR, return old state
            in_critical_section_ = true;
            cpu.gpr[2] = ((cpu.cop0[12] & 0x0401U) == 0x0401U) ? 1U : 0U;
            cpu.cop0[12] &= ~0x0401U;
            break;
        case 2U:  // ExitCriticalSection: re-enable interrupts
            in_critical_section_ = false;
            cpu.cop0[12] |= 0x0401U;
            cpu.gpr[2] = 0U;
            break;
        default:
            cpu.gpr[2] = 0U;
            break;
    }
}

void Ps1BiosHle::handle_vector(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t vector_addr) {
    ++calls_handled_;
    const uint32_t vec = vector_addr & 0x1FFFFFFFU;
    const uint32_t fn = cpu.gpr[9] & 0xFFU;  // $t1 holds BIOS function index
    cpu.pc = cpu.gpr[31];
    cpu.npc = cpu.pc + 4U;
    if (vec == 0x000000A0U)
        handle_a_table(rt, cpu, fn);
    else if (vec == 0x000000B0U)
        handle_b_table(rt, cpu, fn);
    else if (vec == 0x000000C0U)
        handle_c_table(rt, cpu, fn);
}

void Ps1BiosHle::handle_vector_from_native(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t vector_addr) {
    const uint32_t caller = current_thread_;
    handle_vector(rt, cpu, vector_addr);
    uint64_t executed = 0;
    while (current_thread_ != caller && !cpu.halted && executed < kMaxThreadInstructions) {
        cpu.vblank_yield = 0U;
        Ps1Interpreter::step(rt, cpu);
        ++executed;
    }
}

void Ps1BiosHle::handle_a_table(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t fn) {
    Ps1Bus& bus = rt.bus();
    const uint32_t a0 = cpu.gpr[4];
    const uint32_t a1 = cpu.gpr[5];
    const uint32_t a2 = cpu.gpr[6];
    uint32_t& v0 = cpu.gpr[2];

    switch (fn) {
        case 0x00: {  // FileOpen(name, mode)
            std::string name = read_ram_cstr(bus, a0);
            const auto colon = name.find(':');
            if (colon != std::string::npos)
                name = name.substr(colon + 1U);
            const Ps1IsoEntry* ent = rt.image().find_iso_entry(name);
            if (!ent || ent->is_dir) {
                v0 = 0xFFFFFFFFU;
                return;
            }
            BiosFile bf{};
            bf.fd = static_cast<int>(files_.size()) + 3;
            bf.open = true;
            bf.iso_lba = ent->lba;
            bf.size = ent->size;
            bf.cursor = 0U;
            files_.push_back(bf);
            v0 = static_cast<uint32_t>(bf.fd);
            return;
        }
        case 0x01: {  // FileSeek(fd, offset, seektype)
            for (auto& f : files_) {
                if (f.fd == static_cast<int>(a0) && f.open) {
                    int64_t next = static_cast<int64_t>(f.cursor);
                    const int64_t off = static_cast<int32_t>(a1);
                    if (a2 == 0U)
                        next = off;
                    else if (a2 == 1U)
                        next += off;
                    else if (a2 == 2U)
                        next = static_cast<int64_t>(f.size) + off;
                    f.cursor = static_cast<uint32_t>(std::clamp<int64_t>(next, 0, f.size));
                    v0 = f.cursor;
                    return;
                }
            }
            v0 = 0xFFFFFFFFU;
            return;
        }
        case 0x02: {  // FileRead(fd, dst, len)
            for (auto& f : files_) {
                if (f.fd == static_cast<int>(a0) && f.open) {
                    const uint32_t avail = (f.cursor < f.size) ? (f.size - f.cursor) : 0U;
                    const uint32_t n = std::min(avail, a2);
                    if (n > 0U) {
                        Ps1IsoEntry tmp{"", f.iso_lba, f.size, false};
                        std::vector<uint8_t> buf(n);
                        if (rt.image().read_disc_file(tmp, f.cursor, buf.data(), n)) {
                            for (uint32_t i = 0; i < n; ++i)
                                bus.write8(a1 + i, buf[i]);
                            f.cursor += n;
                            v0 = n;
                            return;
                        }
                    }
                    v0 = 0U;
                    return;
                }
            }
            v0 = 0xFFFFFFFFU;
            return;
        }
        case 0x04: {  // FileClose(fd)
            for (auto& f : files_) {
                if (f.fd == static_cast<int>(a0) && f.open) {
                    f.open = false;
                    v0 = a0;
                    return;
                }
            }
            v0 = 0xFFFFFFFFU;
            return;
        }
        case 0x17: {  // strcmp(s1, s2)
            const std::string s1 = read_ram_cstr(bus, a0);
            const std::string s2 = read_ram_cstr(bus, a1);
            const int cmp = s1.compare(s2);
            v0 = static_cast<uint32_t>((cmp < 0) ? -1 : (cmp > 0 ? 1 : 0));
            return;
        }
        case 0x1B: {  // strlen(s)
            v0 = static_cast<uint32_t>(read_ram_cstr(bus, a0, 4096U).size());
            return;
        }
        case 0x2A: {  // memcpy(dst, src, len)
            for (uint32_t i = 0; i < a2; ++i)
                bus.write8(a0 + i, bus.read8(a1 + i));
            v0 = a0;
            return;
        }
        case 0x2B: {  // memset(dst, fill, len)
            for (uint32_t i = 0; i < a2; ++i)
                bus.write8(a0 + i, static_cast<uint8_t>(a1 & 0xFFU));
            v0 = a0;
            return;
        }
        case 0x33:  // malloc(size)
            v0 = heap_alloc(a0);
            return;
        case 0x34:  // free(ptr)
            heap_release(a0);
            v0 = 0U;
            return;
        case 0x37: {  // calloc(count, size)
            const uint64_t total = uint64_t{a0} * a1;
            v0 = (total <= 0x00800000U) ? heap_alloc(static_cast<uint32_t>(total)) : 0U;
            for (uint32_t i = 0; v0 != 0U && i < total; ++i)
                bus.write8(v0 + i, 0U);
            return;
        }
        case 0x38: {  // realloc(ptr, size)
            if (a0 == 0U) {
                v0 = heap_alloc(a1);
                return;
            }
            const uint32_t old_size = heap_block_size(a0);
            if (old_size == 0U) {
                v0 = 0U;
                return;
            }
            if (a1 == 0U) {
                heap_release(a0);
                v0 = 0U;
                return;
            }
            const uint32_t moved = heap_alloc(a1);
            for (uint32_t i = 0; moved != 0U && i < std::min(old_size, a1); ++i)
                bus.write8(moved + i, bus.read8(a0 + i));
            if (moved != 0U)
                heap_release(a0);
            v0 = moved;
            return;
        }
        case 0x39:  // InitHeap(addr, size)
            heap_base_ = (a0 + 3U) & ~3U;
            heap_.clear();
            if (a1 >= 4U && a1 <= 0x00800000U)
                heap_.push_back(HeapBlock{0U, a1 & ~3U, false});
            v0 = 0U;
            return;
        case 0x3C: {  // putchar(c)
            console_output_.push_back(static_cast<char>(a0 & 0xFFU));
            v0 = a0 & 0xFFU;
            return;
        }
        case 0x3F: {  // printf(fmt, ...)
            console_output_ += read_ram_cstr(bus, a0, 256U);
            v0 = 0U;
            return;
        }
        case 0x44:  // FlushCache
        case 0x54:  // CdInit
        case 0x70:  // _bu_init
        case 0x71:  // CdInit
        case 0x72:  // CdRemove
            v0 = 1U;
            return;
        default:
            v0 = 0U;
            return;
    }
}

void Ps1BiosHle::handle_b_table(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t fn) {
    const uint32_t a0 = cpu.gpr[4];
    const uint32_t a1 = cpu.gpr[5];
    const uint32_t a2 = cpu.gpr[6];
    const uint32_t a3 = cpu.gpr[7];
    uint32_t& v0 = cpu.gpr[2];

    switch (fn) {
        case 0x02: {  // init_timer(t, reload, flags)
            if (a0 > 2U) {
                v0 = 0U;
                return;
            }
            uint32_t mode = (a2 & 0x0010U) != 0U ? 0x0049U : 0x0048U;
            if ((a2 & 0x0001U) == 0U)
                mode |= 0x0100U;
            if ((a2 & 0x1000U) != 0U)
                mode |= 0x0010U;
            rt.bus().write32(kRootCounterBase + a0 * 16U + 8U, a1 & 0xFFFFU);
            rt.bus().write32(kRootCounterBase + a0 * 16U + 4U, mode);
            v0 = 1U;
            return;
        }
        case 0x03:  // get_timer(t)
            v0 = (a0 <= 2U) ? (rt.bus().read32(kRootCounterBase + a0 * 16U) & 0xFFFFU) : 0U;
            return;
        case 0x04:    // enable_timer_irq(t), t=3 is vblank
        case 0x05: {  // disable_timer_irq(t)
            if (a0 <= 3U) {
                const uint32_t bit = (a0 == 3U) ? 1U : (0x10U << a0);
                const uint32_t mask = rt.bus().i_mask();
                rt.bus().write32(kIrqMaskReg, (fn == 0x04U) ? (mask | bit) : (mask & ~bit));
            }
            v0 = (fn == 0x05U || a0 <= 2U) ? 1U : 0U;
            return;
        }
        case 0x06:  // restart_timer(t)
            if (a0 <= 2U)
                rt.bus().write32(kRootCounterBase + a0 * 16U, 0U);
            v0 = (a0 <= 2U) ? 1U : 0U;
            return;
        case 0x07: {  // DeliverEvent(class, spec)
            for (size_t i = 0; i < events_.size(); ++i) {
                BiosEvent& ev = events_[i];
                if (ev.open && ev.enabled && ev.cls == a0 && ev.spec == a1)
                    deliver_event(rt, cpu, ev);
            }
            v0 = 0U;
            return;
        }
        case 0x0E:  // OpenTh(pc, sp, gp)
            v0 = open_thread(a0, a1, a2);
            return;
        case 0x0F: {  // CloseTh(handle)
            const uint32_t slot = a0 - kThreadHandleBase;
            if (slot < kMaxThreads && slot != current_thread_)
                threads_[slot].used = false;
            v0 = 1U;
            return;
        }
        case 0x10:  // ChangeTh(handle)
            v0 = 1U;
            if (!change_thread(cpu, a0))
                v0 = 0U;
            return;
        case 0x20: {  // UnDeliverEvent(class, spec)
            for (auto& ev : events_) {
                if (ev.open && ev.cls == a0 && ev.spec == a1)
                    ev.delivered = false;
            }
            v0 = 0U;
            return;
        }
        case 0x08: {  // OpenEvent(class, spec, mode, func)
            size_t slot = 0;
            while (slot < events_.size() && events_[slot].open)
                ++slot;
            if (slot >= kMaxEvents) {
                v0 = kFailed;
                return;
            }
            BiosEvent ev{};
            ev.handle = kEventHandleBase + static_cast<uint32_t>(slot);
            ev.cls = a0;
            ev.spec = a1;
            ev.mode = a2;
            ev.handler_pc = a3;
            ev.open = true;
            ev.enabled = false;
            ev.delivered = false;
            if (slot == events_.size())
                events_.push_back(ev);
            else
                events_[slot] = ev;
            v0 = ev.handle;
            return;
        }
        case 0x09: {  // CloseEvent(handle)
            for (auto& ev : events_)
                if (ev.handle == a0)
                    ev.open = false;
            v0 = 1U;
            return;
        }
        case 0x0A: {  // WaitEvent(handle)
            for (auto& ev : events_) {
                if (ev.handle == a0 && ev.open) {
                    if (ev.delivered) {
                        ev.delivered = false;
                        v0 = 1U;
                        return;
                    }
                    cpu.vblank_yield = 1U;
                    v0 = 1U;
                    return;
                }
            }
            v0 = 1U;
            return;
        }
        case 0x0B: {  // TestEvent(handle)
            for (auto& ev : events_) {
                if (ev.handle == a0 && ev.open && ev.delivered) {
                    ev.delivered = false;
                    v0 = 1U;
                    return;
                }
            }
            v0 = 0U;
            return;
        }
        case 0x0C: {  // EnableEvent(handle)
            for (auto& ev : events_)
                if (ev.handle == a0 && ev.open)
                    ev.enabled = true;
            v0 = 1U;
            return;
        }
        case 0x0D: {  // DisableEvent(handle)
            for (auto& ev : events_)
                if (ev.handle == a0 && ev.open)
                    ev.enabled = false;
            v0 = 1U;
            return;
        }
        case 0x12:  // InitPAD(buf1, siz1, buf2, siz2)
            pad_buf1_addr_ = a0;
            pad_buf2_addr_ = a2;
            v0 = 1U;
            return;
        case 0x13:  // StartPAD()
            pad_started_ = true;
            v0 = 1U;
            return;
        case 0x14:  // StopPAD()
            pad_started_ = false;
            v0 = 0U;
            return;
        case 0x17:  // ReturnFromException
            cpu.cop0[12] = (cpu.cop0[12] & ~0x0FU) | ((cpu.cop0[12] >> 2U) & 0x0FU);
            v0 = 0U;
            return;
        case 0x32:  // FileOpen -> forward to A(0x00)
            handle_a_table(rt, cpu, 0x00U);
            return;
        case 0x33:  // FileSeek -> forward to A(0x01)
            handle_a_table(rt, cpu, 0x01U);
            return;
        case 0x34:  // FileRead -> forward to A(0x02)
            handle_a_table(rt, cpu, 0x02U);
            return;
        case 0x36:  // FileClose -> forward to A(0x04)
            handle_a_table(rt, cpu, 0x04U);
            return;
        case 0x3D:  // putchar
            handle_a_table(rt, cpu, 0x3CU);
            return;
        case 0x5B:  // ChangeClearPAD
            v0 = 0U;
            return;
        default:
            v0 = 0U;
            return;
    }
}

void Ps1BiosHle::handle_c_table(Ps1Runtime& rt, Ps1CpuState& cpu, uint32_t fn) {
    (void)rt;
    const uint32_t a0 = cpu.gpr[4];
    const uint32_t a1 = cpu.gpr[5];
    uint32_t& v0 = cpu.gpr[2];
    v0 = 0U;

    switch (fn) {
        case 0x02: {  // SysEnqIntRP(priority, struct): insert at the head of the chain
            auto& chain = irq_chains_[a0 & 3U];
            if (chain.size() < kMaxIrqChain)
                chain.insert(chain.begin(), a1);
            return;
        }
        case 0x03: {  // SysDeqIntRP(priority, struct)
            auto& chain = irq_chains_[a0 & 3U];
            const auto it = std::find(chain.begin(), chain.end(), a1);
            if (it != chain.end()) {
                chain.erase(it);
                v0 = a1;
            }
            return;
        }
        case 0x0A:  // ChangeClearRCnt(t, flag): returns the previous flag
            if (a0 < auto_ack_rcnt_.size()) {
                v0 = auto_ack_rcnt_[a0] ? 1U : 0U;
                auto_ack_rcnt_[a0] = a1 != 0U;
            }
            return;
        default:
            // Kernel setup calls (InitDefInt, SysInitMemory, handler installation)
            // have nothing to do under HLE.
            return;
    }
}

void Ps1BiosHle::save_state(dragon::StateWriter& w) const {
    w.write_u32(static_cast<uint32_t>(events_.size()));
    for (const auto& e : events_) {
        w.write_u32(e.handle);
        w.write_u32(e.cls);
        w.write_u32(e.spec);
        w.write_u32(e.mode);
        w.write_u32(e.handler_pc);
        w.write_bool(e.open);
        w.write_bool(e.enabled);
        w.write_bool(e.delivered);
    }

    w.write_u32(static_cast<uint32_t>(files_.size()));
    for (const auto& f : files_) {
        w.write_i32(f.fd);
        w.write_bool(f.open);
        w.write_u32(f.iso_lba);
        w.write_u32(f.size);
        w.write_u32(f.cursor);
    }

    w.write_u32(pad_buf1_addr_);
    w.write_u32(pad_buf2_addr_);
    w.write_bool(pad_started_);
    w.write_u64(calls_handled_);
    w.write_string(console_output_);
}

void Ps1BiosHle::save_extended_state(dragon::StateWriter& w) const {
    w.write_u32(heap_base_);
    w.write_u32(static_cast<uint32_t>(heap_.size()));
    for (const auto& b : heap_) {
        w.write_u32(b.offset);
        w.write_u32(b.size);
        w.write_bool(b.used);
    }
    w.write_u32(current_thread_);
    for (const auto& t : threads_) {
        w.write_bool(t.used);
        for (uint32_t r : t.gpr)
            w.write_u32(r);
        w.write_u32(t.pc);
        w.write_u32(t.hi);
        w.write_u32(t.lo);
        w.write_u32(t.sr);
    }
    for (bool flag : auto_ack_rcnt_)
        w.write_bool(flag);
    for (const auto& chain : irq_chains_) {
        w.write_u32(static_cast<uint32_t>(chain.size()));
        for (uint32_t entry : chain)
            w.write_u32(entry);
    }
    w.write_bool(in_critical_section_);
}

bool Ps1BiosHle::load_extended_state(dragon::StateReader& r) {
    uint32_t heap_base = 0, heap_count = 0;
    if (!r.read_u32(heap_base) || !r.read_u32(heap_count) || heap_count > kMaxHeapBlocks)
        return false;
    std::vector<HeapBlock> heap(heap_count);
    for (auto& b : heap) {
        if (!r.read_u32(b.offset) || !r.read_u32(b.size) || !r.read_bool(b.used))
            return false;
    }
    uint32_t current = 0;
    if (!r.read_u32(current) || current >= kMaxThreads)
        return false;
    std::array<Thread, kMaxThreads> threads{};
    for (auto& t : threads) {
        if (!r.read_bool(t.used))
            return false;
        for (auto& reg : t.gpr) {
            if (!r.read_u32(reg))
                return false;
        }
        if (!r.read_u32(t.pc) || !r.read_u32(t.hi) || !r.read_u32(t.lo) || !r.read_u32(t.sr))
            return false;
    }
    std::array<bool, 4> flags{};
    for (auto& flag : flags) {
        if (!r.read_bool(flag))
            return false;
    }
    std::array<std::vector<uint32_t>, 4> chains{};
    for (auto& chain : chains) {
        uint32_t count = 0;
        if (!r.read_u32(count) || count > kMaxIrqChain)
            return false;
        chain.resize(count);
        for (auto& entry : chain) {
            if (!r.read_u32(entry))
                return false;
        }
    }
    bool in_critical = false;
    if (!r.read_bool(in_critical))
        return false;

    heap_base_ = heap_base;
    heap_ = std::move(heap);
    current_thread_ = current;
    threads_ = threads;
    auto_ack_rcnt_ = flags;
    irq_chains_ = std::move(chains);
    in_critical_section_ = in_critical;
    return true;
}

bool Ps1BiosHle::load_state(dragon::StateReader& r) {
    uint32_t event_count = 0;
    if (!r.read_u32(event_count))
        return false;
    std::vector<BiosEvent> events;
    events.reserve(event_count);
    for (uint32_t i = 0; i < event_count; ++i) {
        BiosEvent e{};
        if (!r.read_u32(e.handle) || !r.read_u32(e.cls) || !r.read_u32(e.spec) ||
            !r.read_u32(e.mode) || !r.read_u32(e.handler_pc) || !r.read_bool(e.open) ||
            !r.read_bool(e.enabled) || !r.read_bool(e.delivered))
            return false;
        events.push_back(e);
    }

    uint32_t file_count = 0;
    if (!r.read_u32(file_count))
        return false;
    std::vector<BiosFile> files;
    files.reserve(file_count);
    for (uint32_t i = 0; i < file_count; ++i) {
        BiosFile f{};
        if (!r.read_i32(f.fd) || !r.read_bool(f.open) || !r.read_u32(f.iso_lba) ||
            !r.read_u32(f.size) || !r.read_u32(f.cursor))
            return false;
        files.push_back(f);
    }

    uint32_t pad_buf1_addr = 0, pad_buf2_addr = 0;
    bool pad_started = false;
    uint64_t calls_handled = 0;
    std::string console_output;
    if (!r.read_u32(pad_buf1_addr) || !r.read_u32(pad_buf2_addr) || !r.read_bool(pad_started) ||
        !r.read_u64(calls_handled) || !r.read_string(console_output))
        return false;

    events_ = std::move(events);
    files_ = std::move(files);
    pad_buf1_addr_ = pad_buf1_addr;
    pad_buf2_addr_ = pad_buf2_addr;
    pad_started_ = pad_started;
    calls_handled_ = calls_handled;
    console_output_ = std::move(console_output);
    return true;
}

}  // namespace dragon::ps1
