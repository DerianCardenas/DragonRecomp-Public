#include "psp/hle.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "dragon/log.h"
#include "psp/runtime.h"

namespace dragon::psp {

namespace {

struct NidEntry {
    uint32_t nid;
    const char* name;
};

constexpr NidEntry kKnownNids[] = {
    // ThreadManForUser
    {0x446D8DE6U, "sceKernelCreateThread"},
    {0xF475845DU, "sceKernelStartThread"},
    {0xAA73C935U, "sceKernelExitThread"},
    {0x809CE29BU, "sceKernelExitDeleteThread"},
    {0x9FA03CD3U, "sceKernelDeleteThread"},
    {0x9ACE131EU, "sceKernelSleepThread"},
    {0x82826F70U, "sceKernelSleepThreadCB"},
    {0xD59EAD2FU, "sceKernelWakeupThread"},
    {0xCEADEB47U, "sceKernelDelayThread"},
    {0x68DA9E36U, "sceKernelDelayThreadCB"},
    {0x293B45B8U, "sceKernelGetThreadId"},
    {0x912354A7U, "sceKernelRotateThreadReadyQueue"},
    {0xE81CAF8FU, "sceKernelCreateCallback"},
    {0x349D6D6CU, "sceKernelCheckCallback"},
    {0xEDBA5844U, "sceKernelDeleteCallback"},
    {0x6652B8CAU, "sceKernelSetAlarm"},
    {0x7E65B999U, "sceKernelCancelAlarm"},
    {0xD6DA4BA1U, "sceKernelCreateSema"},
    {0x28B6489CU, "sceKernelDeleteSema"},
    {0x3F53E640U, "sceKernelSignalSema"},
    {0x4E3A1105U, "sceKernelWaitSema"},
    {0x6D212BACU, "sceKernelWaitSemaCB"},
    {0x58B1F937U, "sceKernelPollSema"},
    {0x55C20A00U, "sceKernelCreateEventFlag"},
    {0xEF9E4C70U, "sceKernelDeleteEventFlag"},
    {0x1FB15A32U, "sceKernelSetEventFlag"},
    {0x812346E4U, "sceKernelClearEventFlag"},
    {0x402FCF22U, "sceKernelWaitEventFlag"},
    {0x328C546AU, "sceKernelWaitEventFlagCB"},
    {0x30FD48F0U, "sceKernelPollEventFlag"},
    {0x369ED59DU, "sceKernelGetSystemTimeLow"},
    {0x82BC5777U, "sceKernelGetSystemTimeWide"},
    {0xDB738F35U, "sceKernelGetSystemTime"},
    {0x110DEC9AU, "sceKernelUSec2SysClock"},
    {0xC8CD158CU, "sceKernelUSec2SysClockWide"},
    {0xBA6B92E2U, "sceKernelSysClock2USec"},
    {0x71BC9871U, "sceKernelChangeThreadPriority"},
    {0xEA748E31U, "sceKernelChangeCurrentThreadAttr"},
    {0x17C1684EU, "sceKernelReferThreadStatus"},
    {0xC07BB470U, "sceKernelCreateFpl"},
    {0xD979E9BFU, "sceKernelAllocateFpl"},
    {0x623AE665U, "sceKernelTryAllocateFpl"},
    {0xF6414A71U, "sceKernelFreeFpl"},
    {0xED1410E0U, "sceKernelDeleteFpl"},
    {0xB7D098C6U, "sceKernelCreateMutex"},
    {0xB011B11FU, "sceKernelLockMutex"},
    {0x6B30100FU, "sceKernelUnlockMutex"},
    {0xF8170FBEU, "sceKernelDeleteMutex"},
    {0x19CFF145U, "sceKernelCreateLwMutex"},
    {0xBEA46419U, "sceKernelLockLwMutex"},
    {0x15B6446BU, "sceKernelUnlockLwMutex"},
    {0x60107536U, "sceKernelDeleteLwMutex"},
    {0x20FFF560U, "sceKernelCreateVTimer"},
    {0x328F9E52U, "sceKernelDeleteVTimer"},
    {0xC68D9437U, "sceKernelStartVTimer"},
    {0xD0AEEE87U, "sceKernelStopVTimer"},
    {0x034A921FU, "sceKernelGetVTimerTime"},
    {0xC0B3FFD2U, "sceKernelGetVTimerTimeWide"},
    {0xB3A59970U, "sceKernelGetVTimerBase"},
    {0xB7C18B77U, "sceKernelGetVTimerBaseWide"},
    // LoadExecForUser
    {0x05572A5FU, "sceKernelExitGame"},
    {0x4AC57943U, "sceKernelRegisterExitCallback"},
    {0xBD2F1094U, "sceKernelLoadExec"},
    // SysMemUserForUser
    {0x237DBD4FU, "sceKernelAllocPartitionMemory"},
    {0xB6D61D02U, "sceKernelFreePartitionMemory"},
    {0x9D9A5BA1U, "sceKernelGetBlockHeadAddr"},
    {0xA291F107U, "sceKernelMaxFreeMemSize"},
    {0xF919F628U, "sceKernelTotalFreeMemSize"},
    {0x7591C7DBU, "sceKernelSetCompiledSdkVersion"},
    {0x358CA1BBU, "sceKernelSetCompiledSdkVersion606"},
    {0xF77D77CBU, "sceKernelSetCompilerVersion"},
    {0x3FC9AE6AU, "sceKernelDevkitVersion"},
    // Kernel_Library
    {0x092968F4U, "sceKernelCpuSuspendIntr"},
    {0x5F10D406U, "sceKernelCpuResumeIntr"},
    {0x1FC64E09U, "sceKernelLockLwMutexCB"},
    {0xA089ECA4U, "sceKernelMemset"},
    // sceDisplay
    {0x0E20F177U, "sceDisplaySetMode"},
    {0xDEA197D4U, "sceDisplayGetMode"},
    {0x289D82FEU, "sceDisplaySetFrameBuf"},
    {0xEEDA2E54U, "sceDisplayGetFrameBuf"},
    {0x36CDFADEU, "sceDisplayWaitVblank"},
    {0x8EB9EC49U, "sceDisplayWaitVblankCB"},
    {0x984C27E7U, "sceDisplayWaitVblankStart"},
    {0x46F186C3U, "sceDisplayWaitVblankStartCB"},
    {0x9C6EAAD7U, "sceDisplayGetVcount"},
    {0x4D4E10ECU, "sceDisplayIsVblank"},
    {0x773DD3A3U, "sceDisplayGetCurrentHcount"},
    // sceCtrl
    {0x6A2774F3U, "sceCtrlSetSamplingCycle"},
    {0x02BAAD91U, "sceCtrlGetSamplingCycle"},
    {0x1F4011E6U, "sceCtrlSetSamplingMode"},
    {0xDA6B76A1U, "sceCtrlGetSamplingMode"},
    {0x1F803938U, "sceCtrlReadBufferPositive"},
    {0x60B81F86U, "sceCtrlReadBufferNegative"},
    {0x3A622550U, "sceCtrlPeekBufferPositive"},
    {0xC152080AU, "sceCtrlPeekBufferNegative"},
    {0x0B588501U, "sceCtrlReadLatch"},
    {0xB1D0E5CDU, "sceCtrlPeekLatch"},
    // sceGe_user
    {0x1F6752ADU, "sceGeEdramGetSize"},
    {0xE47E40E4U, "sceGeEdramGetAddr"},
    {0x67B01D8EU, "sceGeGetList"},
    {0xAB49E76AU, "sceGeListEnQueue"},
    {0x1C0D95A6U, "sceGeListEnQueueHead"},
    {0x5FB86AB0U, "sceGeListDeQueue"},
    {0xE0D68148U, "sceGeListUpdateStallAddr"},
    {0x03444EB4U, "sceGeListSync"},
    {0xB287BD61U, "sceGeDrawSync"},
    {0xA4FC06A4U, "sceGeSetCallback"},
    {0x05DB22CEU, "sceGeUnsetCallback"},
    {0x438A385AU, "sceGeSaveContext"},
    {0x0BF608FBU, "sceGeRestoreContext"},
    // sceAudio
    {0x5EC81C55U, "sceAudioChReserve"},
    {0x6FC46853U, "sceAudioChRelease"},
    {0x8C1009B2U, "sceAudioOutput"},
    {0x136CAF51U, "sceAudioOutputBlocking"},
    {0xE2D56B2DU, "sceAudioOutputPanned"},
    {0x13F592BCU, "sceAudioOutputPannedBlocking"},
    {0xCB2E439EU, "sceAudioSetChannelDataLen"},
    {0x95FD0C2DU, "sceAudioChangeChannelConfig"},
    {0xB7E1D8E7U, "sceAudioChangeChannelVolume"},
    {0xE9D97901U, "sceAudioGetChannelRestLen"},
    {0xB011922FU, "sceAudioGetChannelRestLength"},
    {0x01562BA3U, "sceAudioOutput2Reserve"},
    {0x43196845U, "sceAudioOutput2Release"},
    {0x2D53F36EU, "sceAudioOutput2OutputBlocking"},
    {0x63F2889CU, "sceAudioOutput2ChangeLength"},
    {0x647CEF33U, "sceAudioOutput2GetRestSample"},
    {0x38553111U, "sceAudioSRCChReserve"},
    {0x5C37C0AEU, "sceAudioSRCChRelease"},
    {0xE0727056U, "sceAudioSRCOutputBlocking"},
    // IoFileMgrForUser
    {0x109F50BCU, "sceIoOpen"},
    {0x89AA9906U, "sceIoOpenAsync"},
    {0x810C4BC3U, "sceIoClose"},
    {0xFF5940B6U, "sceIoCloseAsync"},
    {0x6A638D83U, "sceIoRead"},
    {0xA0B5A7C2U, "sceIoReadAsync"},
    {0x42EC03ACU, "sceIoWrite"},
    {0x0FACAB19U, "sceIoWriteAsync"},
    {0x27EB27B8U, "sceIoLseek"},
    {0x71B19E77U, "sceIoLseekAsync"},
    {0x68963324U, "sceIoLseek32"},
    {0x1B385D8FU, "sceIoLseek32Async"},
    {0xE23EEC33U, "sceIoWaitAsync"},
    {0x35DBD746U, "sceIoWaitAsyncCB"},
    {0x3251EA56U, "sceIoPollAsync"},
    {0xA12A0514U, "sceIoSetAsyncCallback"},
    {0xB293727FU, "sceIoChangeAsyncPriority"},
    {0xACE946E8U, "sceIoGetstat"},
    {0x55F4717DU, "sceIoChdir"},
    {0xB29DDF9CU, "sceIoDopen"},
    {0xE3EB004CU, "sceIoDread"},
    {0xEB092469U, "sceIoDclose"},
    {0x06A70004U, "sceIoMkdir"},
    {0xF27A9C51U, "sceIoRemove"},
    {0x1117C65FU, "sceIoRmdir"},
    {0x54F5FB11U, "sceIoDevctl"},
    // UtilsForUser
    {0x79D1C3FAU, "sceKernelDcacheWritebackAll"},
    {0x3EE30821U, "sceKernelDcacheWritebackRange"},
    {0xB435DEC5U, "sceKernelDcacheWritebackInvalidateAll"},
    {0x34B9FA9EU, "sceKernelDcacheWritebackInvalidateRange"},
    {0xBFA98062U, "sceKernelDcacheInvalidateRange"},
    {0x920F104AU, "sceKernelIcacheInvalidateAll"},
    {0xC2DF770EU, "sceKernelIcacheInvalidateRange"},
    {0x27CC57F0U, "sceKernelLibcTime"},
    {0x91E4F6A7U, "sceKernelLibcClock"},
    {0x71EC4271U, "sceKernelLibcGettimeofday"},
    // sceRtc
    {0x3F7AD767U, "sceRtcGetCurrentTick"},
    {0xC41C2853U, "sceRtcGetTickResolution"},
    {0x4CFA57B0U, "sceRtcGetCurrentClock"},
    {0xE7C27D1BU, "sceRtcGetCurrentClockLocalTime"},
    {0x7ED29E40U, "sceRtcSetTick"},
    {0x6FF40ACCU, "sceRtcGetTick"},
    // scePower
    {0x2085D15DU, "scePowerGetBatteryLifePercent"},
    {0x0AFD0D8BU, "scePowerIsBatteryExist"},
    {0x87440F5EU, "scePowerIsPowerOnline"},
    {0x737486F2U, "scePowerSetClockFrequency"},
    {0xFEE03A2FU, "scePowerGetCpuClockFrequency"},
    {0x478FE6F5U, "scePowerGetBusClockFrequency"},
    {0x04B7766EU, "scePowerRegisterCallback"},
    {0xEFD3C963U, "scePowerTick"},
    // sceUmdUser
    {0x46EBB729U, "sceUmdCheckMedium"},
    {0xC6183D47U, "sceUmdActivate"},
    {0xE83742BAU, "sceUmdDeactivate"},
    {0x8EF08FCEU, "sceUmdWaitDriveStat"},
    {0x56202973U, "sceUmdWaitDriveStatWithTimer"},
    {0x4A9E5E29U, "sceUmdWaitDriveStatCB"},
    {0x6B4A146CU, "sceUmdGetDriveStat"},
    {0xAEE7404DU, "sceUmdRegisterUMDCallBack"},
    {0xBD2BDE07U, "sceUmdUnRegisterUMDCallBack"},
    {0x20628E6FU, "sceUmdGetErrorStat"},
    // sceUtility
    {0xA5DA2406U, "sceUtilityGetSystemParamInt"},
    {0x34B78343U, "sceUtilityGetSystemParamString"},
    {0x2A2B3DE0U, "sceUtilityLoadModule"},
    {0xE49BFE92U, "sceUtilityUnloadModule"},
    {0xC629AF26U, "sceUtilityLoadAvModule"},
    {0x50C4CD57U, "sceUtilitySavedataInitStart"},
    {0x9790B33CU, "sceUtilitySavedataShutdownStart"},
    {0xD4B95FFBU, "sceUtilitySavedataUpdate"},
    {0x8874DBE0U, "sceUtilitySavedataGetStatus"},
    {0x2AD8E239U, "sceUtilityMsgDialogInitStart"},
    {0x67AF3428U, "sceUtilityMsgDialogShutdownStart"},
    {0x95FC253BU, "sceUtilityMsgDialogUpdate"},
    {0x9A1C91D7U, "sceUtilityMsgDialogGetStatus"},
    {0x4928BD96U, "sceUtilityMsgDialogAbort"},
    // ModuleMgrForUser
    {0x977DE386U, "sceKernelLoadModule"},
    {0xB7F46618U, "sceKernelLoadModuleByID"},
    {0x50F0C1ECU, "sceKernelStartModule"},
    {0xD1FF982AU, "sceKernelStopModule"},
    {0x2E0911AAU, "sceKernelUnloadModule"},
    {0xCC1D3699U, "sceKernelStopUnloadSelfModule"},
    {0xD675EBB8U, "sceKernelSelfStopUnloadModule"},
    // InterruptManager
    {0xCA04A2B9U, "sceKernelRegisterSubIntrHandler"},
    {0xD61E6961U, "sceKernelReleaseSubIntrHandler"},
    {0xFB8E22ECU, "sceKernelEnableSubIntr"},
    {0x8A389411U, "sceKernelDisableSubIntr"},
    // StdioForUser
    {0x172D316EU, "sceKernelStdin"},
    {0xA6BAB2E9U, "sceKernelStdout"},
    {0xF78BA90AU, "sceKernelStderr"},
};

constexpr uint32_t kPspErrnoNotFound = 0x80010002U;
constexpr uint32_t kPspErrnoBadf = 0x80010009U;

}  // namespace

PspHle::PspHle() {
    reset();
}

const char* PspHle::nid_name(uint32_t nid) noexcept {
    for (const auto& e : kKnownNids) {
        if (e.nid == nid)
            return e.name;
    }
    return nullptr;
}

void PspHle::reset() {
    syscall_to_nid_.clear();
    syscall_to_module_.clear();
    threads_.clear();
    current_thread_idx_ = -1;
    next_uid_ = 0x100;
    mem_blocks_.clear();
    semas_.clear();
    evflags_.clear();
    mutexes_.clear();
    fpls_.clear();
    alarms_.clear();
    vtimers_.clear();
    files_.clear();
    dirs_.clear();
    next_fd_ = 3;
    input_ = PspInputState{};
    prev_buttons_ = 0;
    sampling_cycle_ = 0;
    sampling_mode_ = 1;
    display_mode_ = 0;
    vblank_count_ = 0;
    syscalls_handled_ = 0;
    cpu_freq_mhz_ = 222U;
    bus_freq_mhz_ = 111U;
    exit_requested_ = false;
    module_return_pending_ = false;
    module_started_ = false;
    module_status_ = 0U;
    module_thread_id_ = 0;
    savedata_status_ = 0U;
    msgdialog_status_ = 0U;
    cwd_ = "ms0:/";
}

void PspHle::register_imports(const LoadedPspImage& img) {
    syscall_to_nid_.clear();
    syscall_to_module_.clear();
    for (const auto& imp : img.imports) {
        syscall_to_nid_[imp.syscall_code] = imp.nid;
        syscall_to_module_[imp.syscall_code] = imp.module_name;
    }
}

void PspHle::set_input(const PspInputState& input) noexcept {
    prev_buttons_ = input_.buttons;
    input_ = input;
}

void PspHle::init_main_thread(PspCpuState& cpu, uint32_t entry_pc, uint32_t sp, uint32_t gp) {
    threads_.clear();
    HleThread main_t{};
    main_t.id = next_uid_++;
    main_t.name = "user_main";
    main_t.state = ThreadState::Running;
    main_t.init_priority = 32;
    main_t.priority = 32;
    main_t.attr = 0x80000000U;  // PSP_THREAD_ATTR_USER
    main_t.entry_pc = entry_pc;
    main_t.stack_size = 256U * 1024U;
    main_t.stack_base = (sp > main_t.stack_size) ? (sp - main_t.stack_size) : 0U;
    main_t.stack_addr = sp;
    threads_.push_back(main_t);
    current_thread_idx_ = 0;
    module_thread_id_ = main_t.id;

    cpu.pc = entry_pc;
    cpu.npc = entry_pc + 4U;
    cpu.gpr[4] = 0U;  // module_start(args, argp)
    cpu.gpr[5] = 0U;
    cpu.gpr[28] = gp;
    cpu.gpr[29] = sp;
    cpu.gpr[31] = kModuleReturnStub;  // return marks the module started
}

void PspHle::save_active_thread(const PspCpuState& cpu) {
    if (current_thread_idx_ >= 0 && static_cast<size_t>(current_thread_idx_) < threads_.size()) {
        threads_[static_cast<size_t>(current_thread_idx_)].saved_ctx = cpu;
    }
}

void PspHle::restore_active_thread(PspCpuState& cpu) {
    if (current_thread_idx_ >= 0 && static_cast<size_t>(current_thread_idx_) < threads_.size()) {
        void* rt = cpu.runtime;
        const uint64_t cycles = cpu.cycles;
        cpu = threads_[static_cast<size_t>(current_thread_idx_)].saved_ctx;
        cpu.runtime = rt;
        cpu.cycles = cycles;
        cpu.vblank_yield = 0U;
    }
}

void PspHle::wake_waiting_threads(PspRuntime& rt) {
    const uint64_t now = current_time_us(rt.cpu());
    for (auto& t : threads_) {
        if (t.state != ThreadState::Waiting)
            continue;
        if (t.wake_time_us != 0 && now >= t.wake_time_us) {
            t.wake_time_us = 0;
            t.state = ThreadState::Ready;
        }
    }
}

bool PspHle::has_runnable_thread() const noexcept {
    if (threads_.empty())
        return true;
    if (current_thread_idx_ >= 0 &&
        static_cast<size_t>(current_thread_idx_) < threads_.size() &&
        threads_[static_cast<size_t>(current_thread_idx_)].state == ThreadState::Running) {
        return true;
    }
    for (const auto& t : threads_) {
        if (t.state == ThreadState::Ready || t.state == ThreadState::Running)
            return true;
    }
    return false;
}

bool PspHle::has_timer_waiting_thread(int exclude_idx) const noexcept {
    for (size_t i = 0; i < threads_.size(); ++i) {
        if (static_cast<int>(i) == exclude_idx)
            continue;
        if (threads_[i].state == ThreadState::Waiting && threads_[i].wake_time_us != 0ULL)
            return true;
    }
    return false;
}

void PspHle::sleep_current_thread_until_vblank(PspCpuState& cpu, uint32_t delay_us) {
    if (current_thread_idx_ >= 0 &&
        static_cast<size_t>(current_thread_idx_) < threads_.size()) {
        auto& cur = threads_[static_cast<size_t>(current_thread_idx_)];
        cur.state = ThreadState::Waiting;
        cur.wake_time_us = current_time_us(cpu) + std::max<uint32_t>(delay_us, 1U);
        save_active_thread(cpu);
    }
    cpu.vblank_yield = 1U;
}

bool PspHle::yield_current_thread_for(PspCpuState& cpu, uint32_t delay_us) {
    bool other_ready = false;
    const uint64_t now = current_time_us(cpu);
    for (size_t i = 0; i < threads_.size(); ++i) {
        if (static_cast<int>(i) == current_thread_idx_)
            continue;
        auto& t = threads_[i];
        if (t.state == ThreadState::Waiting && t.wake_time_us != 0 && now >= t.wake_time_us) {
            t.wake_time_us = 0;
            t.state = ThreadState::Ready;
        }
        if (t.state == ThreadState::Ready) {
            other_ready = true;
        }
    }
    if (!other_ready || current_thread_idx_ < 0 ||
        static_cast<size_t>(current_thread_idx_) >= threads_.size()) {
        return false;
    }
    const int prev_idx = current_thread_idx_;
    auto& cur = threads_[static_cast<size_t>(current_thread_idx_)];
    cur.state = ThreadState::Waiting;
    cur.wake_time_us = now + std::max<uint32_t>(delay_us, 1U);
    if (schedule_next_thread(cpu) && current_thread_idx_ != prev_idx) {
        cpu.vblank_yield = 2U;  // unwind caller to dispatch the switched thread
        return true;
    }
    cur.state = ThreadState::Running;
    cur.wake_time_us = 0;
    return false;
}

bool PspHle::schedule_next_thread(PspCpuState& cpu) {
    if (threads_.empty())
        return false;
    save_active_thread(cpu);

    const uint64_t now = current_time_us(cpu);
    for (auto& t : threads_) {
        if (t.state == ThreadState::Waiting && t.wake_time_us != 0 && now >= t.wake_time_us) {
            t.wake_time_us = 0;
            t.state = ThreadState::Ready;
        }
    }

    int best_idx = -1;
    int best_prio = 999;
    const size_t n = threads_.size();
    for (size_t offset = 1; offset <= n; ++offset) {
        const size_t idx = (static_cast<size_t>(std::max(0, current_thread_idx_)) + offset) % n;
        const auto& t = threads_[idx];
        if (t.state == ThreadState::Ready || t.state == ThreadState::Running) {
            if (t.priority < best_prio) {
                best_prio = t.priority;
                best_idx = static_cast<int>(idx);
            }
        }
    }

    if (best_idx < 0)
        return false;
    if (best_idx != current_thread_idx_) {
        if (current_thread_idx_ >= 0 &&
            threads_[static_cast<size_t>(current_thread_idx_)].state == ThreadState::Running) {
            threads_[static_cast<size_t>(current_thread_idx_)].state = ThreadState::Ready;
        }
        current_thread_idx_ = best_idx;
        threads_[static_cast<size_t>(best_idx)].state = ThreadState::Running;
        restore_active_thread(cpu);
    } else {
        threads_[static_cast<size_t>(best_idx)].state = ThreadState::Running;
    }
    return true;
}

void PspHle::on_module_return(PspRuntime& rt, PspCpuState& cpu) {
    (void)rt;
    module_return_pending_ = false;

    if (current_thread_idx_ >= 0 &&
        static_cast<size_t>(current_thread_idx_) < threads_.size()) {
        HleThread& cur = threads_[static_cast<size_t>(current_thread_idx_)];
        if (cur.id == module_thread_id_) {
            module_started_ = true;
            module_status_ = 0U;
        }
        cur.state = ThreadState::Dead;
    }

    if (schedule_next_thread(cpu))
        return;

    // No runnable thread: keep waiting for timers if any thread is still alive,
    // otherwise the guest has finished.
    bool any_alive = false;
    for (const auto& t : threads_) {
        if (t.state != ThreadState::Dead) {
            any_alive = true;
            break;
        }
    }
    if (any_alive) {
        cpu.vblank_yield = 1U;
    } else {
        cpu.halted = 1U;
    }
}

void PspHle::on_vblank(PspCpuState& cpu) {
    ++vblank_count_;
    const uint64_t now = current_time_us(cpu);
    for (auto& t : threads_) {
        if (t.state == ThreadState::Waiting && t.wake_time_us != 0 && now >= t.wake_time_us) {
            t.wake_time_us = 0;
            t.state = ThreadState::Ready;
        }
    }
    bool alarm_due = false;
    int alarm_resume_thread = 0;
    for (auto& alarm : alarms_) {
        if (alarm.active && now >= alarm.deadline_us) {
            if (const char* trace_path = std::getenv("DRAGON_PSP_TRACE_FILE");
                trace_path && *trace_path) {
                if (FILE* trace = std::fopen(trace_path, "a")) {
                    std::fprintf(trace, "alarm_due uid=%d now=%llu deadline=%llu thread=%d\n",
                                 alarm.uid, static_cast<unsigned long long>(now),
                                 static_cast<unsigned long long>(alarm.deadline_us), alarm.thread_uid);
                    std::fclose(trace);
                }
            }
            alarm.active = false;
            alarm_due = true;
            alarm_resume_thread = alarm.resume_thread_uid;
        }
    }
    if (alarm_due) {
        for (auto& thread : threads_) {
            if (thread.id == alarm_resume_thread && thread.state != ThreadState::Dead) {
                thread.state = ThreadState::Ready;
                thread.wake_time_us = 0U;
                break;
            }
        }
    }
    if (current_thread_idx_ >= 0 &&
        static_cast<size_t>(current_thread_idx_) < threads_.size() &&
        threads_[static_cast<size_t>(current_thread_idx_)].state != ThreadState::Running) {
        schedule_next_thread(cpu);
    }
}

uint64_t PspHle::current_time_us(const PspCpuState& cpu) const noexcept {
    // Convert Allegrex cycles (~222 MHz) into monotonic microseconds
    return (cpu.cycles / std::max<uint32_t>(1U, cpu_freq_mhz_)) +
           static_cast<uint64_t>(vblank_count_) * 16667ULL;
}

std::filesystem::path PspHle::resolve_ms0_path(const std::string& guest_path) const {
    std::string rel = guest_path;
    if (rel.rfind("ms0:/", 0) == 0)
        rel = rel.substr(5);
    else if (rel.rfind("ms0:", 0) == 0)
        rel = rel.substr(4);
    else if (rel.rfind("fatms0:/", 0) == 0)
        rel = rel.substr(8);
    while (!rel.empty() && (rel.front() == '/' || rel.front() == '\\'))
        rel.erase(rel.begin());
    // Prevent directory traversal outside save_dir_
    std::filesystem::path base =
        save_dir_.empty() ? std::filesystem::temp_directory_path() / "dragon_psp_ms0" : save_dir_;
    std::filesystem::path clean;
    for (const auto& part : std::filesystem::path(rel)) {
        if (part == ".." || part == ".")
            continue;
        clean /= part;
    }
    return base / clean;
}

void PspHle::handle_syscall(PspRuntime& rt, PspCpuState& cpu, uint32_t code) {
    ++syscalls_handled_;
    if (code == kModuleReturnSyscall) {
        // Executed by the interpreter when a thread returns; run_frame completes
        // the switch outside the pipeline update so the restored context survives.
        module_return_pending_ = true;
        cpu.vblank_yield = 1U;
        cpu.gpr[2] = 0U;
        return;
    }
    const auto it = syscall_to_nid_.find(code);
    if (it == syscall_to_nid_.end()) {
        // Fallback: allow direct syscall index for synthetic tests or unmapped NIDs
        cpu.gpr[2] = 0U;
        return;
    }
    if (std::getenv("DRAGON_PSP_SYSCALL_TRACE")) {
        const auto mod_it = syscall_to_module_.find(code);
        const char* name = nid_name(it->second);
        std::fprintf(stderr, "syscall nid=%08X mod=%s name=%s pc=%08X a0=%08X a1=%08X\n",
                     it->second, mod_it != syscall_to_module_.end() ? mod_it->second.c_str() : "?",
                     name ? name : "?", cpu.pc, cpu.gpr[4], cpu.gpr[5]);
    }
    if (!dispatch_nid(rt, cpu, it->second)) {
        // Unimplemented HLE function: return 0 cleanly so games don't crash on non-critical calls
        static std::unordered_map<uint32_t, bool> logged_once;
        if (!logged_once[it->second]) {
            logged_once[it->second] = true;
            const auto mod_it = syscall_to_module_.find(code);
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                          "PSP HLE unimplemented NID 0x%08X (%s) pc=0x%08X ra=0x%08X a0=0x%08X",
                          it->second,
                          mod_it != syscall_to_module_.end() ? mod_it->second.c_str() : "?",
                          cpu.pc, cpu.gpr[31], cpu.gpr[4]);
            dragon::log_warn(msg);
        }
        cpu.gpr[2] = 0U;
    }
}

bool PspHle::dispatch_nid(PspRuntime& rt, PspCpuState& cpu, uint32_t nid) {
    PspBus& bus = rt.bus();
    const uint32_t a0 = cpu.gpr[4];
    const uint32_t a1 = cpu.gpr[5];
    const uint32_t a2 = cpu.gpr[6];
    const uint32_t a3 = cpu.gpr[7];
    const uint32_t t0 = cpu.gpr[8];
    const uint32_t arg5 = t0 != 0U ? t0 : bus.read32(cpu.gpr[29] + 16U);
    uint32_t& v0 = cpu.gpr[2];
    uint32_t& v1 = cpu.gpr[3];

    switch (nid) {
        // ================= sceDisplay =================
        case 0x0E20F177U:  // sceDisplaySetMode(mode, width, height)
            display_mode_ = a0;
            v0 = 0U;
            return true;
        case 0xDEA197D4U:  // sceDisplayGetMode
            if (a0)
                bus.write32(a0, display_mode_);
            if (a1)
                bus.write32(a1, PspGe::kScreenWidth);
            if (a2)
                bus.write32(a2, PspGe::kScreenHeight);
            v0 = 0U;
            return true;
        case 0x289D82FEU:  // sceDisplaySetFrameBuf(topaddr, bufferwidth, pixelformat, sync)
            if (std::getenv("DRAGON_PSP_GE_TRACE")) {
                std::fprintf(stderr, "sceDisplaySetFrameBuf pc=%08X topaddr=%08X bufw=%u pf=%u\n",
                             cpu.pc, a0, a1, a2);
            }
            rt.ge().set_display_framebuf(a0, a1, a2);
            v0 = 0U;
            return true;
        case 0xEEDA2E54U:  // sceDisplayGetFrameBuf
            if (a0)
                bus.write32(a0, rt.ge().display_top_addr());
            if (a1)
                bus.write32(a1, rt.ge().display_buf_width());
            if (a2)
                bus.write32(a2, rt.ge().display_pixel_format());
            v0 = 0U;
            return true;
        case 0x36CDFADEU:  // sceDisplayWaitVblank
        case 0x8EB9EC49U:  // sceDisplayWaitVblankCB
        case 0x984C27E7U:  // sceDisplayWaitVblankStart
        case 0x46F186C3U:  // sceDisplayWaitVblankStartCB
            v0 = 0U;
            if (!yield_current_thread_for(cpu, 16667U)) {
                sleep_current_thread_until_vblank(cpu, 16667U);
            }
            return true;
        case 0x9C6EAAD7U:  // sceDisplayGetVcount
            v0 = vblank_count_;
            return true;
        case 0x4D4E10ECU:  // sceDisplayIsVblank
            v0 = 0U;
            return true;
        case 0x773DD3A3U:  // sceDisplayGetCurrentHcount
            v0 = static_cast<uint32_t>((cpu.cycles / 128U) % 286U);
            return true;

        // ================= sceCtrl =================
        case 0x6A2774F3U:  // sceCtrlSetSamplingCycle
            v0 = sampling_cycle_;
            sampling_cycle_ = a0;
            return true;
        case 0x02BAAD91U:  // sceCtrlGetSamplingCycle
            if (a0)
                bus.write32(a0, sampling_cycle_);
            v0 = 0U;
            return true;
        case 0x1F4011E6U:  // sceCtrlSetSamplingMode
            v0 = sampling_mode_;
            sampling_mode_ = a0;
            return true;
        case 0xDA6B76A1U:  // sceCtrlGetSamplingMode
            if (a0)
                bus.write32(a0, sampling_mode_);
            v0 = 0U;
            return true;
        case 0x1F803938U:    // sceCtrlReadBufferPositive(pad_data, count)
        case 0x3A622550U:    // sceCtrlPeekBufferPositive
        case 0x60B81F86U:    // sceCtrlReadBufferNegative
        case 0xC152080AU: {  // sceCtrlPeekBufferNegative
            const bool negative = (nid == 0x60B81F86U || nid == 0xC152080AU);
            const uint32_t count = std::clamp(a1, 1U, 64U);
            const uint32_t ts = static_cast<uint32_t>(current_time_us(cpu));
            const uint32_t btns = negative ? ~input_.buttons : input_.buttons;
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t p = a0 + i * 16U;
                bus.write32(p + 0U, ts);
                bus.write32(p + 4U, btns);
                bus.write8(p + 8U, (sampling_mode_ == 1U) ? input_.lx : 128U);
                bus.write8(p + 9U, (sampling_mode_ == 1U) ? input_.ly : 128U);
                bus.write16(p + 10U, 0U);
                bus.write32(p + 12U, 0U);
            }
            v0 = count;
            return true;
        }
        case 0x0B588501U:    // sceCtrlReadLatch
        case 0xB1D0E5CDU: {  // sceCtrlPeekLatch
            if (a0) {
                const uint32_t cur = input_.buttons;
                const uint32_t make = cur & ~prev_buttons_;
                const uint32_t brk = ~cur & prev_buttons_;
                bus.write32(a0 + 0U, make);
                bus.write32(a0 + 4U, brk);
                bus.write32(a0 + 8U, cur);
                bus.write32(a0 + 12U, ~cur);
            }
            v0 = 1U;
            return true;
        }

        // ================= sceGe_user =================
        case 0x1F6752ADU:  // sceGeEdramGetSize
            v0 = PspBus::kVramSize;
            return true;
        case 0xE47E40E4U:  // sceGeEdramGetAddr
            v0 = PspBus::kVramBase;
            return true;
        case 0xAB49E76AU:  // sceGeListEnQueue(list, stall, cbid, arg)
        case 0x1C0D95A6U: {  // sceGeListEnQueueHead
            const bool ge_trace = std::getenv("DRAGON_PSP_GE_TRACE") != nullptr;
            const uint32_t before = rt.ge().commands_executed();
            v0 = static_cast<uint32_t>(rt.ge().enqueue_list(bus, a0, a1, static_cast<int>(a2)));
            if (ge_trace) {
                std::fprintf(stderr,
                              "sceGeListEnQueue list=%08X stall=%08X cbid=%u cmds_before=%u "
                              "cmds_after=%u\n",
                              a0, a1, a2, before, rt.ge().commands_executed());
            }
            return true;
        }
        case 0xE0D68148U:  // sceGeListUpdateStallAddr(qid, stall)
            if (std::getenv("DRAGON_PSP_GE_TRACE")) {
                std::fprintf(stderr, "sceGeListUpdateStallAddr qid=%u stall=%08X\n", a0, a1);
            }
            v0 = static_cast<uint32_t>(rt.ge().update_stall_addr(bus, static_cast<int>(a0), a1));
            return true;
        case 0x03444EB4U:  // sceGeListSync
            v0 = static_cast<uint32_t>(rt.ge().list_sync(static_cast<int>(a0)));
            return true;
        case 0xB287BD61U:  // sceGeDrawSync
            v0 = static_cast<uint32_t>(rt.ge().draw_sync());
            return true;
        case 0x5FB86AB0U:  // sceGeListDeQueue
        case 0xA4FC06A4U:  // sceGeSetCallback
        case 0x05DB22CEU:  // sceGeUnsetCallback
        case 0x438A385AU:  // sceGeSaveContext
        case 0x0BF608FBU:  // sceGeRestoreContext
            v0 = 1U;
            return true;

        // ================= sceAudio =================
        case 0x5EC81C55U:  // sceAudioChReserve(channel, samplecount, format)
            v0 = static_cast<uint32_t>(rt.audio().reserve_channel(
                static_cast<int32_t>(a0), static_cast<int32_t>(a1), static_cast<int32_t>(a2)));
            return true;
        case 0x6FC46853U:  // sceAudioChRelease(channel)
            v0 = static_cast<uint32_t>(rt.audio().release_channel(static_cast<int32_t>(a0)));
            return true;
        case 0x8C1009B2U:    // sceAudioOutput(channel, vol, buf)
        case 0x136CAF51U: {  // sceAudioOutputBlocking(channel, vol, buf)
            const uint8_t* p = bus.ptr(a2);
            const int32_t samples =
                p ? rt.audio().output_samples(static_cast<int32_t>(a0), static_cast<int32_t>(a1),
                                              static_cast<int32_t>(a1),
                                              reinterpret_cast<const int16_t*>(p), 0)
                  : 0;
            v0 = static_cast<uint32_t>(samples);
            if (nid == 0x136CAF51U) {
                const uint32_t delay_us =
                    (samples > 0)
                        ? static_cast<uint32_t>((static_cast<uint64_t>(samples) * 1000000ULL) /
                                                44100ULL)
                        : 5805U;
                const uint32_t wait_us = std::max<uint32_t>(delay_us, 5000U);
                if (!yield_current_thread_for(cpu, wait_us)) {
                    sleep_current_thread_until_vblank(cpu, wait_us);
                }
            }
            return true;
        }
        case 0xE2D56B2DU:    // sceAudioOutputPanned(ch, leftvol, rightvol, buf)
        case 0x13F592BCU: {  // sceAudioOutputPannedBlocking
            const uint8_t* p = bus.ptr(a3);
            const int32_t samples =
                p ? rt.audio().output_samples(static_cast<int32_t>(a0), static_cast<int32_t>(a1),
                                              static_cast<int32_t>(a2),
                                              reinterpret_cast<const int16_t*>(p), 0)
                  : 0;
            v0 = static_cast<uint32_t>(samples);
            if (nid == 0x13F592BCU) {
                const uint32_t delay_us =
                    (samples > 0)
                        ? static_cast<uint32_t>((static_cast<uint64_t>(samples) * 1000000ULL) /
                                                44100ULL)
                        : 5805U;
                const uint32_t wait_us = std::max<uint32_t>(delay_us, 5000U);
                if (!yield_current_thread_for(cpu, wait_us)) {
                    sleep_current_thread_until_vblank(cpu, wait_us);
                }
            }
            return true;
        }
        case 0xCB2E439EU:  // sceAudioSetChannelDataLen
            v0 = static_cast<uint32_t>(rt.audio().set_channel_sample_count(
                static_cast<int32_t>(a0), static_cast<int32_t>(a1)));
            return true;
        case 0x95FD0C2DU:  // sceAudioChangeChannelConfig
            v0 = static_cast<uint32_t>(
                rt.audio().set_channel_format(static_cast<int32_t>(a0), static_cast<int32_t>(a1)));
            return true;
        case 0xB7E1D8E7U:  // sceAudioChangeChannelVolume
            v0 = static_cast<uint32_t>(rt.audio().set_channel_volume(
                static_cast<int32_t>(a0), static_cast<int32_t>(a1), static_cast<int32_t>(a2)));
            return true;
        case 0xE9D97901U:  // sceAudioGetChannelRestLen
        case 0xB011922FU:  // sceAudioGetChannelRestLength
            v0 = static_cast<uint32_t>(rt.audio().get_channel_rest_len(static_cast<int32_t>(a0)));
            return true;
        case 0x01562BA3U:  // sceAudioOutput2Reserve(samplecount)
            v0 = static_cast<uint32_t>(
                rt.audio().reserve_src(static_cast<int32_t>(a0), 44100, 2));
            return true;
        case 0x43196845U:  // sceAudioOutput2Release
            v0 = static_cast<uint32_t>(rt.audio().release_src());
            return true;
        case 0x63F2889CU:  // sceAudioOutput2ChangeLength(samplecount)
            v0 = static_cast<uint32_t>(rt.audio().set_src_sample_count(static_cast<int32_t>(a0)));
            return true;
        case 0x647CEF33U:  // sceAudioOutput2GetRestSample
            v0 = 0U;
            return true;
        case 0x2D53F36EU: {  // sceAudioOutput2OutputBlocking(vol, buf)
            const uint8_t* p = bus.ptr(a1);
            const int32_t samples =
                p ? rt.audio().output_src(static_cast<int32_t>(a0),
                                          reinterpret_cast<const int16_t*>(p))
                  : 0;
            v0 = 0U;
            const uint32_t delay_us =
                (samples > 0)
                    ? static_cast<uint32_t>((static_cast<uint64_t>(samples) * 1000000ULL) /
                                            44100ULL)
                    : 5805U;
            const uint32_t wait_us = std::max<uint32_t>(delay_us, 5000U);
            if (!yield_current_thread_for(cpu, wait_us)) {
                sleep_current_thread_until_vblank(cpu, wait_us);
            }
            return true;
        }
        case 0x38553111U:  // sceAudioSRCChReserve
            v0 = static_cast<uint32_t>(rt.audio().reserve_src(
                static_cast<int32_t>(a0), static_cast<int32_t>(a1), static_cast<int32_t>(a2)));
            return true;
        case 0x5C37C0AEU:  // sceAudioSRCChRelease
            v0 = static_cast<uint32_t>(rt.audio().release_src());
            return true;
        case 0xE0727056U: {  // sceAudioSRCOutputBlocking(vol, buf)
            const uint8_t* p = bus.ptr(a1);
            const int32_t samples =
                p ? rt.audio().output_src(static_cast<int32_t>(a0),
                                          reinterpret_cast<const int16_t*>(p))
                  : 0;
            v0 = static_cast<uint32_t>(samples);
            const uint32_t delay_us =
                (samples > 0)
                    ? static_cast<uint32_t>((static_cast<uint64_t>(samples) * 1000000ULL) /
                                            44100ULL)
                    : 5805U;
            const uint32_t wait_us = std::max<uint32_t>(delay_us, 5000U);
            if (!yield_current_thread_for(cpu, wait_us)) {
                sleep_current_thread_until_vblank(cpu, wait_us);
            }
            return true;
        }

        // ================= SysMemUserForUser =================
        case 0x237DBD4FU: {  // sceKernelAllocPartitionMemory(part, name, type, size, addr)
            const uint32_t size = a3;
            const uint32_t addr = bus.alloc_user_block(size, 64U);
            if (addr == 0U) {
                v0 = 0x800200D9U;  // SCE_KERNEL_ERROR_NO_MEMORY
                return true;
            }
            HleMemBlock blk{};
            blk.uid = next_uid_++;
            blk.name = a1 ? bus.read_cstring(a1, 32) : "block";
            blk.addr = addr;
            blk.size = size;
            blk.active = true;
            mem_blocks_.push_back(blk);
            v0 = static_cast<uint32_t>(blk.uid);
            return true;
        }
        case 0xB6D61D02U: {  // sceKernelFreePartitionMemory(uid)
            for (auto& b : mem_blocks_) {
                if (b.uid == static_cast<int>(a0) && b.active) {
                    b.active = false;
                    v0 = 0U;
                    return true;
                }
            }
            v0 = 0U;
            return true;
        }
        case 0x9D9A5BA1U: {  // sceKernelGetBlockHeadAddr(uid)
            for (const auto& b : mem_blocks_) {
                if (b.uid == static_cast<int>(a0) && b.active) {
                    v0 = b.addr;
                    return true;
                }
            }
            v0 = 0U;
            return true;
        }
        case 0xA291F107U:  // sceKernelMaxFreeMemSize
        case 0xF919F628U:  // sceKernelTotalFreeMemSize
            v0 = bus.free_user_mem_bytes();
            return true;
        case 0x7591C7DBU:  // sceKernelSetCompiledSdkVersion
        case 0x358CA1BBU:  // sceKernelSetCompiledSdkVersion606
        case 0xF77D77CBU:  // sceKernelSetCompilerVersion
            v0 = 0U;
            return true;
        case 0x3FC9AE6AU:      // sceKernelDevkitVersion
            v0 = 0x06060010U;  // 6.60
            return true;

        // ================= Kernel_Library =================
        case 0x092968F4U:  // sceKernelCpuSuspendIntr
            v0 = 1U;
            return true;
        case 0x5F10D406U:  // sceKernelCpuResumeIntr
            v0 = 0U;
            return true;
        case 0xA089ECA4U: {  // sceKernelMemset(dst, c, size)
            const uint8_t val = static_cast<uint8_t>(a1 & 0xFFU);
            for (uint32_t i = 0; i < a2; ++i) {
                bus.write8(a0 + i, val);
            }
            v0 = a0;
            return true;
        }

        // ================= ThreadManForUser =================
        case 0x446D8DE6U: {  // sceKernelCreateThread(name, entry, prio, stacksize, attr, opt)
            HleThread t{};
            t.id = next_uid_++;
            t.name = a0 ? bus.read_cstring(a0, 32) : "thread";
            t.entry_pc = a1;
            t.init_priority = static_cast<int>(a2);
            t.priority = static_cast<int>(a2);
            t.attr = t0;
            t.stack_size = std::max(a3, 16384U);
            const uint32_t stk_base = bus.alloc_user_block(t.stack_size, 64U);
            t.stack_base = stk_base;
            t.stack_addr = (stk_base + t.stack_size) & ~15U;
            t.state = ThreadState::Dormant;
            t.saved_ctx = PspCpuState{};
            t.saved_ctx.pc = t.entry_pc;
            t.saved_ctx.npc = t.entry_pc + 4U;
            t.saved_ctx.gpr[28] = cpu.gpr[28];
            t.saved_ctx.gpr[29] = t.stack_addr;
            t.saved_ctx.gpr[31] = kModuleReturnStub;
            threads_.push_back(t);
            v0 = static_cast<uint32_t>(t.id);
            return true;
        }
        case 0xF475845DU: {  // sceKernelStartThread(thid, arglen, argp)
            for (auto& t : threads_) {
                if (t.id == static_cast<int>(a0)) {
                    t.state = ThreadState::Ready;
                    t.saved_ctx.pc = t.entry_pc;
                    t.saved_ctx.npc = t.entry_pc + 4U;
                    t.saved_ctx.gpr[4] = a1;  // arglen
                    if (a1 > 0 && a2 != 0) {
                        const uint32_t arg_dst = (t.stack_addr - ((a1 + 15U) & ~15U));
                        std::vector<uint8_t> tmp(a1);
                        bus.read_bytes(a2, tmp.data(), a1);
                        bus.write_bytes(arg_dst, tmp.data(), a1);
                        t.saved_ctx.gpr[5] = arg_dst;
                        t.saved_ctx.gpr[29] = arg_dst - 16U;
                    } else {
                        t.saved_ctx.gpr[5] = 0U;
                    }
                    v0 = 0U;
                    return true;
                }
            }
            v0 = 0x80020198U;
            return true;
        }
        case 0xAA73C935U:    // sceKernelExitThread
        case 0x809CE29BU: {  // sceKernelExitDeleteThread
            v0 = 0U;
            const int prev_idx = current_thread_idx_;
            if (current_thread_idx_ >= 0 &&
                static_cast<size_t>(current_thread_idx_) < threads_.size()) {
                threads_[static_cast<size_t>(current_thread_idx_)].state = ThreadState::Dead;
            }
            if (!schedule_next_thread(cpu)) {
                cpu.halted = 1U;
            } else if (current_thread_idx_ != prev_idx) {
                cpu.vblank_yield = 2U;  // unwind caller to dispatch the switched thread
            }
            return true;
        }
        case 0x9FA03CD3U:  // sceKernelDeleteThread
            for (auto& t : threads_) {
                if (t.id == static_cast<int>(a0))
                    t.state = ThreadState::Dead;
            }
            v0 = 0U;
            return true;
        case 0x9ACE131EU:  // sceKernelSleepThread
        case 0x82826F70U: {  // sceKernelSleepThreadCB
            v0 = 0U;
            const int prev_idx = current_thread_idx_;
            if (current_thread_idx_ >= 0 &&
                static_cast<size_t>(current_thread_idx_) < threads_.size()) {
                threads_[static_cast<size_t>(current_thread_idx_)].state = ThreadState::Waiting;
            }
            if (!schedule_next_thread(cpu)) {
                cpu.vblank_yield = 1U;
            } else if (current_thread_idx_ != prev_idx) {
                cpu.vblank_yield = 2U;  // unwind caller to dispatch the switched thread
            }
            return true;
        }
        case 0xD59EAD2FU:  // sceKernelWakeupThread
            for (auto& t : threads_) {
                if (t.id == static_cast<int>(a0) && t.state == ThreadState::Waiting) {
                    t.state = ThreadState::Ready;
                }
            }
            v0 = 0U;
            return true;
        case 0xCEADEB47U:    // sceKernelDelayThread(usec)
        case 0x68DA9E36U: {  // sceKernelDelayThreadCB
            v0 = 0U;
            if (yield_current_thread_for(cpu, a0)) {
                return true;
            }
            if (a0 >= 10000U) {
                sleep_current_thread_until_vblank(cpu, a0);
            } else if (has_timer_waiting_thread(current_thread_idx_)) {
                sleep_current_thread_until_vblank(cpu, std::max<uint32_t>(a0, 1U));
            } else {
                cpu.cycles += static_cast<uint64_t>(a0) * cpu_freq_mhz_;
            }
            return true;
        }
        case 0x912354A7U: {  // sceKernelRotateThreadReadyQueue(priority)
            // NID = first 4 bytes (little-endian) of SHA-1("sceKernelRotateThreadReadyQueue").
            // https://freeshell.de/~sven/pspsdk/group__ThreadMan.html
            v0 = 0U;
            if (current_thread_idx_ < 0 ||
                static_cast<size_t>(current_thread_idx_) >= threads_.size()) {
                return true;
            }
            const int prev_idx = current_thread_idx_;
            const uint32_t priority = (a0 != 0U)
                                           ? a0
                                           : static_cast<uint32_t>(threads_[static_cast<size_t>(prev_idx)].priority);
            const size_t n = threads_.size();
            int target = -1;
            for (size_t offset = 1; offset <= n; ++offset) {
                const size_t idx = (static_cast<size_t>(prev_idx) + offset) % n;
                if (static_cast<int>(idx) == prev_idx)
                    continue;
                if (threads_[idx].state == ThreadState::Ready &&
                    static_cast<uint32_t>(threads_[idx].priority) == priority) {
                    target = static_cast<int>(idx);
                    break;
                }
            }
            if (target < 0) {
                return true;  // no peer thread at this priority ready to run
            }
            save_active_thread(cpu);
            threads_[static_cast<size_t>(prev_idx)].state = ThreadState::Ready;
            current_thread_idx_ = target;
            threads_[static_cast<size_t>(target)].state = ThreadState::Running;
            restore_active_thread(cpu);
            cpu.vblank_yield = 2U;  // unwind caller to dispatch the switched thread
            return true;
        }
        case 0x293B45B8U:  // sceKernelGetThreadId
            v0 = (current_thread_idx_ >= 0 &&
                  static_cast<size_t>(current_thread_idx_) < threads_.size())
                     ? static_cast<uint32_t>(threads_[static_cast<size_t>(current_thread_idx_)].id)
                     : 1U;
            return true;
        case 0xE81CAF8FU:  // sceKernelCreateCallback
            v0 = static_cast<uint32_t>(next_uid_++);
            return true;
        case 0xEDBA5844U:  // sceKernelDeleteCallback(uid)
            v0 = 0U;
            return true;
        case 0x349D6D6CU:  // sceKernelCheckCallback
            v0 = 0U;
            return true;
        case 0x6652B8CAU: {  // sceKernelSetAlarm(usec, handler, common)
            constexpr uint32_t kNoMemory = 0x800200D9U;
            if (const char* trace_path = std::getenv("DRAGON_PSP_TRACE_FILE");
                trace_path && *trace_path) {
                if (FILE* trace = std::fopen(trace_path, "a")) {
                    std::fprintf(trace, "set_alarm pc=%08X ra=%08X sp=%08X usec=%u handler=%08X common=%08X\n",
                                 cpu.pc, cpu.gpr[31], cpu.gpr[29], a0, a1, a2);
                    std::fclose(trace);
                }
            }
            if (a1 == 0U) {
                v0 = 0x800200D2U;  // SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT
                return true;
            }
            HleThread alarm_thread{};
            alarm_thread.id = next_uid_++;
            alarm_thread.name = "alarm";
            alarm_thread.state = ThreadState::Waiting;
            alarm_thread.init_priority = 0;
            alarm_thread.priority = 0;
            alarm_thread.entry_pc = a1;
            alarm_thread.stack_size = 16384U;
            alarm_thread.stack_base = bus.alloc_user_block(alarm_thread.stack_size, 64U);
            if (alarm_thread.stack_base == 0U) {
                v0 = kNoMemory;
                return true;
            }
            alarm_thread.stack_addr =
                (alarm_thread.stack_base + alarm_thread.stack_size) & ~15U;
            alarm_thread.wake_time_us = current_time_us(cpu) + std::max<uint32_t>(a0, 1U);
            alarm_thread.saved_ctx = PspCpuState{};
            alarm_thread.saved_ctx.pc = a1;
            alarm_thread.saved_ctx.npc = a1 + 4U;
            alarm_thread.saved_ctx.gpr[4] = a2;  // SceKernelAlarmHandler(common)
            alarm_thread.saved_ctx.gpr[28] = cpu.gpr[28];
            alarm_thread.saved_ctx.gpr[29] = alarm_thread.stack_addr;
            alarm_thread.saved_ctx.gpr[31] = kModuleReturnStub;
            HleAlarm alarm{};
            alarm.uid = next_uid_++;
            alarm.thread_uid = alarm_thread.id;
            alarm.resume_thread_uid =
                (current_thread_idx_ >= 0 && static_cast<size_t>(current_thread_idx_) < threads_.size())
                    ? threads_[static_cast<size_t>(current_thread_idx_)].id
                    : 0;
            alarm.deadline_us = alarm_thread.wake_time_us;
            alarm.active = true;
            threads_.push_back(std::move(alarm_thread));
            alarms_.push_back(alarm);
            v0 = static_cast<uint32_t>(alarm.uid);
            return true;
        }
        case 0x7E65B999U: {  // sceKernelCancelAlarm(uid)
            for (auto& alarm : alarms_) {
                if (alarm.uid != static_cast<int>(a0) || !alarm.active)
                    continue;
                alarm.active = false;
                for (auto& thread : threads_) {
                    if (thread.id == alarm.thread_uid &&
                        thread.state == ThreadState::Waiting) {
                        thread.state = ThreadState::Dead;
                        thread.wake_time_us = 0;
                    }
                }
                v0 = 0U;
                return true;
            }
            v0 = 0x80020198U;
            return true;
        }
        case 0x71BC9871U: {  // sceKernelChangeThreadPriority(thid, priority)
            HleThread* target = nullptr;
            if (a0 == 0U) {
                if (current_thread_idx_ >= 0 &&
                    static_cast<size_t>(current_thread_idx_) < threads_.size()) {
                    target = &threads_[static_cast<size_t>(current_thread_idx_)];
                }
            } else {
                for (auto& t : threads_) {
                    if (t.id == static_cast<int>(a0)) {
                        target = &t;
                        break;
                    }
                }
            }
            if (!target) {
                v0 = 0x80020198U;
                return true;
            }
            target->priority = (a1 == 0U) ? target->init_priority : static_cast<int>(a1);
            v0 = 0U;
            return true;
        }
        case 0xEA748E31U: {  // sceKernelChangeCurrentThreadAttr(thid, attr, bits)
            HleThread* target = nullptr;
            if (a0 == 0U) {
                if (current_thread_idx_ >= 0 &&
                    static_cast<size_t>(current_thread_idx_) < threads_.size()) {
                    target = &threads_[static_cast<size_t>(current_thread_idx_)];
                }
            } else {
                for (auto& thread : threads_) {
                    if (thread.id == static_cast<int>(a0)) {
                        target = &thread;
                        break;
                    }
                }
            }
            if (!target) {
                v0 = 0x80020198U;  // SCE_KERNEL_ERROR_UNKNOWN_THID
            } else {
                target->attr = (target->attr & ~a2) | (a1 & a2);
                v0 = 0U;
            }
            return true;
        }
        case 0x17C1684EU: {  // sceKernelReferThreadStatus(thid, SceKernelThreadInfo* info)
            const HleThread* target = nullptr;
            bool is_current = false;
            if (a0 == 0U) {
                if (current_thread_idx_ >= 0 &&
                    static_cast<size_t>(current_thread_idx_) < threads_.size()) {
                    target = &threads_[static_cast<size_t>(current_thread_idx_)];
                    is_current = true;
                }
            } else {
                for (size_t i = 0; i < threads_.size(); ++i) {
                    if (threads_[i].id == static_cast<int>(a0)) {
                        target = &threads_[i];
                        is_current = (static_cast<int>(i) == current_thread_idx_);
                        break;
                    }
                }
            }
            if (!target) {
                v0 = 0x80020198U;  // SCE_KERNEL_ERROR_UNKNOWN_THID
                return true;
            }
            if (a1 != 0U) {
                // SceKernelThreadInfo (pspthreadman.h, 0x6C = 108 bytes)
                constexpr uint32_t kInfoSize = 0x6CU;
                const uint32_t req = bus.read32(a1);
                const uint32_t sz = (req > 0U && req < kInfoSize) ? req : kInfoSize;
                for (uint32_t off = 0; off < sz; ++off)
                    bus.write8(a1 + off, 0U);
                auto put32 = [&](uint32_t off, uint32_t val) {
                    if (off + 4U <= sz)
                        bus.write32(a1 + off, val);
                };
                put32(0x00U, sz);
                for (size_t i = 0; i < 31U && i < target->name.size(); ++i) {
                    if (0x04U + i < sz)
                        bus.write8(a1 + 0x04U + static_cast<uint32_t>(i),
                                   static_cast<uint8_t>(target->name[i]));
                }
                uint32_t psp_status = 0x10U;  // PSP_THREAD_STOPPED (Dormant)
                switch (target->state) {
                    case ThreadState::Running:
                        psp_status = 0x01U;
                        break;
                    case ThreadState::Ready:
                        psp_status = 0x02U;
                        break;
                    case ThreadState::Waiting:
                        psp_status = 0x04U;
                        break;
                    case ThreadState::Dormant:
                        psp_status = 0x10U;
                        break;
                    case ThreadState::Dead:
                        psp_status = 0x20U;
                        break;
                }
                put32(0x24U, target->attr);
                put32(0x28U, psp_status);
                put32(0x2CU, target->entry_pc);
                put32(0x30U, target->stack_base);
                put32(0x34U, target->stack_size);
                put32(0x38U, is_current ? cpu.gpr[28] : target->saved_ctx.gpr[28]);
                put32(0x3CU, static_cast<uint32_t>(target->init_priority));
                put32(0x40U, static_cast<uint32_t>(target->priority));
                put32(0x44U, target->wait_sema ? 3U : (target->wait_evflag ? 4U : 0U));
                put32(0x48U, static_cast<uint32_t>(target->wait_sema ? target->wait_sema
                                                                     : target->wait_evflag));
            }
            v0 = 0U;
            return true;
        }
        // VTimers
        case 0x20FFF560U: {  // sceKernelCreateVTimer(name, opt)
            HleVTimer vt{};
            vt.uid = next_uid_++;
            vt.name = a0 ? bus.read_cstring(a0, 32) : "vtimer";
            vt.active = true;
            vt.running = false;
            vt.start_us = current_time_us(cpu);
            vt.elapsed_us = 0ULL;
            vtimers_.push_back(vt);
            v0 = static_cast<uint32_t>(vt.uid);
            return true;
        }
        case 0x328F9E52U:  // sceKernelDeleteVTimer(uid)
            for (auto& vt : vtimers_) {
                if (vt.uid == static_cast<int>(a0))
                    vt.active = false;
            }
            v0 = 0U;
            return true;
        case 0xC68D9437U:  // sceKernelStartVTimer(uid)
            for (auto& vt : vtimers_) {
                if (vt.uid == static_cast<int>(a0) && vt.active) {
                    if (!vt.running) {
                        vt.running = true;
                        vt.start_us = current_time_us(cpu);
                    }
                    v0 = 0U;
                    return true;
                }
            }
            v0 = 0U;
            return true;
        case 0xD0AEEE87U:  // sceKernelStopVTimer(uid)
            for (auto& vt : vtimers_) {
                if (vt.uid == static_cast<int>(a0) && vt.active) {
                    if (vt.running) {
                        const uint64_t now = current_time_us(cpu);
                        if (now > vt.start_us)
                            vt.elapsed_us += now - vt.start_us;
                        vt.running = false;
                    }
                    v0 = 0U;
                    return true;
                }
            }
            v0 = 0U;
            return true;
        case 0x034A921FU:    // sceKernelGetVTimerTime(uid, SceKernelSysClock* time)
        case 0xC0B3FFD2U: {  // sceKernelGetVTimerTimeWide(uid)
            uint64_t t_us = current_time_us(cpu);
            for (const auto& vt : vtimers_) {
                if (vt.uid == static_cast<int>(a0) && vt.active) {
                    t_us = vt.elapsed_us;
                    if (vt.running) {
                        const uint64_t now = current_time_us(cpu);
                        if (now > vt.start_us)
                            t_us += now - vt.start_us;
                    }
                    break;
                }
            }
            if (nid == 0x034A921FU) {
                if (a1 != 0U) {
                    bus.write32(a1, static_cast<uint32_t>(t_us & 0xFFFFFFFFULL));
                    bus.write32(a1 + 4U, static_cast<uint32_t>(t_us >> 32U));
                }
                v0 = 0U;
            } else {
                v0 = static_cast<uint32_t>(t_us & 0xFFFFFFFFULL);
                v1 = static_cast<uint32_t>(t_us >> 32U);
            }
            return true;
        }
        case 0xB3A59970U:    // sceKernelGetVTimerBase(uid, SceKernelSysClock* base)
        case 0xB7C18B77U: {  // sceKernelGetVTimerBaseWide(uid)
            uint64_t base_us = 0ULL;
            for (const auto& vt : vtimers_) {
                if (vt.uid == static_cast<int>(a0) && vt.active) {
                    base_us = vt.start_us;
                    break;
                }
            }
            if (nid == 0xB3A59970U) {
                if (a1 != 0U) {
                    bus.write32(a1, static_cast<uint32_t>(base_us & 0xFFFFFFFFULL));
                    bus.write32(a1 + 4U, static_cast<uint32_t>(base_us >> 32U));
                }
                v0 = 0U;
            } else {
                v0 = static_cast<uint32_t>(base_us & 0xFFFFFFFFULL);
                v1 = static_cast<uint32_t>(base_us >> 32U);
            }
            return true;
        }

        // Fixed-size memory pools
        case 0xC07BB470U: {  // sceKernelCreateFpl(name, partition, attr, blockSize, blocks, opt)
            if (const char* trace_path = std::getenv("DRAGON_PSP_TRACE_FILE");
                trace_path && *trace_path) {
                if (FILE* trace = std::fopen(trace_path, "a")) {
                    std::fprintf(trace,
                                 "create_fpl pc=%08X ra=%08X sp=%08X a0=%08X a1=%08X "
                                 "a2=%08X a3=%08X stack=%08X,%08X,%08X,%08X t0=%08X\n",
                                 cpu.pc, cpu.gpr[31], cpu.gpr[29], a0, a1, a2, a3,
                                 bus.read32(cpu.gpr[29] + 16U),
                                 bus.read32(cpu.gpr[29] + 20U),
                                 bus.read32(cpu.gpr[29] + 24U),
                                 bus.read32(cpu.gpr[29] + 28U), t0);
                    std::fclose(trace);
                }
            }
            constexpr uint32_t kInvalidArgument = 0x800200D2U;
            constexpr uint32_t kNoMemory = 0x800200D9U;
            if (a3 == 0U || arg5 == 0U) {
                v0 = kInvalidArgument;
                return true;
            }
            const uint32_t stride = (a3 + 3U) & ~3U;
            const uint64_t total = static_cast<uint64_t>(stride) * arg5;
            if (stride < a3 || total > UINT32_MAX) {
                v0 = kInvalidArgument;
                return true;
            }
            const uint32_t base = bus.alloc_user_block(static_cast<uint32_t>(total), 64U);
            if (base == 0U) {
                v0 = kNoMemory;
                return true;
            }
            HleFpl pool{};
            pool.uid = next_uid_++;
            pool.name = a0 ? bus.read_cstring(a0, 32) : "fpl";
            pool.base_addr = base;
            pool.block_size = a3;
            pool.block_stride = stride;
            pool.allocated.assign(arg5, false);
            pool.active = true;
            std::array<uint8_t, 256> zeros{};
            for (uint32_t offset = 0; offset < static_cast<uint32_t>(total);) {
                const uint32_t chunk = std::min<uint32_t>(
                    static_cast<uint32_t>(zeros.size()), static_cast<uint32_t>(total) - offset);
                bus.write_bytes(base + offset, zeros.data(), chunk);
                offset += chunk;
            }
            fpls_.push_back(std::move(pool));
            v0 = static_cast<uint32_t>(fpls_.back().uid);
            return true;
        }
        case 0xD979E9BFU:    // sceKernelAllocateFpl(uid, void **data, timeout)
        case 0x623AE665U: {  // sceKernelTryAllocateFpl(uid, void **data)
            constexpr uint32_t kUnknownUid = 0x80020198U;
            constexpr uint32_t kNoBlocks = 0x800201A9U;
            if (a1 == 0U || !bus.is_valid_addr(a1)) {
                v0 = 0x800200D2U;  // SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT
                return true;
            }
            for (auto& pool : fpls_) {
                if (pool.uid != static_cast<int>(a0) || !pool.active)
                    continue;
                for (size_t i = 0; i < pool.allocated.size(); ++i) {
                    if (!pool.allocated[i]) {
                        pool.allocated[i] = true;
                        const uint32_t block = pool.base_addr +
                                               static_cast<uint32_t>(i) * pool.block_stride;
                        bus.write32(a1, block);
                        v0 = 0U;
                        return true;
                    }
                }
                v0 = kNoBlocks;
                return true;
            }
            v0 = kUnknownUid;
            return true;
        }
        case 0xF6414A71U: {  // sceKernelFreeFpl(uid, data)
            constexpr uint32_t kUnknownUid = 0x80020198U;
            constexpr uint32_t kIllegalArgument = 0x800200D2U;
            for (auto& pool : fpls_) {
                if (pool.uid != static_cast<int>(a0) || !pool.active)
                    continue;
                if (a1 < pool.base_addr || pool.block_stride == 0U) {
                    v0 = kIllegalArgument;
                    return true;
                }
                const uint32_t offset = a1 - pool.base_addr;
                if (offset % pool.block_stride != 0U) {
                    v0 = kIllegalArgument;
                    return true;
                }
                const size_t index = offset / pool.block_stride;
                if (index >= pool.allocated.size() || !pool.allocated[index]) {
                    v0 = kIllegalArgument;
                    return true;
                }
                pool.allocated[index] = false;
                v0 = 0U;
                return true;
            }
            v0 = kUnknownUid;
            return true;
        }
        case 0xED1410E0U: {  // sceKernelDeleteFpl(uid)
            for (auto& pool : fpls_) {
                if (pool.uid == static_cast<int>(a0) && pool.active) {
                    pool.active = false;
                    v0 = 0U;
                    return true;
                }
            }
            v0 = 0x80020198U;
            return true;
        }

        // Semaphores
        case 0xD6DA4BA1U: {  // sceKernelCreateSema(name, attr, initVal, maxVal, opt)
            HleSema s{};
            s.uid = next_uid_++;
            s.name = a0 ? bus.read_cstring(a0, 32) : "sema";
            s.count = static_cast<int>(a2);
            s.max_count = static_cast<int>(a3);
            s.active = true;
            semas_.push_back(s);
            v0 = static_cast<uint32_t>(s.uid);
            return true;
        }
        case 0x28B6489CU:  // sceKernelDeleteSema
            for (auto& s : semas_)
                if (s.uid == static_cast<int>(a0))
                    s.active = false;
            for (auto& t : threads_) {
                if (t.state == ThreadState::Waiting && t.wait_sema == static_cast<int>(a0)) {
                    t.wait_sema = 0;
                    t.wait_sema_need = 0;
                    t.state = ThreadState::Ready;
                }
            }
            v0 = 0U;
            return true;
        case 0x3F53E640U:  // sceKernelSignalSema(id, count)
            for (auto& s : semas_) {
                if (s.uid == static_cast<int>(a0) && s.active) {
                    s.count = std::min(s.count + static_cast<int>(a1), s.max_count);
                    for (auto& t : threads_) {
                        if (t.state == ThreadState::Waiting && t.wait_sema == s.uid &&
                            s.count >= t.wait_sema_need) {
                            s.count -= t.wait_sema_need;
                            t.wait_sema = 0;
                            t.wait_sema_need = 0;
                            t.state = ThreadState::Ready;
                        }
                    }
                    break;
                }
            }
            v0 = 0U;
            return true;
        case 0x4E3A1105U:    // sceKernelWaitSema
        case 0x6D212BACU:    // sceKernelWaitSemaCB
        case 0x58B1F937U: {  // sceKernelPollSema
            const int need = std::max<int>(1, static_cast<int>(a1));
            for (auto& s : semas_) {
                if (s.uid == static_cast<int>(a0) && s.active) {
                    if (s.count >= need) {
                        s.count -= need;
                        v0 = 0U;
                    } else if (nid == 0x58B1F937U) {
                        v0 = 0x800201A9U;
                    } else {
                        v0 = 0U;
                        // Block and switch only if another thread can run and signal us.
                        if (current_thread_idx_ >= 0 &&
                            static_cast<size_t>(current_thread_idx_) < threads_.size()) {
                            const int prev_idx = current_thread_idx_;
                            auto& cur = threads_[static_cast<size_t>(current_thread_idx_)];
                            cur.state = ThreadState::Waiting;
                            cur.wait_sema = s.uid;
                            cur.wait_sema_need = need;
                            if (schedule_next_thread(cpu) && current_thread_idx_ != prev_idx) {
                                cpu.vblank_yield = 2U;
                                return true;
                            }
                            if (has_timer_waiting_thread(prev_idx)) {
                                // Let on_vblank() wake timer-waiting producer threads.
                                save_active_thread(cpu);
                                cpu.vblank_yield = 1U;
                                return true;
                            }
                            // No other runnable or timer-waiting thread: avoid deadlock.
                            cur.state = ThreadState::Running;
                            cur.wait_sema = 0;
                            cur.wait_sema_need = 0;
                        }
                    }
                    return true;
                }
            }
            v0 = 0U;
            return true;
        }

        // Event flags
        case 0x55C20A00U: {  // sceKernelCreateEventFlag(name, attr, bits, opt)
            HleEventFlag ef{};
            ef.uid = next_uid_++;
            ef.name = a0 ? bus.read_cstring(a0, 32) : "evflag";
            ef.bits = a2;
            ef.active = true;
            evflags_.push_back(ef);
            v0 = static_cast<uint32_t>(ef.uid);
            return true;
        }
        case 0xEF9E4C70U:
            for (auto& ef : evflags_)
                if (ef.uid == static_cast<int>(a0))
                    ef.active = false;
            v0 = 0U;
            return true;
        case 0x1FB15A32U:  // sceKernelSetEventFlag
            for (auto& ef : evflags_)
                if (ef.uid == static_cast<int>(a0) && ef.active)
                    ef.bits |= a1;
            v0 = 0U;
            return true;
        case 0x812346E4U:  // sceKernelClearEventFlag
            for (auto& ef : evflags_)
                if (ef.uid == static_cast<int>(a0) && ef.active)
                    ef.bits &= a1;
            v0 = 0U;
            return true;
        case 0x402FCF22U:    // sceKernelWaitEventFlag
        case 0x328C546AU:    // sceKernelWaitEventFlagCB
        case 0x30FD48F0U: {  // sceKernelPollEventFlag
            for (auto& ef : evflags_) {
                if (ef.uid == static_cast<int>(a0) && ef.active) {
                    const bool or_mode = (a2 & 1U) != 0U;
                    const bool matched = or_mode ? ((ef.bits & a1) != 0U) : ((ef.bits & a1) == a1);
                    if (a3)
                        bus.write32(a3, ef.bits);
                    if (matched) {
                        if (a2 & 0x10U)
                            ef.bits = 0U;
                        else if (a2 & 0x20U)
                            ef.bits &= ~a1;
                        v0 = 0U;
                    } else {
                        v0 = (nid == 0x30FD48F0U) ? 0x800201A6U : 0U;
                    }
                    return true;
                }
            }
            v0 = 0U;
            return true;
        }

        // Mutexes
        case 0xB7D098C6U:    // sceKernelCreateMutex
        case 0x19CFF145U: {  // sceKernelCreateLwMutex
            HleMutex m{};
            m.uid = next_uid_++;
            m.active = true;
            mutexes_.push_back(m);
            v0 = static_cast<uint32_t>(m.uid);
            return true;
        }
        case 0xB011B11FU:  // sceKernelLockMutex
        case 0x6B30100FU:  // sceKernelUnlockMutex
        case 0xF8170FBEU:  // sceKernelDeleteMutex
        case 0xBEA46419U:  // sceKernelLockLwMutex
        case 0x1FC64E09U:  // sceKernelLockLwMutexCB
        case 0x15B6446BU:  // sceKernelUnlockLwMutex
        case 0x60107536U:  // sceKernelDeleteLwMutex
            v0 = 0U;
            return true;

        // System time
        case 0x369ED59DU:  // sceKernelGetSystemTimeLow
            v0 = static_cast<uint32_t>(current_time_us(cpu));
            return true;
        case 0x82BC5777U: {  // sceKernelGetSystemTimeWide
            const uint64_t t = current_time_us(cpu);
            v0 = static_cast<uint32_t>(t & 0xFFFFFFFFULL);
            v1 = static_cast<uint32_t>(t >> 32U);
            return true;
        }
        case 0xDB738F35U: {  // sceKernelGetSystemTime(SceKernelSysClock* t)
            const uint64_t t = current_time_us(cpu);
            if (a0) {
                bus.write32(a0, static_cast<uint32_t>(t & 0xFFFFFFFFULL));
                bus.write32(a0 + 4U, static_cast<uint32_t>(t >> 32U));
            }
            v0 = 0U;
            return true;
        }
        case 0x110DEC9AU:  // sceKernelUSec2SysClock
            if (a1) {
                bus.write32(a1, a0);
                bus.write32(a1 + 4U, 0U);
            }
            v0 = 0U;
            return true;
        case 0xC8CD158CU:  // sceKernelUSec2SysClockWide
            v0 = a0;
            v1 = 0U;
            return true;
        case 0xBA6B92E2U:  // sceKernelSysClock2USec
            if (a0) {
                const uint64_t t = static_cast<uint64_t>(bus.read32(a0)) |
                                   (static_cast<uint64_t>(bus.read32(a0 + 4U)) << 32U);
                if (a1)
                    bus.write32(a1, static_cast<uint32_t>(t / 1000000ULL));
                if (a2)
                    bus.write32(a2, static_cast<uint32_t>(t % 1000000ULL));
            }
            v0 = 0U;
            return true;

        // ================= LoadExecForUser =================
        case 0x05572A5FU:  // sceKernelExitGame
            exit_requested_ = true;
            cpu.halted = 1U;
            v0 = 0U;
            return true;
        case 0x4AC57943U:  // sceKernelRegisterExitCallback
        case 0xBD2F1094U:  // sceKernelLoadExec
            v0 = 0U;
            return true;

        // ================= IoFileMgrForUser =================
        case 0x109F50BCU:    // sceIoOpen(file, flags, mode)
        case 0x89AA9906U: {  // sceIoOpenAsync(file, flags, mode)
            const bool is_async = (nid == 0x89AA9906U);
            std::string path = bus.read_cstring(a0, 256);
            if (const char* trace_path = std::getenv("DRAGON_PSP_TRACE_FILE");
                trace_path && *trace_path) {
                if (FILE* trace = std::fopen(trace_path, "a")) {
                    std::fprintf(trace, "io_open pc=%08X path=%s flags=%08X mode=%08X\n",
                                 cpu.pc, path.c_str(), a1, a2);
                    std::fclose(trace);
                }
            }
            if (path.find(':') == std::string::npos) {
                path = cwd_ + path;
            }
            auto f = std::make_unique<HleFile>();
            f->fd = next_fd_++;
            f->open = true;

            if (path.rfind("disc0:/", 0) == 0 || path.rfind("umd0:", 0) == 0) {
                const std::string sub =
                    (path.rfind("disc0:/", 0) == 0) ? path.substr(7) : path.substr(5);
                if (sub.empty()) {
                    // Opening the device itself ("umd0:" / "disc0:/") is a valid
                    // mount probe. Model it as a raw, read-only view of the disc.
                    f->is_disc = true;
                    f->disc_offset = 0U;
                    f->disc_size = rt.image().disc_total_bytes;
                    const int fd = f->fd;
                    if (is_async) {
                        f->async_result = fd;
                        f->has_async_result = true;
                    }
                    files_.push_back(std::move(f));
                    v0 = static_cast<uint32_t>(fd);
                    return true;
                }
                const IsoEntry* ent = rt.image().find_iso_entry(sub);
                if (!ent || ent->is_dir) {
                    v0 = kPspErrnoNotFound;
                    return true;
                }
                f->is_disc = true;
                f->disc_offset = static_cast<uint64_t>(ent->lba) * 2048ULL;
                f->disc_size = ent->size;
                f->cursor = 0;
                const int fd = f->fd;
                if (is_async) {
                    f->async_result = fd;
                    f->has_async_result = true;
                }
                files_.push_back(std::move(f));
                v0 = static_cast<uint32_t>(fd);
                return true;
            }

            // ms0:/ host file backed by save_dir_
            f->host_path = resolve_ms0_path(path);
            std::error_code ec;
            std::filesystem::create_directories(f->host_path.parent_path(), ec);
            std::ios::openmode mode = std::ios::binary;
            const bool write_flag = (a1 & 0x0002U) != 0U;
            const bool create_flag = (a1 & 0x0200U) != 0U;
            const bool trunc_flag = (a1 & 0x0400U) != 0U;
            mode |= std::ios::in;
            if (write_flag || create_flag)
                mode |= std::ios::out;
            if (trunc_flag)
                mode |= std::ios::trunc;
            if (create_flag && !std::filesystem::exists(f->host_path)) {
                std::ofstream create_touch(f->host_path, std::ios::binary);
            }
            f->host_stream.open(f->host_path, mode);
            if (!f->host_stream.is_open()) {
                v0 = kPspErrnoNotFound;
                return true;
            }
            const int fd = f->fd;
            if (is_async) {
                f->async_result = fd;
                f->has_async_result = true;
            }
            files_.push_back(std::move(f));
            v0 = static_cast<uint32_t>(fd);
            return true;
        }
        case 0x810C4BC3U:    // sceIoClose(fd)
        case 0xFF5940B6U: {  // sceIoCloseAsync(fd)
            const bool is_async = (nid == 0xFF5940B6U);
            for (auto& f : files_) {
                if (f && f->fd == static_cast<int>(a0) && f->open) {
                    f->open = false;
                    if (f->host_stream.is_open())
                        f->host_stream.close();
                    if (is_async) {
                        f->async_result = 0;
                        f->has_async_result = true;
                    }
                    v0 = 0U;
                    return true;
                }
            }
            v0 = kPspErrnoBadf;
            return true;
        }
        case 0x6A638D83U:    // sceIoRead(fd, data, size)
        case 0xA0B5A7C2U: {  // sceIoReadAsync(fd, data, size)
            const bool is_async = (nid == 0xA0B5A7C2U);
            for (auto& f : files_) {
                if (f && f->fd == static_cast<int>(a0) && f->open) {
                    uint32_t bytes_read = 0U;
                    if (f->is_disc) {
                        const uint64_t avail =
                            (f->cursor < f->disc_size) ? (f->disc_size - f->cursor) : 0ULL;
                        const size_t n = static_cast<size_t>(std::min<uint64_t>(avail, a2));
                        if (n > 0) {
                            std::vector<uint8_t> buf(n);
                            if (rt.image().read_disc_bytes(f->disc_offset + f->cursor, buf.data(),
                                                           n)) {
                                bus.write_bytes(a1, buf.data(), n);
                                f->cursor += n;
                                bytes_read = static_cast<uint32_t>(n);
                            }
                        }
                    } else {
                        std::vector<uint8_t> buf(a2);
                        f->host_stream.read(reinterpret_cast<char*>(buf.data()),
                                            static_cast<std::streamsize>(a2));
                        const auto got = static_cast<size_t>(f->host_stream.gcount());
                        if (got > 0)
                            bus.write_bytes(a1, buf.data(), got);
                        f->host_stream.clear();
                        bytes_read = static_cast<uint32_t>(got);
                    }
                    if (is_async) {
                        f->async_result = static_cast<int64_t>(bytes_read);
                        f->has_async_result = true;
                        v0 = 0U;
                    } else {
                        v0 = bytes_read;
                    }
                    return true;
                }
            }
            v0 = kPspErrnoBadf;
            return true;
        }
        case 0x42EC03ACU:    // sceIoWrite(fd, data, size)
        case 0x0FACAB19U: {  // sceIoWriteAsync(fd, data, size)
            const bool is_async = (nid == 0x0FACAB19U);
            if (a0 == 1U || a0 == 2U) {
                // stdout / stderr
                v0 = is_async ? 0U : a2;
                return true;
            }
            for (auto& f : files_) {
                if (f && f->fd == static_cast<int>(a0) && f->open && !f->is_disc) {
                    std::vector<uint8_t> buf(a2);
                    bus.read_bytes(a1, buf.data(), a2);
                    f->host_stream.write(reinterpret_cast<const char*>(buf.data()),
                                         static_cast<std::streamsize>(a2));
                    f->host_stream.flush();
                    if (is_async) {
                        f->async_result = static_cast<int64_t>(a2);
                        f->has_async_result = true;
                        v0 = 0U;
                    } else {
                        v0 = a2;
                    }
                    return true;
                }
            }
            v0 = kPspErrnoBadf;
            return true;
        }
        case 0x27EB27B8U:    // sceIoLseek(fd, offset64 in a2/a3, whence in t0)
        case 0x71B19E77U:    // sceIoLseekAsync(fd, offset64 in a2/a3, whence in t0)
        case 0x68963324U:    // sceIoLseek32(fd, offset in a1, whence in a2)
        case 0x1B385D8FU: {  // sceIoLseek32Async(fd, offset in a1, whence in a2)
            const bool is_32 = (nid == 0x68963324U || nid == 0x1B385D8FU);
            const bool is_async = (nid == 0x71B19E77U || nid == 0x1B385D8FU);
            const int64_t off = is_32
                                    ? static_cast<int64_t>(static_cast<int32_t>(a1))
                                    : static_cast<int64_t>(static_cast<uint64_t>(a2) |
                                                           (static_cast<uint64_t>(a3) << 32U));
            const uint32_t whence = is_32 ? a2 : t0;
            for (auto& f : files_) {
                if (f && f->fd == static_cast<int>(a0) && f->open) {
                    uint64_t new_pos = 0ULL;
                    if (f->is_disc) {
                        int64_t next = static_cast<int64_t>(f->cursor);
                        if (whence == 0U)
                            next = off;
                        else if (whence == 1U)
                            next += off;
                        else if (whence == 2U)
                            next = static_cast<int64_t>(f->disc_size) + off;
                        f->cursor = static_cast<uint64_t>(std::max<int64_t>(0, next));
                        new_pos = f->cursor;
                    } else {
                        std::ios::seekdir dir = std::ios::beg;
                        if (whence == 1U)
                            dir = std::ios::cur;
                        else if (whence == 2U)
                            dir = std::ios::end;
                        f->host_stream.seekg(off, dir);
                        f->host_stream.seekp(off, dir);
                        new_pos = static_cast<uint64_t>(
                            std::max<std::streamoff>(0, f->host_stream.tellg()));
                    }
                    if (is_async) {
                        f->async_result = static_cast<int64_t>(new_pos);
                        f->has_async_result = true;
                        v0 = 0U;
                    } else {
                        v0 = static_cast<uint32_t>(new_pos & 0xFFFFFFFFULL);
                        if (!is_32)
                            v1 = static_cast<uint32_t>(new_pos >> 32U);
                    }
                    return true;
                }
            }
            v0 = kPspErrnoBadf;
            return true;
        }
        case 0xE23EEC33U:    // sceIoWaitAsync(fd, SceInt64* res)
        case 0x35DBD746U:    // sceIoWaitAsyncCB(fd, SceInt64* res)
        case 0x3251EA56U: {  // sceIoPollAsync(fd, SceInt64* res)
            for (auto& f : files_) {
                if (f && f->fd == static_cast<int>(a0) && (f->open || f->has_async_result)) {
                    const uint64_t res = static_cast<uint64_t>(f->async_result);
                    if (a1 != 0U) {
                        bus.write32(a1, static_cast<uint32_t>(res & 0xFFFFFFFFULL));
                        bus.write32(a1 + 4U, static_cast<uint32_t>(res >> 32U));
                    }
                    f->has_async_result = false;
                    v0 = 0U;  // completed
                    return true;
                }
            }
            v0 = kPspErrnoBadf;
            return true;
        }
        case 0xA12A0514U:  // sceIoSetAsyncCallback
        case 0xB293727FU:  // sceIoChangeAsyncPriority
            v0 = 0U;
            return true;
        case 0xACE946E8U: {  // sceIoGetstat(file, SceIoStat* stat)
            std::string path = bus.read_cstring(a0, 256);
            if (path.rfind("disc0:/", 0) == 0) {
                const IsoEntry* ent = rt.image().find_iso_entry(path.substr(7));
                if (!ent) {
                    v0 = kPspErrnoNotFound;
                    return true;
                }
                for (uint32_t i = 0; i < 64U; i += 4U)
                    bus.write32(a1 + i, 0U);
                bus.write32(a1 + 0U, ent->is_dir ? 0x11FFU : 0x21FFU);
                bus.write32(a1 + 4U, ent->is_dir ? 0x10U : 0x20U);
                bus.write32(a1 + 8U, ent->size);
                v0 = 0U;
                return true;
            }
            const auto hp = resolve_ms0_path(path);
            if (!std::filesystem::exists(hp)) {
                v0 = kPspErrnoNotFound;
                return true;
            }
            for (uint32_t i = 0; i < 64U; i += 4U)
                bus.write32(a1 + i, 0U);
            const bool is_dir = std::filesystem::is_directory(hp);
            bus.write32(a1 + 0U, is_dir ? 0x11FFU : 0x21FFU);
            bus.write32(a1 + 4U, is_dir ? 0x10U : 0x20U);
            if (!is_dir) {
                bus.write32(a1 + 8U, static_cast<uint32_t>(std::filesystem::file_size(hp)));
            }
            v0 = 0U;
            return true;
        }
        case 0x55F4717DU:  // sceIoChdir
            cwd_ = bus.read_cstring(a0, 256);
            if (!cwd_.empty() && cwd_.back() != '/')
                cwd_.push_back('/');
            v0 = 0U;
            return true;
        case 0x06A70004U: {  // sceIoMkdir
            std::error_code ec;
            std::filesystem::create_directories(resolve_ms0_path(bus.read_cstring(a0, 256)), ec);
            v0 = 0U;
            return true;
        }
        case 0xF27A9C51U:    // sceIoRemove
        case 0x1117C65FU: {  // sceIoRmdir
            std::error_code ec;
            std::filesystem::remove(resolve_ms0_path(bus.read_cstring(a0, 256)), ec);
            v0 = 0U;
            return true;
        }
        case 0x54F5FB11U:  // sceIoDevctl
            v0 = 0U;
            return true;

        // ================= UtilsForUser / Cache / Libc =================
        case 0x79D1C3FAU:
        case 0x3EE30821U:
        case 0xB435DEC5U:
        case 0x34B9FA9EU:
        case 0xBFA98062U:
        case 0x920F104AU:
        case 0xC2DF770EU:
            v0 = 0U;
            return true;
        case 0x27CC57F0U: {  // sceKernelLibcTime
            const uint32_t t = static_cast<uint32_t>(std::time(nullptr));
            if (a0)
                bus.write32(a0, t);
            v0 = t;
            return true;
        }
        case 0x91E4F6A7U:  // sceKernelLibcClock
            v0 = static_cast<uint32_t>(current_time_us(cpu));
            return true;
        case 0x71EC4271U: {  // sceKernelLibcGettimeofday
            const uint64_t us = current_time_us(cpu);
            if (a0) {
                bus.write32(a0 + 0U, static_cast<uint32_t>(us / 1000000ULL));
                bus.write32(a0 + 4U, static_cast<uint32_t>(us % 1000000ULL));
            }
            v0 = 0U;
            return true;
        }

        // ================= sceRtc =================
        case 0x3F7AD767U: {  // sceRtcGetCurrentTick
            const uint64_t ticks = 63900000000000000ULL + current_time_us(cpu);
            if (a0) {
                bus.write32(a0, static_cast<uint32_t>(ticks & 0xFFFFFFFFULL));
                bus.write32(a0 + 4U, static_cast<uint32_t>(ticks >> 32U));
            }
            v0 = 0U;
            return true;
        }
        case 0xC41C2853U:  // sceRtcGetTickResolution
            v0 = 1000000U;
            return true;
        case 0x4CFA57B0U:    // sceRtcGetCurrentClock
        case 0xE7C27D1BU: {  // sceRtcGetCurrentClockLocalTime
            if (a0) {
                const std::time_t now = std::time(nullptr);
                std::tm tm_val{};
#if defined(_WIN32)
                localtime_s(&tm_val, &now);
#else
                localtime_r(&now, &tm_val);
#endif
                bus.write16(a0 + 0U, static_cast<uint16_t>(tm_val.tm_year + 1900));
                bus.write16(a0 + 2U, static_cast<uint16_t>(tm_val.tm_mon + 1));
                bus.write16(a0 + 4U, static_cast<uint16_t>(tm_val.tm_mday));
                bus.write16(a0 + 6U, static_cast<uint16_t>(tm_val.tm_hour));
                bus.write16(a0 + 8U, static_cast<uint16_t>(tm_val.tm_min));
                bus.write16(a0 + 10U, static_cast<uint16_t>(tm_val.tm_sec));
                bus.write32(a0 + 12U, 0U);
            }
            v0 = 0U;
            return true;
        }

        // ================= scePower =================
        case 0x2085D15DU:
            v0 = 100U;
            return true;  // Battery 100%
        case 0x0AFD0D8BU:
            v0 = 1U;
            return true;  // Battery exists
        case 0x87440F5EU:
            v0 = 1U;
            return true;   // AC online
        case 0x737486F2U:  // scePowerSetClockFrequency
            if (a1 > 0)
                cpu_freq_mhz_ = a1;
            if (a2 > 0)
                bus_freq_mhz_ = a2;
            v0 = 0U;
            return true;
        case 0xFEE03A2FU:
            v0 = cpu_freq_mhz_;
            return true;
        case 0x478FE6F5U:
            v0 = bus_freq_mhz_;
            return true;
        case 0x04B7766EU:
        case 0xEFD3C963U:
            v0 = 0U;
            return true;

        // ================= sceUmdUser =================
        case 0x46EBB729U:
            v0 = 1U;
            return true;  // UMD present
        case 0xC6183D47U:
            v0 = 0U;
            return true;  // Activate OK
        case 0xE83742BAU:
            v0 = 0U;
            return true;  // Deactivate OK
        case 0x8EF08FCEU:
        case 0x56202973U:
        case 0x4A9E5E29U:
            v0 = 0U;
            return true;
        case 0x6B4A146CU:
            v0 = 0x22U;
            return true;  // PSP_UMD_PRESENT (0x02) | PSP_UMD_READY (0x20)
        case 0xAEE7404DU:
        case 0xBD2BDE07U:
        case 0x20628E6FU:
            v0 = 0U;
            return true;

        // ================= sceUtility =================
        case 0xA5DA2406U: {  // sceUtilityGetSystemParamInt(id, val*)
            uint32_t val = 0U;
            if (a0 == 8U)
                val = 1U;  // Language = English (1)
            else if (a0 == 9U)
                val = 1U;  // Button assignment = X confirm
            if (a1)
                bus.write32(a1, val);
            v0 = 0U;
            return true;
        }
        case 0x34B78343U: {  // sceUtilityGetSystemParamString(id, str, len)
            const char* nick = "DragonPSP";
            if (a1 && a2 > 0) {
                const size_t n = std::min<size_t>(std::strlen(nick) + 1U, a2);
                bus.write_bytes(a1, nick, n);
            }
            v0 = 0U;
            return true;
        }
        case 0x2A2B3DE0U:
        case 0xE49BFE92U:
        case 0xC629AF26U:
            v0 = 0U;
            return true;
        case 0x50C4CD57U: {  // sceUtilitySavedataInitStart(SceUtilitySavedataParam* params)
            if (a0 != 0U) {
                const uint32_t mode = bus.read32(a0 + 0x30U);
                // PSP_UTILITY_SAVEDATA_AUTOLOAD(0) / LOAD(4) / LISTLOAD(8) / READ(16):
                // report no existing save data when none is present; other modes succeed.
                uint32_t res = 0U;
                if (mode == 0U || mode == 4U || mode == 8U || mode == 16U) {
                    res = 0x80110327U;  // SCE_UTILITY_SAVEDATA_ERROR_LOAD_NO_DATA
                }
                bus.write32(a0 + 0x1CU, res);  // pspUtilityDialogCommon::result
            }
            savedata_status_ = 2U;  // PSP_UTILITY_DIALOG_VISIBLE
            v0 = 0U;
            return true;
        }
        case 0xD4B95FFBU:  // sceUtilitySavedataUpdate(n)
            if (savedata_status_ == 1U)
                savedata_status_ = 2U;
            else if (savedata_status_ == 2U)
                savedata_status_ = 3U;  // PSP_UTILITY_DIALOG_QUIT
            v0 = 0U;
            return true;
        case 0x9790B33CU:  // sceUtilitySavedataShutdownStart
            if (savedata_status_ != 0U)
                savedata_status_ = 4U;  // PSP_UTILITY_DIALOG_FINISHED
            v0 = 0U;
            return true;
        case 0x8874DBE0U: {  // sceUtilitySavedataGetStatus
            const uint32_t st = savedata_status_;
            if (savedata_status_ == 4U)
                savedata_status_ = 0U;  // PSP_UTILITY_DIALOG_NONE on next query
            v0 = st;
            return true;
        }
        case 0x2AD8E239U: {  // sceUtilityMsgDialogInitStart(pspUtilityMsgDialogParams* params)
            if (a0 != 0U) {
                bus.write32(a0 + 0x1CU, 0U);  // pspUtilityDialogCommon::result
            }
            msgdialog_status_ = 2U;  // PSP_UTILITY_DIALOG_VISIBLE
            v0 = 0U;
            return true;
        }
        case 0x95FC253BU:  // sceUtilityMsgDialogUpdate(n)
            if (msgdialog_status_ == 1U)
                msgdialog_status_ = 2U;
            else if (msgdialog_status_ == 2U)
                msgdialog_status_ = 3U;  // PSP_UTILITY_DIALOG_QUIT
            v0 = 0U;
            return true;
        case 0x67AF3428U:  // sceUtilityMsgDialogShutdownStart
        case 0x4928BD96U:  // sceUtilityMsgDialogAbort
            if (msgdialog_status_ != 0U)
                msgdialog_status_ = 4U;  // PSP_UTILITY_DIALOG_FINISHED
            v0 = 0U;
            return true;
        case 0x9A1C91D7U: {  // sceUtilityMsgDialogGetStatus
            const uint32_t st = msgdialog_status_;
            if (msgdialog_status_ == 4U)
                msgdialog_status_ = 0U;
            v0 = st;
            return true;
        }

        // ================= ModuleMgr / InterruptManager / Stdio =================
        case 0x977DE386U:  // sceKernelLoadModule(path, flags, opt)
        case 0xB7F46618U:  // sceKernelLoadModuleByID(fid, flags, opt)
            // Secondary PRX loading is not performed yet; hand out a unique module id.
            v0 = static_cast<uint32_t>(next_uid_++);
            return true;
        case 0x50F0C1ECU:  // sceKernelStartModule(modid, argsize, argp, status, opt)
            if (a3)
                bus.write32(a3, module_status_);
            v0 = 0U;
            return true;
        case 0xD1FF982AU:
        case 0x2E0911AAU:
        case 0xCC1D3699U:
        case 0xD675EBB8U:
        case 0xCA04A2B9U:
        case 0xD61E6961U:
        case 0xFB8E22ECU:
        case 0x8A389411U:
            v0 = 0U;
            return true;
        case 0x172D316EU:
            v0 = 0U;
            return true;
        case 0xA6BAB2E9U:
            v0 = 1U;
            return true;
        case 0xF78BA90AU:
            v0 = 2U;
            return true;

        default:
            return false;
    }
}

namespace {
constexpr uint32_t kHleStateTag = 0x53504854U;  // "THPS" little-endian tag, marks the payload start
}  // namespace

void PspHle::save_state(dragon::StateWriter& w) const {
    w.write_u32(kHleStateTag);

    w.write_u32(static_cast<uint32_t>(threads_.size()));
    for (const auto& t : threads_) {
        w.write_i32(t.id);
        w.write_string(t.name);
        w.write_u8(static_cast<uint8_t>(t.state));
        w.write_i32(t.init_priority);
        w.write_i32(t.priority);
        w.write_u32(t.attr);
        w.write_u32(t.entry_pc);
        w.write_u32(t.stack_base);
        w.write_u32(t.stack_addr);
        w.write_u32(t.stack_size);
        w.write_u64(t.wake_time_us);
        w.write_i32(t.wait_sema);
        w.write_i32(t.wait_sema_need);
        w.write_i32(t.wait_evflag);
        w.write_u32(t.wait_evflag_bits);
        w.write_u32(t.wait_evflag_mode);
        w.write_u32(t.wait_evflag_out_addr);
        w.write_blob(&t.saved_ctx, sizeof(t.saved_ctx));
    }
    w.write_i32(current_thread_idx_);
    w.write_i32(next_uid_);

    w.write_u32(static_cast<uint32_t>(mem_blocks_.size()));
    for (const auto& m : mem_blocks_) {
        w.write_i32(m.uid);
        w.write_string(m.name);
        w.write_u32(m.addr);
        w.write_u32(m.size);
        w.write_bool(m.active);
    }

    w.write_u32(static_cast<uint32_t>(semas_.size()));
    for (const auto& s : semas_) {
        w.write_i32(s.uid);
        w.write_string(s.name);
        w.write_i32(s.count);
        w.write_i32(s.max_count);
        w.write_bool(s.active);
    }

    w.write_u32(static_cast<uint32_t>(evflags_.size()));
    for (const auto& e : evflags_) {
        w.write_i32(e.uid);
        w.write_string(e.name);
        w.write_u32(e.bits);
        w.write_bool(e.active);
    }

    w.write_u32(static_cast<uint32_t>(mutexes_.size()));
    for (const auto& mu : mutexes_) {
        w.write_i32(mu.uid);
        w.write_string(mu.name);
        w.write_i32(mu.count);
        w.write_i32(mu.owner_tid);
        w.write_bool(mu.active);
    }

    w.write_u32(static_cast<uint32_t>(fpls_.size()));
    for (const auto& fpl : fpls_) {
        w.write_i32(fpl.uid);
        w.write_string(fpl.name);
        w.write_u32(fpl.base_addr);
        w.write_u32(fpl.block_size);
        w.write_u32(fpl.block_stride);
        w.write_u32(static_cast<uint32_t>(fpl.allocated.size()));
        for (bool b : fpl.allocated)
            w.write_bool(b);
        w.write_bool(fpl.active);
    }

    w.write_u32(static_cast<uint32_t>(alarms_.size()));
    for (const auto& a : alarms_) {
        w.write_i32(a.uid);
        w.write_i32(a.thread_uid);
        w.write_i32(a.resume_thread_uid);
        w.write_u64(a.deadline_us);
        w.write_bool(a.active);
    }

    w.write_u32(static_cast<uint32_t>(vtimers_.size()));
    for (const auto& vt : vtimers_) {
        w.write_i32(vt.uid);
        w.write_string(vt.name);
        w.write_bool(vt.active);
        w.write_bool(vt.running);
        w.write_u64(vt.start_us);
        w.write_u64(vt.elapsed_us);
    }

    // Open file/directory handles: only accounting fields are preserved (see
    // header comment on save_state/load_state). The host fstream is not
    // serialized and is reopened by the guest as needed after a load.
    w.write_u32(static_cast<uint32_t>(files_.size()));
    for (const auto& fptr : files_) {
        const HleFile& f = *fptr;
        w.write_i32(f.fd);
        w.write_bool(f.open);
        w.write_bool(f.is_disc);
        w.write_u64(f.disc_offset);
        w.write_u64(f.disc_size);
        w.write_u64(f.cursor);
        w.write_i32(static_cast<int32_t>(f.async_result));
        w.write_bool(f.has_async_result);
        w.write_string(f.host_path.string());
    }
    w.write_i32(next_fd_);

    w.write_u32(static_cast<uint32_t>(dirs_.size()));
    for (const auto& d : dirs_) {
        w.write_i32(d.dd);
        w.write_bool(d.open);
        w.write_u32(static_cast<uint32_t>(d.entries.size()));
        for (const auto& entry : d.entries) {
            w.write_string(entry.first);
            w.write_u32(entry.second);
        }
        w.write_u64(static_cast<uint64_t>(d.index));
    }

    w.write_u32(input_.buttons);
    w.write_u8(input_.lx);
    w.write_u8(input_.ly);
    w.write_u32(prev_buttons_);
    w.write_u32(sampling_cycle_);
    w.write_u32(sampling_mode_);
    w.write_u32(display_mode_);
    w.write_u32(vblank_count_);
    w.write_u64(syscalls_handled_);
    w.write_u32(cpu_freq_mhz_);
    w.write_u32(bus_freq_mhz_);
    w.write_bool(exit_requested_);
    w.write_bool(module_return_pending_);
    w.write_bool(module_started_);
    w.write_u32(module_status_);
    w.write_i32(module_thread_id_);
    w.write_u32(savedata_status_);
    w.write_u32(msgdialog_status_);
    w.write_string(cwd_);
}

bool PspHle::load_state(dragon::StateReader& r) {
    uint32_t tag = 0;
    if (!r.read_u32(tag) || tag != kHleStateTag)
        return false;

    uint32_t thread_count = 0;
    if (!r.read_u32(thread_count))
        return false;
    std::vector<HleThread> threads;
    threads.reserve(thread_count);
    for (uint32_t i = 0; i < thread_count; ++i) {
        HleThread t{};
        uint8_t state8 = 0;
        std::vector<uint8_t> ctx_blob;
        if (!r.read_i32(t.id) || !r.read_string(t.name) || !r.read_u8(state8) ||
            !r.read_i32(t.init_priority) || !r.read_i32(t.priority) || !r.read_u32(t.attr) ||
            !r.read_u32(t.entry_pc) || !r.read_u32(t.stack_base) || !r.read_u32(t.stack_addr) ||
            !r.read_u32(t.stack_size) || !r.read_u64(t.wake_time_us) || !r.read_i32(t.wait_sema) ||
            !r.read_i32(t.wait_sema_need) || !r.read_i32(t.wait_evflag) ||
            !r.read_u32(t.wait_evflag_bits) || !r.read_u32(t.wait_evflag_mode) ||
            !r.read_u32(t.wait_evflag_out_addr) || !r.read_blob(ctx_blob)) {
            return false;
        }
        if (ctx_blob.size() != sizeof(t.saved_ctx))
            return false;
        t.state = static_cast<ThreadState>(state8);
        std::memcpy(&t.saved_ctx, ctx_blob.data(), sizeof(t.saved_ctx));
        threads.push_back(std::move(t));
    }

    int32_t current_thread_idx = -1;
    int32_t next_uid = 0;
    if (!r.read_i32(current_thread_idx) || !r.read_i32(next_uid))
        return false;

    uint32_t mem_block_count = 0;
    if (!r.read_u32(mem_block_count))
        return false;
    std::vector<HleMemBlock> mem_blocks;
    mem_blocks.reserve(mem_block_count);
    for (uint32_t i = 0; i < mem_block_count; ++i) {
        HleMemBlock m{};
        if (!r.read_i32(m.uid) || !r.read_string(m.name) || !r.read_u32(m.addr) ||
            !r.read_u32(m.size) || !r.read_bool(m.active))
            return false;
        mem_blocks.push_back(std::move(m));
    }

    uint32_t sema_count = 0;
    if (!r.read_u32(sema_count))
        return false;
    std::vector<HleSema> semas;
    semas.reserve(sema_count);
    for (uint32_t i = 0; i < sema_count; ++i) {
        HleSema s{};
        if (!r.read_i32(s.uid) || !r.read_string(s.name) || !r.read_i32(s.count) ||
            !r.read_i32(s.max_count) || !r.read_bool(s.active))
            return false;
        semas.push_back(std::move(s));
    }

    uint32_t evflag_count = 0;
    if (!r.read_u32(evflag_count))
        return false;
    std::vector<HleEventFlag> evflags;
    evflags.reserve(evflag_count);
    for (uint32_t i = 0; i < evflag_count; ++i) {
        HleEventFlag e{};
        if (!r.read_i32(e.uid) || !r.read_string(e.name) || !r.read_u32(e.bits) ||
            !r.read_bool(e.active))
            return false;
        evflags.push_back(std::move(e));
    }

    uint32_t mutex_count = 0;
    if (!r.read_u32(mutex_count))
        return false;
    std::vector<HleMutex> mutexes;
    mutexes.reserve(mutex_count);
    for (uint32_t i = 0; i < mutex_count; ++i) {
        HleMutex mu{};
        if (!r.read_i32(mu.uid) || !r.read_string(mu.name) || !r.read_i32(mu.count) ||
            !r.read_i32(mu.owner_tid) || !r.read_bool(mu.active))
            return false;
        mutexes.push_back(std::move(mu));
    }

    uint32_t fpl_count = 0;
    if (!r.read_u32(fpl_count))
        return false;
    std::vector<HleFpl> fpls;
    fpls.reserve(fpl_count);
    for (uint32_t i = 0; i < fpl_count; ++i) {
        HleFpl fpl{};
        uint32_t alloc_count = 0;
        if (!r.read_i32(fpl.uid) || !r.read_string(fpl.name) || !r.read_u32(fpl.base_addr) ||
            !r.read_u32(fpl.block_size) || !r.read_u32(fpl.block_stride) || !r.read_u32(alloc_count))
            return false;
        fpl.allocated.resize(alloc_count);
        for (uint32_t j = 0; j < alloc_count; ++j) {
            bool b = false;
            if (!r.read_bool(b))
                return false;
            fpl.allocated[j] = b;
        }
        if (!r.read_bool(fpl.active))
            return false;
        fpls.push_back(std::move(fpl));
    }

    uint32_t alarm_count = 0;
    if (!r.read_u32(alarm_count))
        return false;
    std::vector<HleAlarm> alarms;
    alarms.reserve(alarm_count);
    for (uint32_t i = 0; i < alarm_count; ++i) {
        HleAlarm a{};
        if (!r.read_i32(a.uid) || !r.read_i32(a.thread_uid) || !r.read_i32(a.resume_thread_uid) ||
            !r.read_u64(a.deadline_us) || !r.read_bool(a.active))
            return false;
        alarms.push_back(std::move(a));
    }

    uint32_t vtimer_count = 0;
    if (!r.read_u32(vtimer_count))
        return false;
    std::vector<HleVTimer> vtimers;
    vtimers.reserve(vtimer_count);
    for (uint32_t i = 0; i < vtimer_count; ++i) {
        HleVTimer vt{};
        if (!r.read_i32(vt.uid) || !r.read_string(vt.name) || !r.read_bool(vt.active) ||
            !r.read_bool(vt.running) || !r.read_u64(vt.start_us) || !r.read_u64(vt.elapsed_us))
            return false;
        vtimers.push_back(std::move(vt));
    }

    uint32_t file_count = 0;
    if (!r.read_u32(file_count))
        return false;
    std::vector<std::unique_ptr<HleFile>> files;
    files.reserve(file_count);
    for (uint32_t i = 0; i < file_count; ++i) {
        auto f = std::make_unique<HleFile>();
        int32_t async_result32 = 0;
        std::string host_path_str;
        if (!r.read_i32(f->fd) || !r.read_bool(f->open) || !r.read_bool(f->is_disc) ||
            !r.read_u64(f->disc_offset) || !r.read_u64(f->disc_size) || !r.read_u64(f->cursor) ||
            !r.read_i32(async_result32) || !r.read_bool(f->has_async_result) ||
            !r.read_string(host_path_str))
            return false;
        f->async_result = async_result32;
        f->host_path = host_path_str;
        // The host fstream is intentionally not reopened here; the accounting
        // fields above are restored for inspection/tests, but `open` is
        // cleared since no live handle exists after a load_state().
        f->open = false;
        files.push_back(std::move(f));
    }
    int32_t next_fd = 3;
    if (!r.read_i32(next_fd))
        return false;

    uint32_t dir_count = 0;
    if (!r.read_u32(dir_count))
        return false;
    std::vector<HleDir> dirs;
    dirs.reserve(dir_count);
    for (uint32_t i = 0; i < dir_count; ++i) {
        HleDir d{};
        uint32_t entry_count = 0;
        if (!r.read_i32(d.dd) || !r.read_bool(d.open) || !r.read_u32(entry_count))
            return false;
        d.entries.reserve(entry_count);
        for (uint32_t j = 0; j < entry_count; ++j) {
            std::string name;
            uint32_t size = 0;
            if (!r.read_string(name) || !r.read_u32(size))
                return false;
            d.entries.emplace_back(std::move(name), size);
        }
        uint64_t idx = 0;
        if (!r.read_u64(idx))
            return false;
        d.index = static_cast<size_t>(idx);
        dirs.push_back(std::move(d));
    }

    PspInputState input{};
    uint8_t lx = 128;
    uint8_t ly = 128;
    uint32_t prev_buttons = 0;
    uint32_t sampling_cycle = 0;
    uint32_t sampling_mode = 1;
    uint32_t display_mode = 0;
    uint32_t vblank_count = 0;
    uint64_t syscalls_handled = 0;
    uint32_t cpu_freq_mhz = 222U;
    uint32_t bus_freq_mhz = 111U;
    bool exit_requested = false;
    bool module_return_pending = false;
    bool module_started = false;
    uint32_t module_status = 0;
    int32_t module_thread_id = 0;
    uint32_t savedata_status = 0;
    uint32_t msgdialog_status = 0;
    std::string cwd;
    if (!r.read_u32(input.buttons) || !r.read_u8(lx) || !r.read_u8(ly) ||
        !r.read_u32(prev_buttons) || !r.read_u32(sampling_cycle) || !r.read_u32(sampling_mode) ||
        !r.read_u32(display_mode) || !r.read_u32(vblank_count) || !r.read_u64(syscalls_handled) ||
        !r.read_u32(cpu_freq_mhz) || !r.read_u32(bus_freq_mhz) || !r.read_bool(exit_requested) ||
        !r.read_bool(module_return_pending) || !r.read_bool(module_started) ||
        !r.read_u32(module_status) || !r.read_i32(module_thread_id) ||
        !r.read_u32(savedata_status) || !r.read_u32(msgdialog_status) || !r.read_string(cwd)) {
        return false;
    }
    input.lx = lx;
    input.ly = ly;

    // Everything decoded successfully into local staging containers: commit.
    threads_ = std::move(threads);
    current_thread_idx_ = current_thread_idx;
    next_uid_ = next_uid;
    mem_blocks_ = std::move(mem_blocks);
    semas_ = std::move(semas);
    evflags_ = std::move(evflags);
    mutexes_ = std::move(mutexes);
    fpls_ = std::move(fpls);
    alarms_ = std::move(alarms);
    vtimers_ = std::move(vtimers);
    files_ = std::move(files);
    next_fd_ = next_fd;
    dirs_ = std::move(dirs);
    input_ = input;
    prev_buttons_ = prev_buttons;
    sampling_cycle_ = sampling_cycle;
    sampling_mode_ = sampling_mode;
    display_mode_ = display_mode;
    vblank_count_ = vblank_count;
    syscalls_handled_ = syscalls_handled;
    cpu_freq_mhz_ = cpu_freq_mhz;
    bus_freq_mhz_ = bus_freq_mhz;
    exit_requested_ = exit_requested;
    module_return_pending_ = module_return_pending;
    module_started_ = module_started;
    module_status_ = module_status;
    module_thread_id_ = module_thread_id;
    savedata_status_ = savedata_status;
    msgdialog_status_ = msgdialog_status;
    cwd_ = std::move(cwd);
    return true;
}

}  // namespace dragon::psp
