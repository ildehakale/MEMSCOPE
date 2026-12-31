#include "allocation_table.hpp"

#include <algorithm>
#include <cstring>

namespace memscope::agent {
namespace {

std::uint64_t mix(std::uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    return x ^ (x >> 33);
}

// Walks the block graph starting from the roots.
class ReachabilityMarker {
public:
    ReachabilityMarker(const Block* sorted, std::size_t count, std::uint8_t* marks, std::uint32_t* stack)
        : blocks_(sorted), count_(count), marks_(marks), stack_(stack) {}

    void run(const MemoryRange* roots, std::size_t rootCount) {
        for (std::size_t i = 0; i < rootCount; ++i) scan(roots[i].begin, roots[i].end);
        while (top_ > 0) {
            const Block& block = blocks_[stack_[--top_]];
            scan(block.address, block.address + block.size);
        }
    }

private:
#if defined(__GNUC__)
    __attribute__((no_sanitize("address")))
#endif
    void scan(std::uintptr_t begin, std::uintptr_t end) {
        constexpr std::uintptr_t kWord = sizeof(std::uintptr_t);
        for (std::uintptr_t at = (begin + kWord - 1) & ~(kWord - 1); at + kWord <= end; at += kWord)
            visit(*reinterpret_cast<const volatile std::uintptr_t*>(at));
    }

    void visit(std::uintptr_t value) {
        if (value < blocks_[0].address || value > blocks_[count_ - 1].address + blocks_[count_ - 1].size) return;
        const Block* next = std::upper_bound(blocks_, blocks_ + count_, value,
                                             [](std::uintptr_t v, const Block& b) { return v < b.address; });
        if (next == blocks_) return;
        const Block& block = *(next - 1);
        // The last 8 bytes may overlap the allocator's next block header.
        if (value != block.address && value + sizeof(void*) >= block.address + block.size) return;
        const auto index = static_cast<std::size_t>(&block - blocks_);
        if (marks_[index]) return;
        marks_[index] = 1;
        stack_[top_++] = static_cast<std::uint32_t>(index);
    }

    const Block* blocks_;
    std::size_t count_;
    std::uint8_t* marks_;
    std::uint32_t* stack_;
    std::size_t top_ = 0;
};

}  // namespace

bool AllocationTable::initialize() {
    capacity_ = 1u << 12;
    blocks_ = static_cast<Block*>(allocatePages(capacity_ * sizeof(Block)));
    sites_ = static_cast<Site*>(allocatePages(kMaxSites * sizeof(Site)));
    siteIndex_ = static_cast<std::uint32_t*>(allocatePages(kMaxSites * 2 * sizeof(std::uint32_t)));
    freed_ = static_cast<Freed*>(allocatePages(kFreedSlots * sizeof(Freed)));
    return blocks_ && sites_ && siteIndex_ && freed_;
}

std::size_t AllocationTable::slotOf(std::uintptr_t address) const {
    std::size_t slot = mix(address) & (capacity_ - 1);
    while (blocks_[slot].address != 0 && blocks_[slot].address != address) slot = (slot + 1) & (capacity_ - 1);
    return slot;
}

bool AllocationTable::grow() {
    Block* const old = blocks_;
    const std::size_t oldCapacity = capacity_;
    auto* fresh = static_cast<Block*>(allocatePages(oldCapacity * 2 * sizeof(Block)));
    if (!fresh) return false;
    blocks_ = fresh;
    capacity_ = oldCapacity * 2;
    for (std::size_t i = 0; i < oldCapacity; ++i)
        if (old[i].address) blocks_[slotOf(old[i].address)] = old[i];
    releasePages(old, oldCapacity * sizeof(Block));
    return true;
}

std::uint32_t AllocationTable::siteFor(const Stack& stack) {
    std::uint64_t hash = stack.depth;
    for (std::uint32_t i = 0; i < stack.depth; ++i)
        hash = mix(hash ^ reinterpret_cast<std::uintptr_t>(stack.frames[i]));
    std::size_t slot = hash & (kMaxSites * 2 - 1);
    for (; siteIndex_[slot]; slot = (slot + 1) & (kMaxSites * 2 - 1))
        if (sites_[siteIndex_[slot]].hash == hash) return siteIndex_[slot];
    if (siteCount_ == kMaxSites) return 0;

    Site& site = sites_[siteCount_];
    std::memcpy(site.frames, stack.frames, stack.depth * sizeof(void*));
    site.depth = stack.depth;
    site.hash = hash;
    siteIndex_[slot] = siteCount_;
    return siteCount_++;
}

void AllocationTable::insert(void* pointer, std::size_t size, std::uint32_t weight, Origin origin, bool guarded,
                             const Stack& stack) {
    if (used_ * 10 >= capacity_ * 7 && !grow() && used_ + 1 >= capacity_) return;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (blocks_[slotOf(address)].address) remove(pointer);  // missed free
    Freed& freed = freed_[mix(address) & (kFreedSlots - 1)];
    if (freed.address == address) freed = {};

    const std::uint32_t index = siteFor(stack);
    blocks_[slotOf(address)] = {address, size, index, weight, ++sequence_, origin, guarded};
    ++used_;
    const std::uint64_t bytes = std::uint64_t{size} * weight;
    Site& site = sites_[index];
    site.liveBytes += bytes;
    site.liveCount += weight;
    site.totalBytes += bytes;
    site.totalCount += weight;
    totals_.allocations += weight;
    totals_.liveBytes += bytes;
    if (totals_.liveBytes > totals_.peakBytes) {
        totals_.peakBytes = totals_.liveBytes;
        recordPeak();
    }
}

// Copying every site is costly, so the split is refreshed per 1% growth.
void AllocationTable::recordPeak() {
    if (totals_.peakBytes < recordedPeak_ + recordedPeak_ / 100 + 4096 && recordedPeak_) return;
    recordedPeak_ = totals_.peakBytes;
    for (std::uint32_t i = 0; i < siteCount_; ++i) sites_[i].peakBytes = sites_[i].liveBytes;
}

const Block* AllocationTable::find(const void* pointer) const {
    const Block& block = blocks_[slotOf(reinterpret_cast<std::uintptr_t>(pointer))];
    return block.address ? &block : nullptr;
}

std::uint32_t AllocationTable::recentlyFreed(const void* pointer) const {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    const Freed& freed = freed_[mix(address) & (kFreedSlots - 1)];
    return freed.address == address ? freed.site : 0;
}

void AllocationTable::remove(const void* pointer) {
    std::size_t hole = slotOf(reinterpret_cast<std::uintptr_t>(pointer));
    const Block block = blocks_[hole];
    if (!block.address) return;

    // Shift later entries back to keep the probe chain intact.
    for (std::size_t next = (hole + 1) & (capacity_ - 1); blocks_[next].address; next = (next + 1) & (capacity_ - 1)) {
        const std::size_t home = mix(blocks_[next].address) & (capacity_ - 1);
        if (((next - home) & (capacity_ - 1)) >= ((next - hole) & (capacity_ - 1))) {
            blocks_[hole] = blocks_[next];
            hole = next;
        }
    }
    blocks_[hole] = {};
    --used_;
    freed_[mix(block.address) & (kFreedSlots - 1)] = {block.address, block.site};

    const std::uint64_t bytes = std::uint64_t{block.size} * block.weight;
    Site& site = sites_[block.site];
    site.liveBytes -= bytes;
    site.liveCount -= block.weight;
    totals_.liveBytes -= bytes;
    totals_.frees += block.weight;
    if (block.sequence == sequence_) {
        site.temporaryCount += block.weight;
        totals_.temporary += block.weight;
    }
}

void AllocationTable::markLost(const Block& block) {
    const std::uint64_t bytes = std::uint64_t{block.size} * block.weight;
    sites_[block.site].lostBytes += bytes;
    sites_[block.site].lostCount += block.weight;
    totals_.lostBytes += bytes;
    totals_.lostCount += block.weight;
}

void AllocationTable::classifyLost(const MemoryRange* roots, std::size_t rootCount) {
    if (used_ == 0) return;
    const std::size_t bytes = used_ * (sizeof(Block) + sizeof(std::uint32_t) + 1);
    void* scratch = rootCount ? allocatePages(bytes) : nullptr;
    if (!scratch) {
        // Without reachability analysis, everything still live is lost.
        for (std::size_t i = 0; i < capacity_; ++i)
            if (blocks_[i].address) markLost(blocks_[i]);
        return;
    }
    auto* sorted = static_cast<Block*>(scratch);
    auto* stack = reinterpret_cast<std::uint32_t*>(sorted + used_);
    auto* marks = reinterpret_cast<std::uint8_t*>(stack + used_);
    std::copy_if(blocks_, blocks_ + capacity_, sorted, [](const Block& b) { return b.address != 0; });
    std::sort(sorted, sorted + used_, [](const Block& a, const Block& b) { return a.address < b.address; });
    ReachabilityMarker(sorted, used_, marks, stack).run(roots, rootCount);
    for (std::size_t i = 0; i < used_; ++i)
        if (!marks[i]) markLost(sorted[i]);
    releasePages(scratch, bytes);
}

}  // namespace memscope::agent
