#pragma once
#include <string>

#include "analysis/analyzer.hpp"

namespace memscope {

// SARIF 2.1.0, understood by GitHub code scanning. `base` is the repository root.
std::string toSarif(const ScanReport& report, const std::string& base);

}  // namespace memscope
