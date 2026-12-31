#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// windows.h must come first
#include <psapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <stdexcept>

#include "core/messages.hpp"
#include "platform/process.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace {

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value == INVALID_HANDLE_VALUE ? nullptr : value) {}
    ~Handle() {
        if (value_) CloseHandle(value_);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }

private:
    HANDLE value_;
};

// Quoting per CommandLineToArgvW rules.
std::wstring quote(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

std::wstring commandLine(const std::vector<std::string>& command) {
    std::wstring line;
    for (const auto& arg : command) {
        if (!line.empty()) line += L' ';
        line += quote(widen(arg));
    }
    return line;
}

std::optional<ProcessMemory> readMemory(HANDLE process) {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (!GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters))
        return std::nullopt;
    return ProcessMemory{counters.WorkingSetSize, counters.PrivateUsage, counters.PeakWorkingSetSize};
}

template <class Fn>
void forEachProcess(Fn fn) {
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) return;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    for (BOOL ok = Process32FirstW(snapshot.get(), &entry); ok; ok = Process32NextW(snapshot.get(), &entry))
        fn(entry);
}

class WindowsProbe final : public IProcessProbe {
public:
    std::optional<ProcessMemory> read(Pid pid) const override {
        const Handle process(
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, static_cast<DWORD>(pid)));
        if (!process || WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0) return std::nullopt;
        return readMemory(process.get());
    }

    std::vector<Pid> children(Pid parent) const override {
        std::vector<Pid> result;
        forEachProcess([&](const PROCESSENTRY32W& entry) {
            if (entry.th32ParentProcessID == static_cast<DWORD>(parent) && entry.th32ProcessID != 0 &&
                startedAfter(entry.th32ProcessID, static_cast<DWORD>(parent)))
                result.push_back(entry.th32ProcessID);
        });
        return result;
    }

    std::vector<Pid> findByName(const std::string& name) const override {
        const std::wstring wanted = widen(name);
        std::vector<Pid> result;
        forEachProcess([&](const PROCESSENTRY32W& entry) {
            const std::wstring exe = entry.szExeFile;
            if (entry.th32ProcessID != GetCurrentProcessId() &&
                (_wcsicmp(exe.c_str(), wanted.c_str()) == 0 ||
                 _wcsicmp(exe.c_str(), (wanted + L".exe").c_str()) == 0))
                result.push_back(entry.th32ProcessID);
        });
        return result;
    }

private:
    static ULONGLONG creationTime(DWORD pid) {
        const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        FILETIME created{}, exited{}, kernel{}, user{};
        if (!process || !GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) return 0;
        return (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    }
    // Reject a false parent when a PID was reused.
    static bool startedAfter(DWORD child, DWORD parent) {
        const ULONGLONG c = creationTime(child);
        return c != 0 && c >= creationTime(parent);
    }
};

class WindowsProcess final : public IProcess {
public:
    WindowsProcess(HANDLE process, DWORD pid) : process_(process), pid_(pid) {}
    ~WindowsProcess() override {
        if (!exit_) TerminateProcess(process_.get(), 1);
    }

    Pid pid() const override { return pid_; }

    std::optional<ExitInfo> poll() override {
        if (exit_) return exit_;
        if (WaitForSingleObject(process_.get(), 0) != WAIT_OBJECT_0) return std::nullopt;
        DWORD code = 0;
        GetExitCodeProcess(process_.get(), &code);
        const auto memory = readMemory(process_.get());
        exit_ = ExitInfo{static_cast<int>(code), memory ? memory->peakRss : 0};
        return exit_;
    }

    void terminate() override { kill(); }
    void kill() override {
        if (!exit_) TerminateProcess(process_.get(), 1);
    }

private:
    Handle process_;
    DWORD pid_;
    std::optional<ExitInfo> exit_;
};

class WindowsLauncher final : public IProcessLauncher {
public:
    std::unique_ptr<IProcess> launch(const LaunchSpec& spec) const override {
        for (const auto& [key, value] : spec.environment)
            SetEnvironmentVariableW(widen(key).c_str(), widen(value).c_str());

        STARTUPINFOW startup{};
        startup.cb = sizeof startup;
        SECURITY_ATTRIBUTES inheritable{sizeof inheritable, nullptr, TRUE};
        const Handle output(spec.outputFile.empty()
                                ? nullptr
                                : CreateFileW(widen(spec.outputFile).c_str(), GENERIC_WRITE,
                                              FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, CREATE_ALWAYS,
                                              FILE_ATTRIBUTE_NORMAL, nullptr));
        if (output) {
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
            startup.hStdOutput = output.get();
            startup.hStdError = output.get();
        }

        std::wstring line = commandLine(spec.command);
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &info))
            throw std::runtime_error(t("cannot run {} ({})", {spec.command[0], "error " + std::to_string(GetLastError())}));
        CloseHandle(info.hThread);
        return std::make_unique<WindowsProcess>(info.hProcess, info.dwProcessId);
    }
};

}  // namespace

std::unique_ptr<IProcessProbe> makeProcessProbe() { return std::make_unique<WindowsProbe>(); }
std::unique_ptr<IProcessLauncher> makeProcessLauncher() { return std::make_unique<WindowsLauncher>(); }

std::filesystem::path executablePath() {
    wchar_t buffer[32768];
    const DWORD size = GetModuleFileNameW(nullptr, buffer, 32768);
    return std::wstring(buffer, size);
}

std::uint64_t ownPeakRss() {
    const auto memory = readMemory(GetCurrentProcess());
    return memory ? memory->peakRss : 0;
}

std::optional<std::uint64_t> containerMemoryLimit() {
    // Windows containers enforce the limit with a Job Object.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    if (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &info, sizeof info, nullptr))
        return std::nullopt;
    if (info.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_JOB_MEMORY) return info.JobMemoryLimit;
    return std::nullopt;
}

// On Windows the agent resolves symbols itself.
std::vector<std::string> captureLines(const std::vector<std::string>&) { return {}; }

}  // namespace memscope
