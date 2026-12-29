#include "studio/signal_diagnosis.h"

#include <array>
#include <fstream>
#include <iterator>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "dragon/process.h"
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace dragon::studio {

namespace {

struct ProcessOutcome {
    bool started = false;
    bool timed_out = false;
    int exit_code = -1;
};

// Like dragon::run_process, but with a deadline and stderr/stdout sent to `log`.
ProcessOutcome run_with_timeout(const std::vector<std::string>& argv,
                                const std::filesystem::path& log, std::chrono::seconds timeout) {
    ProcessOutcome out;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
#if defined(_WIN32)
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE file = CreateFileW(log.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = file;
    si.hStdError = file;
    PROCESS_INFORMATION pi{};
    const std::string cmd = dragon::build_windows_cmdline(argv);
    const int len = MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, nullptr, 0);
    std::vector<wchar_t> wide(static_cast<size_t>(len > 0 ? len : 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, wide.data(), len);
    if (CreateProcessW(nullptr, wide.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                       nullptr, &si, &pi)) {
        out.started = true;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(timeout).count();
        if (WaitForSingleObject(pi.hProcess, static_cast<DWORD>(ms)) != WAIT_OBJECT_0) {
            out.timed_out = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, INFINITE);
        }
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        out.exit_code = static_cast<int>(code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
    (void)deadline;
#else
    // Everything is prepared before fork(): only async-signal-safe calls in the child.
    std::vector<std::string> args = argv;
    std::vector<char*> ptrs;
    ptrs.reserve(args.size() + 1U);
    for (auto& a : args) {
        ptrs.push_back(a.data());
    }
    ptrs.push_back(nullptr);
    const int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    const pid_t pid = fork();
    if (pid == 0) {
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
        }
        execv(ptrs[0], ptrs.data());
        _exit(127);
    }
    if (fd >= 0) {
        close(fd);
    }
    if (pid < 0) {
        return out;
    }
    out.started = true;
    int status = 0;
    while (waitpid(pid, &status, WNOHANG) == 0) {
        if (std::chrono::steady_clock::now() >= deadline) {
            out.timed_out = true;
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    out.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    return out;
}

size_t count_fallbacks(const std::filesystem::path& log) {
    std::ifstream in(log);
    size_t count = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("FALLBACK", 0) == 0) {
            ++count;
        }
    }
    return count;
}

}  // namespace

FrameSignals read_ppm_signals(const std::filesystem::path& ppm) {
    FrameSignals signals;
    std::ifstream in(ppm, std::ios::binary);
    std::string magic;
    size_t width = 0;
    size_t height = 0;
    unsigned max_value = 0;
    if (!(in >> magic >> width >> height >> max_value) || magic != "P6" || max_value != 255U ||
        width == 0U || height == 0U || width > 4096U || height > 4096U) {
        return signals;
    }
    in.get();  // single whitespace after the header
    std::vector<char> data(width * height * 3U);
    if (!in.read(data.data(), static_cast<std::streamsize>(data.size()))) {
        return signals;
    }

    uint64_t hash = 1469598103934665603ULL;  // FNV-1a
    std::unordered_map<uint32_t, size_t> colours;
    size_t dominant = 0;
    for (size_t i = 0; i < data.size(); i += 3U) {
        uint32_t rgb = 0;
        for (size_t c = 0; c < 3U; ++c) {
            const auto byte = static_cast<uint8_t>(data[i + c]);
            hash = (hash ^ byte) * 1099511628211ULL;
            rgb = (rgb << 8U) | byte;
        }
        const size_t n = ++colours[rgb];
        dominant = n > dominant ? n : dominant;
    }
    signals.valid = true;
    signals.blank = dominant * 200U >= width * height * 199U;  // >= 99.5 %
    signals.hash = hash;
    return signals;
}

RunHealth classify_run(const RunSignals& run) noexcept {
    if (run.timed_out) {
        return RunHealth::Hung;
    }
    if (!run.started || run.exit_code != 0 || !run.early.valid || !run.late.valid) {
        return RunHealth::Crashed;
    }
    if (run.early.blank && run.late.blank) {
        return RunHealth::Blank;
    }
    if (run.early.hash == run.late.hash) {
        return RunHealth::Frozen;
    }
    return RunHealth::Ok;
}

SignalVerdict compare_runs(const RunSignals& recompiled, const RunSignals& interpreted) noexcept {
    const RunHealth native = classify_run(recompiled);
    const RunHealth interp = classify_run(interpreted);
    if (native == RunHealth::Ok) {
        return SignalVerdict::NotReproduced;
    }
    if (interp == RunHealth::Ok) {
        return SignalVerdict::RecompiledFault;
    }
    if (native == interp && native != RunHealth::Frozen) {
        return SignalVerdict::SharedFault;
    }
    return SignalVerdict::Inconclusive;
}

const char* run_health_name(RunHealth health) noexcept {
    switch (health) {
        case RunHealth::Ok:
            return "arranca y anima";
        case RunHealth::Crashed:
            return "termina con error";
        case RunHealth::Hung:
            return "se cuelga";
        case RunHealth::Blank:
            return "pantalla de un solo color";
        case RunHealth::Frozen:
            return "imagen congelada";
    }
    return "desconocido";
}

RunSignals probe_game(const std::filesystem::path& binary, const std::filesystem::path& rom,
                      const std::filesystem::path& work_dir, bool interpreter,
                      std::chrono::seconds timeout) {
    RunSignals run;
    std::error_code ec;
    std::filesystem::remove_all(work_dir, ec);
    std::filesystem::create_directories(work_dir, ec);
    const auto rom_copy = work_dir / rom.filename();
    std::filesystem::copy_file(rom, rom_copy, ec);
    if (ec) {
        return run;
    }

    run.started = true;
    run.exit_code = 0;
    for (const uint32_t frames : std::array<uint32_t, 2>{kProbeEarlyFrames, kProbeLateFrames}) {
        const std::string tag = std::to_string(frames);
        const auto ppm = work_dir / ("frame_" + tag + ".ppm");
        const auto log = work_dir / ("run_" + tag + ".log");
        std::vector<std::string> argv = {std::filesystem::absolute(binary).string(),
                                         "--rom",
                                         std::filesystem::absolute(rom_copy).string(),
                                         "--headlessframes",
                                         tag,
                                         "--dump-ppm",
                                         std::filesystem::absolute(ppm).string()};
        if (interpreter) {
            argv.emplace_back("--interp");
        }
        const ProcessOutcome outcome = run_with_timeout(argv, log, timeout);
        run.started = run.started && outcome.started;
        run.timed_out = run.timed_out || outcome.timed_out;
        if (outcome.exit_code != 0) {
            run.exit_code = outcome.exit_code;
        }
        (frames == kProbeEarlyFrames ? run.early : run.late) = read_ppm_signals(ppm);
        run.fallbacks += count_fallbacks(log);
        if (!outcome.started || outcome.timed_out) {
            break;
        }
    }
    std::filesystem::remove(rom_copy, ec);
    return run;
}

}  // namespace dragon::studio
