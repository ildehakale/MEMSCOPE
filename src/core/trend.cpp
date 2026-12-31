#include "core/trend.hpp"

#include <algorithm>
#include <array>

namespace memscope {

Trend TrendAnalyzer::analyze(const std::vector<MemorySample>& samples) const {
    Trend trend;
    if (samples.size() < config_.minSamples) return trend;
    if (samples.back().seconds - samples.front().seconds < config_.minSeconds) return trend;

    constexpr std::size_t kBuckets = 8;
    const auto first = static_cast<std::size_t>(static_cast<double>(samples.size()) * config_.warmupRatio);
    const std::size_t usable = samples.size() - first;
    if (usable < kBuckets) return trend;

    std::array<double, kBuckets> floors{};
    for (std::size_t b = 0; b < kBuckets; ++b) {
        const auto begin = samples.begin() + static_cast<std::ptrdiff_t>(first + usable * b / kBuckets);
        const auto end = samples.begin() + static_cast<std::ptrdiff_t>(first + usable * (b + 1) / kBuckets);
        floors[b] = static_cast<double>(
            std::min_element(begin, end, [](const auto& x, const auto& y) { return x.rssFloor < y.rssFloor; })
                ->rssFloor);
    }

    int rises = 0;
    for (std::size_t b = 1; b < kBuckets; ++b) rises += floors[b] > floors[b - 1];

    trend.floorGrowth = floors.back() - floors.front();
    const double span = samples.back().seconds - samples[first].seconds;
    // The floor difference spans 7/8 of the duration.
    trend.bytesPerSecond = span > 0 ? trend.floorGrowth / (span * (kBuckets - 1) / kBuckets) : 0;

    const double threshold = std::max(config_.minGrowthBytes, floors.front() * config_.minGrowthRatio);
    // Growth must continue in the second half; otherwise it is a plateau.
    const bool stillRising = floors.back() - floors[kBuckets / 2] > trend.floorGrowth * 0.2;
    trend.kind = rises >= 6 && stillRising && trend.floorGrowth >= threshold ? TrendKind::Growing
                                                                             : TrendKind::Stable;
    return trend;
}

}  // namespace memscope
