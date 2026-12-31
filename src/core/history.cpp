#include "core/history.hpp"

#include <algorithm>

namespace memscope {

History::History(std::size_t capacity, double recentSeconds)
    : capacity_(std::max<std::size_t>(capacity & ~std::size_t{1}, 16)), recentSeconds_(recentSeconds) {}

MemorySample History::merge(const MemorySample& a, const MemorySample& b) {
    MemorySample out = b;
    out.rss = std::max(a.rss, b.rss);
    out.rssFloor = std::min(a.rssFloor, b.rssFloor);
    out.virtualSize = std::max(a.virtualSize, b.virtualSize);
    out.processes = std::max(a.processes, b.processes);
    return out;
}

void History::add(MemorySample sample) {
    sample.rssFloor = sample.rss;

    recent_.push_back(sample);
    while (recent_.size() > 2 && recent_[1].seconds < sample.seconds - recentSeconds_) recent_.pop_front();

    pending_ = pendingCount_ == 0 ? sample : merge(pending_, sample);
    if (++pendingCount_ < stride_) return;
    overall_.push_back(pending_);
    pendingCount_ = 0;
    if (overall_.size() >= capacity_) compact();
}

void History::compact() {
    const std::size_t half = overall_.size() / 2;
    for (std::size_t i = 0; i < half; ++i) overall_[i] = merge(overall_[2 * i], overall_[2 * i + 1]);
    overall_.resize(half);
    stride_ *= 2;
}

}  // namespace memscope
