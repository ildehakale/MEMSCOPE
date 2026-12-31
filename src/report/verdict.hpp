#pragma once
#include <vector>

#include "monitor/session.hpp"
#include "report/agent_report.hpp"

namespace memscope {

// Stable exit codes for CI and scripts.
enum ExitCode { kOk = 0, kError = 1, kLimitExceeded = 2, kLeakFound = 3, kTargetFailed = 4, kRegression = 5, kHeapError = 6 };

enum class LeakStatus { None, Suspected, Confirmed, Unknown };

struct Verdict {
    LeakStatus leak = LeakStatus::Unknown;
    bool limitExceeded = false;
    bool targetFailed = false;
    std::size_t heapErrors = 0;
    std::uint64_t lostBytes = 0;
    std::uint64_t lostCount = 0;

    int exitCode() const;
};

// Exact agent data takes priority over the trend estimate.
Verdict judge(const MonitorResult& result, const std::vector<AgentReport>& reports);

}  // namespace memscope
