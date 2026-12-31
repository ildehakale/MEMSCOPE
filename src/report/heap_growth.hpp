#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "report/agent_report.hpp"

namespace memscope {

struct Growth {
    AllocationSite site;  // liveBytes/liveCount hold the difference
    std::uint64_t before = 0;
    std::uint64_t after = 0;
};

// Sites whose live memory grew between two snapshots, largest first.
std::vector<Growth> compareSnapshots(const std::vector<AgentReport>& before, const std::vector<AgentReport>& after);
// Packs growing sites as reports, so symbolizing and grouping are shared.
std::vector<AgentReport> growthReports(const std::vector<Growth>& growth);

// Keeps a few snapshots of a running program, spread over its lifetime.
class SnapshotRecorder {
public:
    explicit SnapshotRecorder(std::filesystem::path directory) : directory_(std::move(directory)) {}
    void tick(double now);
    // Growth since warm-up; empty when there is too little data.
    std::vector<Growth> growth() const;
    double span() const;

private:
    struct Snapshot {
        double at;
        std::vector<AgentReport> reports;
    };
    const Snapshot* start() const;

    std::filesystem::path directory_;
    std::vector<Snapshot> snapshots_;
    double interval_ = 1;
    double next_ = 1.5;  // the agent writes its first snapshot after 1 s
};

}  // namespace memscope
