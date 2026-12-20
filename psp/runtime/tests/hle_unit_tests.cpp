#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#include "psp/runtime.h"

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

void test_display_ctrl_mem_audio_hle() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();

    // 1. sceKernelAllocPartitionMemory + sceKernelGetBlockHeadAddr
    cpu.gpr[4] = 2U;     // user partition
    cpu.gpr[5] = 0U;     // name
    cpu.gpr[6] = 0U;     // low
    cpu.gpr[7] = 4096U;  // size
    CHECK(hle.dispatch_nid(rt, cpu, 0x237DBD4FU));
    const uint32_t uid = cpu.gpr[2];
    CHECK(uid >= 0x100U);

    cpu.gpr[4] = uid;
    CHECK(hle.dispatch_nid(rt, cpu, 0x9D9A5BA1U));
    const uint32_t blk_addr = cpu.gpr[2];
    CHECK(blk_addr >= 0x08900000U);

    // 2. sceCtrlReadBufferPositive
    PspInputState inp{};
    inp.buttons = kPspCtrlCross | kPspCtrlRight;
    inp.lx = 220;
    inp.ly = 64;
    hle.set_input(inp);
    cpu.gpr[4] = blk_addr;
    cpu.gpr[5] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x1F803938U));
    CHECK(rt.bus().read32(blk_addr + 4U) == (kPspCtrlCross | kPspCtrlRight));
    CHECK(rt.bus().read8(blk_addr + 8U) == 220U);
    CHECK(rt.bus().read8(blk_addr + 9U) == 64U);

    // 3. sceDisplaySetFrameBuf + sceDisplayWaitVblankStart
    cpu.gpr[4] = 0x04000000U;
    cpu.gpr[5] = 512U;
    cpu.gpr[6] = 3U;  // RGBA8888
    CHECK(hle.dispatch_nid(rt, cpu, 0x289D82FEU));
    CHECK(rt.ge().display_top_addr() == 0x04000000U);
    CHECK(hle.dispatch_nid(rt, cpu, 0x984C27E7U));
    CHECK(cpu.vblank_yield == 1U);

    // 4. sceAudioChReserve + sceAudioOutput
    cpu.gpr[4] = 0xFFFFFFFFU;  // auto channel
    cpu.gpr[5] = 64U;          // 64 samples
    cpu.gpr[6] = 0U;           // stereo
    CHECK(hle.dispatch_nid(rt, cpu, 0x5EC81C55U));
    const int ch = static_cast<int>(cpu.gpr[2]);
    CHECK(ch >= 0);

    for (uint32_t i = 0; i < 128U; ++i) {
        rt.bus().write16(blk_addr + 256U + i * 2U, 10000U);
    }
    cpu.gpr[4] = static_cast<uint32_t>(ch);
    cpu.gpr[5] = 0x8000U;
    cpu.gpr[6] = blk_addr + 256U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x8C1009B2U));
    CHECK(rt.audio().queued_frames() == 64U);
}

void test_ms0_file_io_hle() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();

    const auto tmp_dir = std::filesystem::temp_directory_path() / "dragon_psp_hle_io_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    hle.set_save_dir(tmp_dir);

    const uint32_t path_addr = 0x08901000U;
    const uint32_t data_addr = 0x08901100U;
    const uint32_t read_addr = 0x08901200U;
    const char* guest_path = "ms0:/SAVEDATA/test.bin";
    const char* payload = "DRAGON_PSP_OK";
    rt.bus().write_bytes(path_addr, guest_path, std::strlen(guest_path) + 1U);
    rt.bus().write_bytes(data_addr, payload, std::strlen(payload));

    // sceIoOpen (write | create | trunc)
    cpu.gpr[4] = path_addr;
    cpu.gpr[5] = 0x0602U;
    cpu.gpr[6] = 0777U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x109F50BCU));
    const uint32_t fd = cpu.gpr[2];
    CHECK(static_cast<int32_t>(fd) >= 3);

    // sceIoWrite
    cpu.gpr[4] = fd;
    cpu.gpr[5] = data_addr;
    cpu.gpr[6] = static_cast<uint32_t>(std::strlen(payload));
    CHECK(hle.dispatch_nid(rt, cpu, 0x42EC03ACU));
    CHECK(cpu.gpr[2] == std::strlen(payload));

    // sceIoClose
    cpu.gpr[4] = fd;
    CHECK(hle.dispatch_nid(rt, cpu, 0x810C4BC3U));

    // Reopen read-only and verify content
    cpu.gpr[4] = path_addr;
    cpu.gpr[5] = 0x0001U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x109F50BCU));
    const uint32_t fd2 = cpu.gpr[2];
    CHECK(static_cast<int32_t>(fd2) >= 3);

    cpu.gpr[4] = fd2;
    cpu.gpr[5] = read_addr;
    cpu.gpr[6] = static_cast<uint32_t>(std::strlen(payload));
    CHECK(hle.dispatch_nid(rt, cpu, 0x6A638D83U));
    CHECK(cpu.gpr[2] == std::strlen(payload));

    char out_buf[32] = {};
    rt.bus().read_bytes(read_addr, out_buf, std::strlen(payload));
    CHECK(std::strcmp(out_buf, payload) == 0);

    cpu.gpr[4] = fd2;
    hle.dispatch_nid(rt, cpu, 0x810C4BC3U);
    std::filesystem::remove_all(tmp_dir, ec);
}

void test_fixed_pool_hle() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();
    auto& bus = rt.bus();
    constexpr uint32_t kStack = 0x08903000U;
    constexpr uint32_t kOut = 0x08903100U;
    constexpr uint32_t kName = 0x08903200U;
    const char pool_name[] = "fifa_pool";
    bus.write_bytes(kName, pool_name, sizeof(pool_name));

    // The PSP HLE import convention used by this runtime supplies the fifth
    // argument in t0 (matching sceKernelCreateThread's attr handling).
    cpu.gpr[29] = kStack;
    cpu.gpr[4] = kName;
    cpu.gpr[5] = 2U;       // user partition
    cpu.gpr[6] = 0U;       // attributes
    cpu.gpr[7] = 32U;      // block size
    cpu.gpr[8] = 2U;
    bus.write32(kStack + 16U, 0U);
    bus.write32(kStack + 20U, 0U);  // options
    CHECK(hle.dispatch_nid(rt, cpu, 0xC07BB470U));
    const uint32_t fpl = cpu.gpr[2];
    CHECK(fpl >= 0x100U);

    cpu.gpr[4] = fpl;
    cpu.gpr[5] = kOut;
    CHECK(hle.dispatch_nid(rt, cpu, 0xD979E9BFU));
    CHECK(cpu.gpr[2] == 0U);
    const uint32_t block0 = bus.read32(kOut);
    CHECK(block0 >= 0x09000000U);
    CHECK(block0 % 4U == 0U);

    CHECK(hle.dispatch_nid(rt, cpu, 0x623AE665U));
    const uint32_t block1 = bus.read32(kOut);
    CHECK(cpu.gpr[2] == 0U);
    CHECK(block1 == block0 + 32U);

    bus.write32(kOut, 0xDEADBEEFU);
    CHECK(hle.dispatch_nid(rt, cpu, 0x623AE665U));
    CHECK(cpu.gpr[2] == 0x800201A9U);
    CHECK(bus.read32(kOut) == 0xDEADBEEFU);

    cpu.gpr[5] = block0;
    CHECK(hle.dispatch_nid(rt, cpu, 0xF6414A71U));
    CHECK(cpu.gpr[2] == 0U);
    cpu.gpr[5] = kOut;
    CHECK(hle.dispatch_nid(rt, cpu, 0x623AE665U));
    CHECK(cpu.gpr[2] == 0U);
    CHECK(bus.read32(kOut) == block0);

    cpu.gpr[4] = fpl;
    CHECK(hle.dispatch_nid(rt, cpu, 0xED1410E0U));
    CHECK(cpu.gpr[2] == 0U);
    cpu.gpr[5] = kOut;
    CHECK(hle.dispatch_nid(rt, cpu, 0xD979E9BFU));
    CHECK(cpu.gpr[2] == 0x80020198U);
}

void test_alarm_hle_dispatches_handler() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();
    constexpr uint32_t kMainPc = 0x08804100U;
    constexpr uint32_t kHandlerPc = 0x08805200U;
    constexpr uint32_t kCommon = 0x08904000U;
    hle.reset();
    hle.init_main_thread(cpu, kMainPc, 0x09FFF000U, 0xC150U);

    cpu.gpr[4] = 10000U;
    cpu.gpr[5] = kHandlerPc;
    cpu.gpr[6] = kCommon;
    CHECK(hle.dispatch_nid(rt, cpu, 0x6652B8CAU));
    CHECK(cpu.gpr[2] >= 0x100U);

    hle.on_vblank(cpu);
    CHECK(cpu.pc == kHandlerPc);
    CHECK(cpu.gpr[4] == kCommon);
    CHECK(cpu.gpr[29] >= 0x09000000U);
    CHECK(hle.dispatch_nid(rt, cpu, 0xEDBA5844U));
    CHECK(cpu.gpr[2] == 0U);

    cpu.pc = PspHle::kModuleReturnStub;
    cpu.npc = PspHle::kModuleReturnStub + 4U;
    hle.on_module_return(rt, cpu);
    CHECK(cpu.pc == kMainPc);
}

void test_module_start_return_schedules_thread() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();
    hle.reset();
    hle.init_main_thread(cpu, 0x08804100U, 0x09FFF000U, 0xC150U);
    CHECK(cpu.gpr[31] == PspHle::kModuleReturnStub);
    CHECK(cpu.gpr[28] == 0xC150U);
    CHECK(cpu.gpr[4] == 0U);
    CHECK(cpu.gpr[5] == 0U);

    // Create and start a worker thread from inside module_start.
    cpu.gpr[4] = 0U;
    cpu.gpr[5] = 0x08805000U;
    cpu.gpr[6] = 16U;
    cpu.gpr[7] = 0x1000U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x446D8DE6U));
    const uint32_t tid = cpu.gpr[2];
    cpu.gpr[4] = tid;
    cpu.gpr[5] = 0U;
    cpu.gpr[6] = 0U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xF475845DU));

    // module_start returns to the guest stub; HLE retires it and switches.
    cpu.pc = PspHle::kModuleReturnStub;
    cpu.npc = PspHle::kModuleReturnStub + 4U;
    hle.on_module_return(rt, cpu);
    CHECK(hle.module_started());
    CHECK(hle.module_status() == 0U);
    CHECK(!cpu.halted);
    CHECK(cpu.pc == 0x08805000U);

    // StartModule writes a status word and succeeds.
    const uint32_t status_addr = 0x08902000U;
    cpu.gpr[4] = 1U;
    cpu.gpr[5] = 0U;
    cpu.gpr[6] = 0U;
    cpu.gpr[7] = status_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x50F0C1ECU));
    CHECK(cpu.gpr[2] == 0U);
    CHECK(rt.bus().read32(status_addr) == 0U);
}

void test_module_return_syscall_marks_pending() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();
    hle.reset();
    cpu.vblank_yield = 0U;
    hle.handle_syscall(rt, cpu, PspHle::kModuleReturnSyscall);
    CHECK(hle.module_return_pending());
    CHECK(cpu.vblank_yield == 1U);
    CHECK(cpu.gpr[2] == 0U);
}

void test_async_file_io_and_kernel_memset() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();

    const auto tmp_dir = std::filesystem::temp_directory_path() / "dragon_psp_hle_async_io_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    hle.set_save_dir(tmp_dir);

    const uint32_t path_addr = 0x08903000U;
    const uint32_t data_addr = 0x08903100U;
    const uint32_t read_addr = 0x08903200U;
    const uint32_t res_addr = 0x08903300U;
    const char* guest_path = "ms0:/SAVEDATA/async.bin";
    const char* payload = "ASYNC_PSP_IO";
    rt.bus().write_bytes(path_addr, guest_path, std::strlen(guest_path) + 1U);
    rt.bus().write_bytes(data_addr, payload, std::strlen(payload));

    // sceIoOpenAsync
    cpu.gpr[4] = path_addr;
    cpu.gpr[5] = 0x0602U;
    cpu.gpr[6] = 0777U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x89AA9906U));
    const uint32_t fd = cpu.gpr[2];
    CHECK(static_cast<int32_t>(fd) >= 3);

    // sceIoWaitAsyncCB -> returns fd in 64-bit result
    cpu.gpr[4] = fd;
    cpu.gpr[5] = res_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x35DBD746U));
    CHECK(cpu.gpr[2] == 0U);
    CHECK(rt.bus().read32(res_addr) == fd);

    // sceIoWriteAsync + sceIoWaitAsync
    cpu.gpr[4] = fd;
    cpu.gpr[5] = data_addr;
    cpu.gpr[6] = static_cast<uint32_t>(std::strlen(payload));
    CHECK(hle.dispatch_nid(rt, cpu, 0x0FACAB19U));
    CHECK(cpu.gpr[2] == 0U);
    cpu.gpr[4] = fd;
    cpu.gpr[5] = res_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0xE23EEC33U));
    CHECK(rt.bus().read32(res_addr) == std::strlen(payload));

    // sceIoLseekAsync to 0 + sceIoReadAsync + sceIoWaitAsyncCB
    cpu.gpr[4] = fd;
    cpu.gpr[6] = 0U;
    cpu.gpr[7] = 0U;
    cpu.gpr[8] = 0U;  // SEEK_SET
    CHECK(hle.dispatch_nid(rt, cpu, 0x71B19E77U));
    CHECK(cpu.gpr[2] == 0U);
    cpu.gpr[4] = fd;
    cpu.gpr[5] = res_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x35DBD746U));
    CHECK(rt.bus().read32(res_addr) == 0U);

    cpu.gpr[4] = fd;
    cpu.gpr[5] = read_addr;
    cpu.gpr[6] = static_cast<uint32_t>(std::strlen(payload));
    CHECK(hle.dispatch_nid(rt, cpu, 0xA0B5A7C2U));
    CHECK(cpu.gpr[2] == 0U);
    cpu.gpr[4] = fd;
    cpu.gpr[5] = res_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x35DBD746U));
    CHECK(rt.bus().read32(res_addr) == std::strlen(payload));

    char out_buf[32] = {};
    rt.bus().read_bytes(read_addr, out_buf, std::strlen(payload));
    CHECK(std::strcmp(out_buf, payload) == 0);

    // sceIoCloseAsync + sceIoWaitAsyncCB
    cpu.gpr[4] = fd;
    CHECK(hle.dispatch_nid(rt, cpu, 0xFF5940B6U));
    cpu.gpr[4] = fd;
    cpu.gpr[5] = res_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x35DBD746U));
    CHECK(rt.bus().read32(res_addr) == 0U);

    // Kernel_Library::sceKernelMemset
    cpu.gpr[4] = read_addr;
    cpu.gpr[5] = 0x5AU;
    cpu.gpr[6] = 16U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xA089ECA4U));
    CHECK(cpu.gpr[2] == read_addr);
    CHECK(rt.bus().read8(read_addr) == 0x5AU);
    CHECK(rt.bus().read8(read_addr + 15U) == 0x5AU);

    std::filesystem::remove_all(tmp_dir, ec);
}

void test_cooperative_delay_and_sema_blocking() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& hle = rt.hle();
    hle.reset();
    hle.init_main_thread(cpu, 0x08804100U, 0x09FFF000U, 0x08810000U);

    // Create a 0-count semaphore and a worker thread.
    cpu.gpr[4] = 0U;
    cpu.gpr[5] = 0U;
    cpu.gpr[6] = 0U;  // initVal = 0
    cpu.gpr[7] = 1U;  // maxVal = 1
    CHECK(hle.dispatch_nid(rt, cpu, 0xD6DA4BA1U));
    const uint32_t sema_id = cpu.gpr[2];

    cpu.gpr[4] = 0U;
    cpu.gpr[5] = 0x08806000U;
    cpu.gpr[6] = 20U;
    cpu.gpr[7] = 0x4000U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x446D8DE6U));
    const uint32_t worker_tid = cpu.gpr[2];

    cpu.gpr[4] = worker_tid;
    cpu.gpr[5] = 0U;
    cpu.gpr[6] = 0U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xF475845DU));

    // Main calls sceKernelDelayThreadCB(1) -> must cooperatively switch to worker.
    cpu.pc = 0x08804140U;
    cpu.npc = 0x08804144U;
    cpu.gpr[4] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x68DA9E36U));
    CHECK(cpu.pc == 0x08806000U);
    CHECK(cpu.vblank_yield == 2U);

    // Worker waits on 0-count semaphore -> must block and switch back to main once woken.
    cpu.cycles += 500U;  // > 1 us at 222 MHz
    cpu.vblank_yield = 0U;
    cpu.pc = 0x08806020U;
    cpu.npc = 0x08806024U;
    cpu.gpr[4] = sema_id;
    cpu.gpr[5] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x6D212BACU));
    CHECK(cpu.pc == 0x08804140U);
    CHECK(cpu.vblank_yield == 2U);

    // Main signals semaphore -> worker becomes ready again and runs when main yields.
    cpu.vblank_yield = 0U;
    cpu.gpr[4] = sema_id;
    cpu.gpr[5] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x3F53E640U));
    cpu.gpr[4] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xCEADEB47U));
    CHECK(cpu.pc == 0x08806020U);
}

void test_refer_thread_status_and_vtimer() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& bus = rt.bus();
    auto& hle = rt.hle();
    hle.reset();
    hle.init_main_thread(cpu, 0x08804100U, 0x09FFF000U, 0x0895C230U);

    // Create a named thread with 32 KB stack and inspect SceKernelThreadInfo.
    const uint32_t name_addr = 0x08900000U;
    bus.write_bytes(name_addr, "HARDWARE", 9U);
    cpu.gpr[4] = name_addr;
    cpu.gpr[5] = 0x088401E0U;
    cpu.gpr[6] = 20U;
    cpu.gpr[7] = 0x8000U;
    cpu.gpr[8] = 0x80000000U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x446D8DE6U));
    const uint32_t thid = cpu.gpr[2];
    CHECK(thid >= 0x100U);

    // Pre-fill info struct with poison so stale bytes would be obvious.
    const uint32_t info_addr = 0x08900100U;
    for (uint32_t off = 0; off < 0x6CU; off += 4U)
        bus.write32(info_addr + off, 0xDEADBEEFU);
    bus.write32(info_addr, 0x6CU);
    cpu.gpr[4] = thid;
    cpu.gpr[5] = info_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x17C1684EU));  // sceKernelReferThreadStatus
    CHECK(cpu.gpr[2] == 0U);
    CHECK(bus.read32(info_addr + 0x00U) == 0x6CU);
    CHECK(bus.read_cstring(info_addr + 0x04U, 32U) == "HARDWARE");
    CHECK(bus.read32(info_addr + 0x24U) == 0x80000000U);
    CHECK(bus.read32(info_addr + 0x28U) == 0x10U);  // Dormant (PSP_THREAD_STOPPED)
    CHECK(bus.read32(info_addr + 0x2CU) == 0x088401E0U);
    const uint32_t stk_base = bus.read32(info_addr + 0x30U);
    const uint32_t stk_size = bus.read32(info_addr + 0x34U);
    CHECK(stk_base >= 0x08900000U && stk_base < 0x0BF00000U);
    CHECK(stk_size == 0x8000U);
    CHECK(bus.read32(info_addr + 0x38U) == 0x0895C230U);
    CHECK(bus.read32(info_addr + 0x3CU) == 20U);
    CHECK(bus.read32(info_addr + 0x40U) == 20U);

    // Change priority and verify it updates currentPriority (offset 0x40).
    cpu.gpr[4] = thid;
    cpu.gpr[5] = 16U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x71BC9871U));  // sceKernelChangeThreadPriority
    CHECK(cpu.gpr[2] == 0U);
    bus.write32(info_addr, 0x6CU);
    cpu.gpr[4] = thid;
    cpu.gpr[5] = info_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x17C1684EU));
    CHECK(bus.read32(info_addr + 0x3CU) == 20U);
    CHECK(bus.read32(info_addr + 0x40U) == 16U);

    // VTimer lifecycle: create -> start -> advance cycles -> read advancing time.
    const uint32_t vt_name = 0x08900200U;
    bus.write_bytes(vt_name, "VTIMER", 7U);
    cpu.gpr[4] = vt_name;
    cpu.gpr[5] = 0U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x20FFF560U));  // sceKernelCreateVTimer
    const uint32_t vtid = cpu.gpr[2];
    CHECK(vtid >= 0x100U);

    cpu.gpr[4] = vtid;
    CHECK(hle.dispatch_nid(rt, cpu, 0xC68D9437U));  // sceKernelStartVTimer
    CHECK(cpu.gpr[2] == 0U);

    cpu.cycles += 222000ULL;  // +1000 us at 222 MHz
    const uint32_t clk_addr = 0x08900240U;
    cpu.gpr[4] = vtid;
    cpu.gpr[5] = clk_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x034A921FU));  // sceKernelGetVTimerTime
    CHECK(cpu.gpr[2] == 0U);
    CHECK(bus.read32(clk_addr) >= 1000U);
}

void test_audio_output2_sema_vblank_and_utility_dialogs() {
    PspRuntime rt;
    auto& cpu = rt.cpu();
    auto& bus = rt.bus();
    auto& hle = rt.hle();
    hle.reset();
    hle.init_main_thread(cpu, 0x08804100U, 0x09FFF000U, 0x08810000U);

    // AudioOutput2 reserve + output blocking sleeps until vblank when alone.
    cpu.gpr[4] = 1024U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x01562BA3U));  // sceAudioOutput2Reserve
    CHECK(cpu.gpr[2] == 0U);
    const uint32_t pcm_addr = 0x08910000U;
    cpu.gpr[4] = 0x8000U;
    cpu.gpr[5] = pcm_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x2D53F36EU));  // sceAudioOutput2OutputBlocking
    CHECK(cpu.gpr[2] == 0U);
    CHECK(cpu.vblank_yield == 1U);
    CHECK(!hle.has_runnable_thread());
    hle.on_vblank(cpu);
    hle.on_vblank(cpu);
    CHECK(hle.has_runnable_thread());

    // Semaphore wait yields to vblank (not fake-acquire) when another thread is waiting on vblank.
    cpu.vblank_yield = 0U;
    cpu.gpr[4] = 0U;
    cpu.gpr[5] = 0U;
    cpu.gpr[6] = 0U;
    cpu.gpr[7] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xD6DA4BA1U));
    const uint32_t sema_id = cpu.gpr[2];

    cpu.gpr[4] = 0U;
    cpu.gpr[5] = 0x08807000U;
    cpu.gpr[6] = 24U;
    cpu.gpr[7] = 0x4000U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x446D8DE6U));
    const uint32_t worker_tid = cpu.gpr[2];
    cpu.gpr[4] = worker_tid;
    cpu.gpr[5] = 0U;
    cpu.gpr[6] = 0U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xF475845DU));

    // Main calls WaitVblankStart -> switches to worker.
    cpu.pc = 0x08804200U;
    cpu.npc = 0x08804204U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x984C27E7U));
    CHECK(cpu.pc == 0x08807000U);
    CHECK(cpu.vblank_yield == 2U);

    // Worker calls WaitSemaCB(0-count) while main is waiting for vblank -> must yield frame
    // (vblank_yield=1), NOT fake-acquire and continue!
    cpu.vblank_yield = 0U;
    cpu.pc = 0x08807020U;
    cpu.npc = 0x08807024U;
    cpu.gpr[4] = sema_id;
    cpu.gpr[5] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0x6D212BACU));
    CHECK(cpu.vblank_yield == 1U);
    // Next vblank wakes main (NOT worker, which is still blocked on sema).
    hle.on_vblank(cpu);
    CHECK(cpu.pc == 0x08804200U);

    // sceUtilitySavedata state machine: InitStart(AUTOLOAD) -> 2 -> Update -> 3 -> Shutdown -> 4 -> 0
    const uint32_t param_addr = 0x08920000U;
    bus.write32(param_addr + 0x00U, 0x600U);
    bus.write32(param_addr + 0x1CU, 0U);
    bus.write32(param_addr + 0x30U, 0U);  // AUTOLOAD
    cpu.gpr[4] = param_addr;
    CHECK(hle.dispatch_nid(rt, cpu, 0x50C4CD57U));  // sceUtilitySavedataInitStart
    CHECK(bus.read32(param_addr + 0x1CU) == 0x80110327U);
    CHECK(hle.dispatch_nid(rt, cpu, 0x8874DBE0U));  // GetStatus == VISIBLE (2)
    CHECK(cpu.gpr[2] == 2U);
    cpu.gpr[4] = 1U;
    CHECK(hle.dispatch_nid(rt, cpu, 0xD4B95FFBU));  // Update
    CHECK(hle.dispatch_nid(rt, cpu, 0x8874DBE0U));  // GetStatus == QUIT (3)
    CHECK(cpu.gpr[2] == 3U);
    CHECK(hle.dispatch_nid(rt, cpu, 0x9790B33CU));  // ShutdownStart
    CHECK(hle.dispatch_nid(rt, cpu, 0x8874DBE0U));  // GetStatus == FINISHED (4)
    CHECK(cpu.gpr[2] == 4U);
    CHECK(hle.dispatch_nid(rt, cpu, 0x8874DBE0U));  // GetStatus == NONE (0)
    CHECK(cpu.gpr[2] == 0U);
}

}  // namespace

int main() {
    test_display_ctrl_mem_audio_hle();
    test_ms0_file_io_hle();
    test_fixed_pool_hle();
    test_alarm_hle_dispatches_handler();
    test_module_start_return_schedules_thread();
    test_module_return_syscall_marks_pending();
    test_async_file_io_and_kernel_memset();
    test_cooperative_delay_and_sema_blocking();
    test_refer_thread_status_and_vtimer();
    test_audio_output2_sema_vblank_and_utility_dialogs();
    if (g_failures == 0) {
        std::printf("psp_hle_unit_tests: ALL PASSED\n");
        return 0;
    }
    return 1;
}
