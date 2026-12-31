#include "report/heap_growth.hpp"

#include <algorithm>

namespace memscope {
namespace {

// Module offsets identify a stack even when load addresses move.
std::string keyOf(std::uint64_t pid, const AllocationSite& site) {
    std::string key = std::to_string(pid);
    for (const auto& frame : site.frames) key += '|' + frame.module + '+' + frame.offset;
    return key;
}

}  // namespace

std::vector<Growth> compareSnapshots(const std::vector<AgentReport>& before, const std::vector<AgentReport>& after) {
    std::map<std::string, const AllocationSite*> old;
    for (const auto& report : before)
        for (const auto& site : report.sites) old[keyOf(report.pid, site)] = &site;

    std::vector<Growth> out;
    for (const auto& report : after)
        for (const auto& site : report.sites) {
            const auto found = old.find(keyOf(report.pid, site));
            Growth growth{site, found == old.end() ? 0 : found->second->liveBytes, site.liveBytes};
            if (growth.after <= growth.before) continue;
            const std::uint64_t count = found == old.end() ? 0 : found->second->liveCount;
            growth.site.liveBytes = growth.after - growth.before;
            growth.site.liveCount = site.liveCount > count ? site.liveCount - count : 0;
            out.push_back(std::move(growth));
        }
    std::sort(out.begin(), out.end(),
              [](const Growth& a, const Growth& b) { return a.site.liveBytes > b.site.liveBytes; });
    return out;
}

std::vector<AgentReport> growthReports(const std::vector<Growth>& growth) {
    AgentReport report;
    for (const auto& item : growth) report.sites.push_back(item.site);
    return {report};
}

void SnapshotRecorder::tick(double now) {
    if (now < next_) return;
    next_ = now + interval_;
    auto reports = readAgentReports(directory_);
    if (reports.empty()) return;
    snapshots_.push_back({now, std::move(reports)});
    if (snapshots_.size() < 16) return;
    // Thin out the past and slow down: memory stays fixed.
    std::vector<Snapshot> kept;
    for (std::size_t i = 1; i < snapshots_.size(); i += 2) kept.push_back(std::move(snapshots_[i]));
    snapshots_ = std::move(kept);
    interval_ *= 2;
}

// The first quarter counts as warm-up.
const SnapshotRecorder::Snapshot* SnapshotRecorder::start() const {
    if (snapshots_.size() < 3) return nullptr;
    const double warm = snapshots_.back().at * 0.25;
    for (const auto& snapshot : snapshots_)
        if (snapshot.at >= warm) return &snapshot;
    return nullptr;
}

std::vector<Growth> SnapshotRecorder::growth() const {
    const Snapshot* first = start();
    return first ? compareSnapshots(first->reports, snapshots_.back().reports) : std::vector<Growth>{};
}

double SnapshotRecorder::span() const {
    const Snapshot* first = start();
    return first ? snapshots_.back().at - first->at : 0;
}

}  // namespace memscope
