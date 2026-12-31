#pragma once
#include <vector>

#include "core/history.hpp"

namespace memscope {

enum class TrendKind { Insufficient, Stable, Growing };

struct Trend {
    TrendKind kind = TrendKind::Insufficient;
    double bytesPerSecond = 0;
    double floorGrowth = 0;  // total rise of the floor
};

struct TrendConfig {
    double minSeconds = 5;
    std::size_t minSamples = 24;
    double warmupRatio = 0.25;        // warm-up share is ignored
    double minGrowthBytes = 1 << 20;  // noise threshold
    double minGrowthRatio = 0.05;
};

// Looks for a steadily rising floor, not temporary peaks.
class TrendAnalyzer {
public:
    explicit TrendAnalyzer(TrendConfig config = {}) : config_(config) {}
    Trend analyze(const std::vector<MemorySample>& samples) const;

private:
    TrendConfig config_;
};

}  // namespace memscope
