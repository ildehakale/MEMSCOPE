#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

#include "platform/process.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

fs::path procDir(Pid pid) { return fs::path("/proc") / std::to_string(pid); }

template <class Fn>
void forEachProcess(Fn fn) {
    std::error_code ec;
    for (fs::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c); }))
            fn(static_cast<Pid>(std::stoll(name)));
    }
}

class LinuxProbe final : public IProcessProbe {
public:
    std::optional<ProcessMemory> read(Pid pid) const override {
        std::ifstream status(procDir(pid) / "status");
        ProcessMemory memory;
        bool found = false;
        for (std::string line; std::getline(status, line);) {
            std::istringstream fields(line);
            std::string key;
            std::uint64_t kb = 0;
            if (!(fields >> key >> kb)) continue;
            if (key == "VmSize:") memory.virtualSize = kb * 1024;
            else if (key == "VmHWM:") memory.peakRss = kb * 1024;
            else if (key == "VmRSS:") {
                memory.rss = kb * 1024;
                found = true;
                break;
            }
        }
        // Zombie processes have no VmRSS.
        return found ? std::optional(memory) : std::nullopt;
    }

    std::vector<Pid> children(Pid pid) const override {
        std::vector<Pid> result;
        std::error_code ec;
        bool supported = false;
        for (fs::directory_iterator it(procDir(pid) / "task", ec), end; !ec && it != end; it.increment(ec)) {
            std::ifstream file(it->path() / "children");
            supported = supported || file.is_open();
            for (Pid child; file >> child;) result.push_back(child);
        }
        return supported ? result : childrenByScan(pid);
    }

    std::vector<Pid> findByName(const std::string& name) const override {
        std::vector<Pid> result;
        forEachProcess([&](Pid pid) {
            if (pid == ::getpid()) return;
            std::ifstream cmdline(procDir(pid) / "cmdline");
            std::string argv0;
            std::getline(cmdline, argv0, '\0');
            std::ifstream commFile(procDir(pid) / "comm");
            std::string comm;
            std::getline(commFile, comm);
            if (comm == name || fs::path(argv0).filename() == name) result.push_back(pid);
        });
        std::sort(result.begin(), result.end());
        return result;
    }

private:
    // When the kernel has no "children" file.
    static std::vector<Pid> childrenByScan(Pid parent) {
        std::vector<Pid> result;
        forEachProcess([&](Pid pid) {
            std::ifstream file(procDir(pid) / "stat");
            std::string line;
            std::getline(file, line);
            const auto close = line.rfind(')');
            if (close == std::string::npos) return;
            std::istringstream fields(line.substr(close + 1));
            char state = 0;
            Pid ppid = 0;
            if (fields >> state >> ppid && ppid == parent) result.push_back(pid);
        });
        return result;
    }
};

}  // namespace

std::unique_ptr<IProcessProbe> makeProcessProbe() { return std::make_unique<LinuxProbe>(); }

fs::path executablePath() {
    std::error_code ec;
    return fs::read_symlink("/proc/self/exe", ec);
}

std::optional<std::uint64_t> containerMemoryLimit() {
    // cgroup v2 first, then v1.
    for (const char* path : {"/sys/fs/cgroup/memory.max", "/sys/fs/cgroup/memory/memory.limit_in_bytes"}) {
        std::ifstream file(path);
        std::uint64_t limit = 0;
        // In v1, "unlimited" is a huge number.
        if (file >> limit && limit > 0 && limit < (std::uint64_t{1} << 60)) return limit;
    }
    return std::nullopt;
}

}  // namespace memscope
