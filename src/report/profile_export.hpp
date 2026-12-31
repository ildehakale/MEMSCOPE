#pragma once
#include <string>
#include <vector>

#include "report/verdict.hpp"

namespace memscope {

// "main;load;parse 4096" lines for flamegraph.pl, speedscope, etc.
std::string toFoldedStacks(const std::vector<AgentReport>& reports, const std::string& metric);
// Metrics accepted above: live, lost, peak, total, temporary.
bool isMetric(const std::string& name);

// Self-contained page: summary, timeline, flame graph and tables.
std::string toHtml(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict);

}  // namespace memscope
