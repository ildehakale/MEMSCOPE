#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace memscope {

using Pid = std::int64_t;

struct ProcessMemory {
    std::uint64_t rss = 0;
    std::uint64_t virtualSize = 0;
    std::uint64_t peakRss = 0;
};

struct ExitInfo {
    int code = 0;
    std::uint64_t peakRss = 0;  // 0 = unknown
};

// Reads process memory.
class IProcessProbe {
public:
    virtual ~IProcessProbe() = default;
    virtual std::optional<ProcessMemory> read(Pid pid) const = 0;
    virtual std::vector<Pid> children(Pid pid) const = 0;
    virtual std::vector<Pid> findByName(const std::string& name) const = 0;
};

// A launched process.
class IProcess {
public:
    virtual ~IProcess() = default;
    virtual Pid pid() const = 0;
    virtual std::optional<ExitInfo> poll() = 0;
    virtual void terminate() = 0;
    virtual void kill() = 0;
};

struct LaunchSpec {
    std::vector<std::string> command;
    std::vector<std::pair<std::string, std::string>> environment;
    std::string outputFile;  // empty: write to the terminal
};

class IProcessLauncher {
public:
    virtual ~IProcessLauncher() = default;
    // Throws std::runtime_error on failure.
    virtual std::unique_ptr<IProcess> launch(const LaunchSpec& spec) const = 0;
};

std::unique_ptr<IProcessProbe> makeProcessProbe();
std::unique_ptr<IProcessLauncher> makeProcessLauncher();

}  // namespace memscope
