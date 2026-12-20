#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dragon {

struct ProcessOptions {
    std::filesystem::path working_dir;
    std::vector<std::pair<std::string, std::string>> env_overrides;
    bool capture_output = true;
    bool wait_for_exit = true;
    bool detach = false;
    bool quiet_stdio = false;
};

struct ProcessResult {
    bool spawned = false;
    int exit_code = -1;
    int pid = -1;
    std::string output;
};

// Quotes a single command-line argument according to MSDN / CommandLineToArgvW rules,
// escaping internal double quotes and doubling backslashes that precede a quote.
std::string quote_windows_arg(std::string_view arg);

// Builds a full Windows command-line string from an argument vector using quote_windows_arg.
std::string build_windows_cmdline(const std::vector<std::string>& argv);

// Executes a process directly without invoking a system shell.
// - Windows: CreateProcessW with proper CommandLineToArgvW escaping.
// - POSIX: fork() + execvp()/execve() with argv/envp prepared prior to fork() (async-signal-safe).
ProcessResult run_process(const std::vector<std::string>& argv,
                          const ProcessOptions& options = {},
                          std::string* err_detail = nullptr);

// Convenience overload matching simple synchronous execution.
inline ProcessResult run_process(const std::vector<std::string>& argv, std::string* err_detail) {
    return run_process(argv, ProcessOptions{}, err_detail);
}

// Opens a file or directory in the host OS file manager without invoking a shell
// (ShellExecuteW on Windows, detached xdg-open via fork+execvp on POSIX).
bool open_in_file_manager(const std::filesystem::path& path);

// Downloads an HTTPS URL to `dest_path` using curl via run_process (no shell).
// Strictly requires the "https://" scheme.
bool download_url_to_file(std::string_view url, const std::filesystem::path& dest_path);

}  // namespace dragon
