#pragma once
#include <string>
#include <vector>

#include "analysis/analyzer.hpp"
#include "report/verdict.hpp"

namespace memscope {

std::string toJson(const ScanReport& report);
std::string toJson(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict);
// "-" means stdout.
void writeText(const std::string& path, const std::string& text);

}  // namespace memscope
