#include <libproc.h>
#include <mach-o/dyld.h>
#include <unistd.h>

#include <algorithm>

#include "platform/process.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace {

class MacProbe final : public IProcessProbe {
public:
    std::optional<ProcessMemory> read(Pid pid) const override {
        proc_taskinfo info{};
        const int size = proc_pidinfo(static_cast<pid_t>(pid), PROC_PIDTASKINFO, 0, &info, sizeof info);
        if (size != static_cast<int>(sizeof info)) return std::nullopt;
        return ProcessMemory{info.pti_resident_size, info.pti_virtual_size, info.pti_resident_size};
    }

    std::vector<Pid> children(Pid parent) const override {
        std::vector<Pid> result;
        for (const pid_t pid : allPids()) {
            proc_bsdshortinfo info{};
            const int size = proc_pidinfo(pid, PROC_PIDT_SHORTBSDINFO, 0, &info, sizeof info);
            if (size == static_cast<int>(sizeof info) && info.pbsi_ppid == static_cast<std::uint32_t>(parent))
                result.push_back(pid);
        }
        return result;
    }

    std::vector<Pid> findByName(const std::string& name) const override {
        std::vector<Pid> result;
        for (const pid_t pid : allPids()) {
            char path[PROC_PIDPATHINFO_MAXSIZE] = {};
            if (pid == ::getpid() || proc_pidpath(pid, path, sizeof path) <= 0) continue;
            if (std::filesystem::path(path).filename() == name) result.push_back(pid);
        }
        std::sort(result.begin(), result.end());
        return result;
    }

private:
    static std::vector<pid_t> allPids() {
        const int count = proc_listallpids(nullptr, 0);
        if (count <= 0) return {};
        std::vector<pid_t> pids(static_cast<std::size_t>(count) + 64);
        const int got = proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
        pids.resize(static_cast<std::size_t>(std::max(got, 0)));
        return pids;
    }
};

}  // namespace

std::unique_ptr<IProcessProbe> makeProcessProbe() { return std::make_unique<MacProbe>(); }

std::filesystem::path executablePath() {
    char buffer[4096];
    std::uint32_t size = sizeof buffer;
    if (_NSGetExecutablePath(buffer, &size) != 0) return {};
    std::error_code ec;
    const auto resolved = std::filesystem::canonical(buffer, ec);
    return ec ? std::filesystem::path(buffer) : resolved;
}

std::optional<std::uint64_t> containerMemoryLimit() { return std::nullopt; }

}  // namespace memscope
