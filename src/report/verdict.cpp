#include "report/verdict.hpp"

#include <algorithm>

namespace memscope {

int Verdict::exitCode() const {
    if (limitExceeded) return kLimitExceeded;
    if (heapErrors > 0) return kHeapError;
    if (leak == LeakStatus::Confirmed || leak == LeakStatus::Suspected) return kLeakFound;
    return targetFailed ? kTargetFailed : kOk;
}

Verdict judge(const MonitorResult& result, const std::vector<AgentReport>& reports) {
    Verdict verdict;
    verdict.limitExceeded = result.state.overLimit();
    verdict.targetFailed = result.exit && result.exit->code != 0 && !result.stoppedByUs;

    const bool measured = std::any_of(reports.begin(), reports.end(), [](const auto& r) { return r.final && !r.sampleInterval && r.allocations > 0; });
    for (const auto& report : reports) {
        verdict.heapErrors += report.errors.size();
        if (!report.final) continue;
        verdict.lostBytes += report.lostBytes;
        verdict.lostCount += report.lostCount;
    }
    if (verdict.lostBytes > 0) verdict.leak = LeakStatus::Confirmed;
    else if (result.state.trend.kind == TrendKind::Growing) verdict.leak = LeakStatus::Suspected;
    else if (measured || result.state.trend.kind == TrendKind::Stable) verdict.leak = LeakStatus::None;
    return verdict;
}

}  // namespace memscope
