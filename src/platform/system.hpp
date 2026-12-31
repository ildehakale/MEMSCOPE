#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace memscope {

std::filesystem::path executablePath();
// Peak memory of this process itself.
std::uint64_t ownPeakRss();
// Docker/cgroup memory limit.
std::optional<std::uint64_t> containerMemoryLimit();
// Runs a command and returns its stdout lines.
std::vector<std::string> captureLines(const std::vector<std::string>& command);

// Temporary folder that deletes itself.
class TempDirectory {
public:
    TempDirectory();
    ~TempDirectory();
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// Ctrl+C and SIGTERM flag.
class StopSignal {
public:
    static void install();
    static bool requested();
};

}  // namespace memscope
