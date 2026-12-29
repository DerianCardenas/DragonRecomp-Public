#include "dragon/process.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// windows.h debe ir primero: shellapi.h usa EXTERN_C, que define winnt.h.
#include <windows.h>

#include <shellapi.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace dragon {

namespace {

bool has_https_scheme(std::string_view url) noexcept {
    if (url.size() <= 8U) {
        return false;
    }
    const char prefix[9] = "https://";
    for (size_t i = 0; i < 8U; ++i) {
        if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) {
            return false;
        }
    }
    for (char c : url) {
        if (c == '\0' || c == '\r' || c == '\n' || c == ' ' || c == '\t') {
            return false;
        }
    }
    return true;
}

#if defined(_WIN32)
std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                  static_cast<int>(s.size()), nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (len <= 0) {
        cp = CP_ACP;
        flags = 0;
        len = MultiByteToWideChar(cp, flags, s.data(), static_cast<int>(s.size()), nullptr, 0);
    }
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(cp, flags, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::vector<wchar_t> build_unicode_env_block(
    const std::vector<std::pair<std::string, std::string>>& overrides) {
    std::vector<std::pair<std::wstring, std::wstring>> entries;
    if (LPWCH raw = GetEnvironmentStringsW()) {
        const wchar_t* p = raw;
        while (*p != L'\0') {
            const size_t len = std::wcslen(p);
            std::wstring_view line(p, len);
            // Keep special Windows drive working-dir entries like "=C:=C:\..."
            const size_t eq = (line[0] == L'=') ? line.find(L'=', 1) : line.find(L'=');
            if (eq != std::wstring_view::npos) {
                entries.emplace_back(std::wstring(line.substr(0, eq)),
                                     std::wstring(line.substr(eq + 1)));
            }
            p += len + 1;
        }
        FreeEnvironmentStringsW(raw);
    }

    for (const auto& [k, v] : overrides) {
        const std::wstring wk = utf8_to_wide(k);
        const std::wstring wv = utf8_to_wide(v);
        bool updated = false;
        for (auto& [ek, ev] : entries) {
            if (_wcsicmp(ek.c_str(), wk.c_str()) == 0) {
                ev = wv;
                updated = true;
                break;
            }
        }
        if (!updated) {
            entries.emplace_back(wk, wv);
        }
    }

    std::vector<wchar_t> block;
    for (const auto& [ek, ev] : entries) {
        block.insert(block.end(), ek.begin(), ek.end());
        block.push_back(L'=');
        block.insert(block.end(), ev.begin(), ev.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}
#else
std::string resolve_executable_in_path(const std::string& prog) {
    if (prog.empty() || prog.find('/') != std::string::npos) {
        return prog;
    }
    const char* path_env = std::getenv("PATH");
    if (!path_env || path_env[0] == '\0') {
        return prog;
    }
    std::string_view sv(path_env);
    while (!sv.empty()) {
        const size_t colon = sv.find(':');
        const std::string_view dir = (colon == std::string_view::npos) ? sv : sv.substr(0, colon);
        if (!dir.empty()) {
            std::filesystem::path candidate = std::filesystem::path(dir) / prog;
            if (access(candidate.c_str(), X_OK) == 0) {
                return candidate.string();
            }
        }
        if (colon == std::string_view::npos) {
            break;
        }
        sv.remove_prefix(colon + 1);
    }
    return prog;
}
#endif

}  // namespace

std::string quote_windows_arg(std::string_view arg) {
    if (!arg.empty()) {
        bool needs_quotes = false;
        for (char c : arg) {
            if (c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '"') {
                needs_quotes = true;
                break;
            }
        }
        if (!needs_quotes) {
            return std::string(arg);
        }
    }

    std::string out;
    out.reserve(arg.size() + 4U);
    out.push_back('"');

    for (size_t i = 0; i < arg.size();) {
        size_t num_backslashes = 0;
        while (i < arg.size() && arg[i] == '\\') {
            ++num_backslashes;
            ++i;
        }

        if (i == arg.size()) {
            // Double all trailing backslashes so they do not escape the closing quote.
            out.append(num_backslashes * 2U, '\\');
            break;
        }
        if (arg[i] == '"') {
            // Double preceding backslashes and add one more to escape the literal quote.
            out.append(num_backslashes * 2U + 1U, '\\');
            out.push_back('"');
            ++i;
        } else {
            out.append(num_backslashes, '\\');
            out.push_back(arg[i]);
            ++i;
        }
    }

    out.push_back('"');
    return out;
}

std::string build_windows_cmdline(const std::vector<std::string>& argv) {
    std::string cmdline;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i > 0U) {
            cmdline.push_back(' ');
        }
        cmdline += quote_windows_arg(argv[i]);
    }
    return cmdline;
}

#if defined(_WIN32)
ProcessResult run_process(const std::vector<std::string>& argv, const ProcessOptions& options,
                          std::string* err_detail) {
    ProcessResult res;
    if (argv.empty() || argv[0].empty()) {
        if (err_detail) {
            *err_detail = "run_process: empty argv";
        }
        return res;
    }

    const std::string cmdline_utf8 = build_windows_cmdline(argv);
    std::wstring cmdline_wide = utf8_to_wide(cmdline_utf8);
    if (cmdline_wide.empty()) {
        if (err_detail) {
            *err_detail = "run_process: failed to encode command line to UTF-16";
        }
        return res;
    }
    std::vector<wchar_t> cmd_buf(cmdline_wide.begin(), cmdline_wide.end());
    cmd_buf.push_back(L'\0');

    const bool use_pipe = options.capture_output && options.wait_for_exit && !options.detach;
    HANDLE h_read = nullptr;
    HANDLE h_write = nullptr;
    HANDLE h_nul = nullptr;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    BOOL inherit_handles = FALSE;

    if (use_pipe) {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        if (!CreatePipe(&h_read, &h_write, &sa, 0)) {
            if (err_detail) {
                *err_detail = "CreatePipe failed: error " + std::to_string(GetLastError());
            }
            return res;
        }
        SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = h_write;
        si.hStdError = h_write;
        si.dwFlags |= STARTF_USESTDHANDLES;
        inherit_handles = TRUE;
    } else if (options.quiet_stdio) {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        h_nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_nul != INVALID_HANDLE_VALUE && h_nul != nullptr) {
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
            si.hStdOutput = h_nul;
            si.hStdError = h_nul;
            si.dwFlags |= STARTF_USESTDHANDLES;
            inherit_handles = TRUE;
        }
    }

    DWORD creation_flags = 0;
    std::vector<wchar_t> env_block;
    void* env_ptr = nullptr;
    if (!options.env_overrides.empty()) {
        env_block = build_unicode_env_block(options.env_overrides);
        env_ptr = env_block.data();
        creation_flags |= CREATE_UNICODE_ENVIRONMENT;
    }
    if (options.quiet_stdio || use_pipe) {
        creation_flags |= CREATE_NO_WINDOW;
    }

    std::wstring work_dir_wide;
    const wchar_t* work_dir_ptr = nullptr;
    if (!options.working_dir.empty()) {
        work_dir_wide = options.working_dir.wstring();
        work_dir_ptr = work_dir_wide.c_str();
    }

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, inherit_handles, creation_flags,
                        env_ptr, work_dir_ptr, &si, &pi)) {
        if (err_detail) {
            *err_detail = "CreateProcessW failed: error " + std::to_string(GetLastError());
        }
        if (h_read)
            CloseHandle(h_read);
        if (h_write)
            CloseHandle(h_write);
        if (h_nul && h_nul != INVALID_HANDLE_VALUE)
            CloseHandle(h_nul);
        return res;
    }

    if (h_write) {
        CloseHandle(h_write);
    }
    if (h_nul && h_nul != INVALID_HANDLE_VALUE) {
        CloseHandle(h_nul);
    }

    res.spawned = true;
    res.pid = static_cast<int>(pi.dwProcessId);

    if (use_pipe) {
        char buf[1024];
        DWORD bytes_read = 0;
        while (ReadFile(h_read, buf, sizeof(buf), &bytes_read, nullptr) && bytes_read > 0) {
            res.output.append(buf, bytes_read);
        }
        CloseHandle(h_read);
    }

    if (options.wait_for_exit && !options.detach) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exit_code = 0;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        res.exit_code = static_cast<int>(exit_code);
    } else {
        res.exit_code = 0;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
}

bool open_in_file_manager(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return false;
    }
    const std::wstring wpath = path.wstring();
    HINSTANCE hinst =
        ShellExecuteW(nullptr, L"open", wpath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(hinst) > 32;
}
#else
ProcessResult run_process(const std::vector<std::string>& argv, const ProcessOptions& options,
                          std::string* err_detail) {
    ProcessResult res;
    if (argv.empty() || argv[0].empty()) {
        if (err_detail) {
            *err_detail = "run_process: empty argv";
        }
        return res;
    }

    const bool use_pipe = options.capture_output && options.wait_for_exit && !options.detach;
    int pipe_fd[2] = {-1, -1};
    if (use_pipe) {
        if (pipe(pipe_fd) != 0) {
            if (err_detail) {
                *err_detail = std::string("pipe() failed: ") + std::strerror(errno);
            }
            return res;
        }
    }

    // Prepare argv, working directory, and envp completely BEFORE fork() so the child
    // only executes async-signal-safe system calls (never setenv() or heap allocation).
    const std::string resolved_prog =
        options.env_overrides.empty() ? argv[0] : resolve_executable_in_path(argv[0]);
    const std::string work_dir_str = options.working_dir.string();

    std::vector<char*> cargv;
    cargv.reserve(argv.size() + 1U);
    for (const auto& s : argv) {
        cargv.push_back(const_cast<char*>(s.c_str()));
    }
    cargv.push_back(nullptr);

    std::vector<std::string> env_storage;
    std::vector<char*> cenvp;
    const bool has_custom_env = !options.env_overrides.empty();
    if (has_custom_env) {
        if (environ) {
            for (char** ep = environ; *ep != nullptr; ++ep) {
                env_storage.emplace_back(*ep);
            }
        }
        for (const auto& [k, v] : options.env_overrides) {
            const std::string prefix = k + "=";
            const std::string full = prefix + v;
            bool updated = false;
            for (auto& existing : env_storage) {
                if (existing.rfind(prefix, 0) == 0) {
                    existing = full;
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                env_storage.push_back(full);
            }
        }
        cenvp.reserve(env_storage.size() + 1U);
        for (auto& s : env_storage) {
            cenvp.push_back(s.data());
        }
        cenvp.push_back(nullptr);
    }

    const pid_t pid = fork();
    if (pid < 0) {
        if (err_detail) {
            *err_detail = std::string("fork() failed: ") + std::strerror(errno);
        }
        if (use_pipe) {
            close(pipe_fd[0]);
            close(pipe_fd[1]);
        }
        return res;
    }

    if (pid == 0) {
        if (options.detach) {
            const pid_t grandchild = fork();
            if (grandchild < 0) {
                _exit(127);
            }
            if (grandchild > 0) {
                _exit(0);
            }
        }

        if (!work_dir_str.empty()) {
            if (chdir(work_dir_str.c_str()) != 0) {
                _exit(126);
            }
        }

        if (use_pipe) {
            dup2(pipe_fd[1], STDOUT_FILENO);
            dup2(pipe_fd[1], STDERR_FILENO);
            close(pipe_fd[0]);
            close(pipe_fd[1]);
        } else if (options.quiet_stdio) {
            const int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > STDERR_FILENO) {
                    close(devnull);
                }
            }
        }

        if (has_custom_env) {
            execve(resolved_prog.c_str(), cargv.data(), cenvp.data());
        } else {
            execvp(cargv[0], cargv.data());
        }
        _exit(127);
    }

    res.spawned = true;
    res.pid = static_cast<int>(pid);

    if (options.detach) {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        res.exit_code = (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
        res.pid = -1;
        return res;
    }

    if (use_pipe) {
        close(pipe_fd[1]);
        char buf[1024];
        ssize_t n = 0;
        while ((n = read(pipe_fd[0], buf, sizeof(buf))) > 0) {
            res.output.append(buf, static_cast<size_t>(n));
        }
        close(pipe_fd[0]);
    }

    if (options.wait_for_exit) {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        res.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    } else {
        res.exit_code = 0;
    }
    return res;
}

bool open_in_file_manager(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return false;
    }
    ProcessOptions opts;
    opts.capture_output = false;
    opts.wait_for_exit = false;
    opts.detach = true;
    opts.quiet_stdio = true;
    const ProcessResult res = run_process({"xdg-open", path.string()}, opts);
    return res.spawned && res.exit_code == 0;
}
#endif

bool download_url_to_file(std::string_view url, const std::filesystem::path& dest_path) {
    if (!has_https_scheme(url) || dest_path.empty()) {
        return false;
    }
    std::error_code ec;
    if (dest_path.has_parent_path()) {
        std::filesystem::create_directories(dest_path.parent_path(), ec);
    }

#if defined(_WIN32)
    const std::string curl_bin = "curl.exe";
#else
    const std::string curl_bin = "curl";
#endif
    ProcessOptions opts;
    opts.capture_output = false;
    opts.wait_for_exit = true;
    opts.quiet_stdio = true;
    const ProcessResult res = run_process(
        {curl_bin, "-fsSL", "--max-time", "15", "-o", dest_path.string(), std::string(url)}, opts);
    return res.spawned && res.exit_code == 0 && std::filesystem::exists(dest_path, ec) &&
           std::filesystem::file_size(dest_path, ec) > 0U;
}

}  // namespace dragon
