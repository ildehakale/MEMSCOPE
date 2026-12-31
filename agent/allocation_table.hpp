#pragma once
#include <cstddef>
#include <cstdint>

#include "platform.hpp"
#include "tracker.hpp"

namespace memscope::agent {

struct Site {
    void* frames[kMaxFrames];
    std::uint32_t depth;
    bool selected;  // chosen for the report
    std::uint64_t hash;
    std::uint64_t liveBytes;
    std::uint64_t liveCount;
    std::uint64_t lostBytes;
    std::uint64_t lostCount;
    std::uint64_t totalBytes;
    std::uint64_t totalCount;
    std::uint64_t temporaryCount;  // freed before any other allocation
    std::uint64_t peakBytes;       // live share at the global peak
};

struct Block {
    std::uintptr_t address;
    std::size_t size;
    std::uint32_t site;
    std::uint32_t weight;  // allocations this sample stands for
    std::uint32_t sequence;
    Origin origin;
    bool guarded;
};

struct Totals {
    std::uint64_t liveBytes;
    std::uint64_t peakBytes;
    std::uint64_t lostBytes;
    std::uint64_t lostCount;
    std::uint64_t allocations;
    std::uint64_t frees;
    std::uint64_t temporary;
};

struct Stack {
    void* frames[kMaxFrames];
    std::uint32_t depth;
};

// Hash table of live blocks. The caller does the locking.
class AllocationTable {
public:
    bool initialize();
    void insert(void* pointer, std::size_t size, std::uint32_t weight, Origin origin, bool guarded, const Stack& stack);
    const Block* find(const void* pointer) const;
    void remove(const void* pointer);
    // Site of a block that was freed recently; 0 = unknown.
    std::uint32_t recentlyFreed(const void* pointer) const;
    // Marks unreachable blocks as lost.
    void classifyLost(const MemoryRange* roots, std::size_t rootCount);

    template <class Fn>
    void forEachBlock(Fn fn) const {
        for (std::size_t i = 0; i < capacity_; ++i)
            if (blocks_[i].address) fn(blocks_[i]);
    }

    const Totals& totals() const { return totals_; }
    const Site* sites() const { return sites_; }
    std::uint32_t siteCount() const { return siteCount_; }

private:
    struct Freed {
        std::uintptr_t address;
        std::uint32_t site;
    };

    std::uint32_t siteFor(const Stack& stack);
    std::size_t slotOf(std::uintptr_t address) const;
    bool grow();
    void markLost(const Block& block);
    void recordPeak();

    static constexpr std::uint32_t kMaxSites = 1u << 15;
    static constexpr std::size_t kFreedSlots = 1u << 12;
    Block* blocks_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t used_ = 0;
    Site* sites_ = nullptr;  // slot 0: overflow bucket
    std::uint32_t* siteIndex_ = nullptr;
    std::uint32_t siteCount_ = 1;
    Freed* freed_ = nullptr;
    std::uint32_t sequence_ = 0;
    std::uint64_t recordedPeak_ = 0;
    Totals totals_{};
};

}  // namespace memscope::agent
