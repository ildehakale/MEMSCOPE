#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace memscope {

struct MemorySample {
    double seconds = 0;          // since the start
    std::uint64_t rss = 0;       // physical memory
    std::uint64_t rssFloor = 0;  // lowest of the merged samples
    std::uint64_t virtualSize = 0;
    int processes = 0;
};

// Unlimited time in fixed memory: resolution halves when full.
class History {
public:
    History() : History(4096, 60) {}
    History(std::size_t capacity, double recentSeconds);

    void add(MemorySample sample);

    const std::vector<MemorySample>& overall() const { return overall_; }
    const std::deque<MemorySample>& recent() const { return recent_; }
    double recentWindow() const { return recentSeconds_; }

private:
    static MemorySample merge(const MemorySample& a, const MemorySample& b);
    void compact();

    std::size_t capacity_;
    double recentSeconds_;
    std::size_t stride_ = 1;
    std::size_t pendingCount_ = 0;
    MemorySample pending_;
    std::vector<MemorySample> overall_;
    std::deque<MemorySample> recent_;
};

}  // namespace memscope
