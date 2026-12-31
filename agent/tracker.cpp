#ifdef __MINGW32__
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__) || defined(MEMSCOPE_THREAD_KEY)
#include <pthread.h>
#endif

#include "tracker.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>

#include "allocation_table.hpp"
#include "report_writer.hpp"

#if defined(__GNUC__) && !defined(_WIN32) && !defined(__APPLE__)
// Lazy TLS may call malloc; prevent that.
#define MEMSCOPE_TLS __attribute__((tls_model("initial-exec"))) thread_local
#else
#define MEMSCOPE_TLS thread_local
#endif

namespace memscope::agent {
namespace {

class SpinLock {
public:
    void lock() {
        while (flag_.test_and_set(std::memory_order_acquire)) std::this_thread::yield();
    }
    void unlock() { flag_.clear(std::memory_order_release); }

private:
    std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
};

class Guard {
public:
    explicit Guard(SpinLock& lock) : lock_(lock) { lock_.lock(); }
    ~Guard() { lock_.unlock(); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;

private:
    SpinLock& lock_;
};

#ifdef __MINGW32__
// MinGW builds thread_local variables with malloc, which we hook.
class BusyFlag {
public:
    void initialize() { slot_ = TlsAlloc(); }
    explicit operator bool() const {
        const DWORD error = GetLastError();  // TlsGetValue resets it
        const bool busy = TlsGetValue(slot_) != nullptr;
        SetLastError(error);
        return busy;
    }
    BusyFlag& operator=(bool busy) {
        TlsSetValue(slot_, busy ? this : nullptr);
        return *this;
    }

private:
    DWORD slot_ = TLS_OUT_OF_INDEXES;
};
BusyFlag tBusy;
#elif defined(__APPLE__) || defined(MEMSCOPE_THREAD_KEY)
// Same problem on macOS: the first access to a thread_local calls malloc.
class BusyFlag {
public:
    void initialize() { pthread_key_create(&key_, nullptr); }
    explicit operator bool() const { return pthread_getspecific(key_) != nullptr; }
    BusyFlag& operator=(bool busy) {
        pthread_setspecific(key_, busy ? this : nullptr);
        return *this;
    }

private:
    pthread_key_t key_{};
};
BusyFlag tBusy;
#else
MEMSCOPE_TLS bool tBusy = false;  // the agent does not track its own allocations
#endif

struct BusyScope {
    BusyScope() { tBusy = true; }
    ~BusyScope() { tBusy = false; }
};

SpinLock gLock;
std::atomic<bool> gActive{false};
AllocationTable gTable;

constexpr std::size_t kGuardBytes = 16;
bool gGuard = false;

void fillGuard(void* pointer, std::size_t size) {
    auto* tail = static_cast<unsigned char*>(pointer) + size;
    for (std::size_t i = 0; i < kGuardBytes; ++i) tail[i] = static_cast<unsigned char>(0xC5 ^ i);
}

bool guardIntact(const Block& block) {
    const auto* tail = reinterpret_cast<const unsigned char*>(block.address) + block.size;
    for (std::size_t i = 0; i < kGuardBytes; ++i)
        if (tail[i] != static_cast<unsigned char>(0xC5 ^ i)) return false;
    return true;
}

// Poisson sampling: a block of Z bytes is picked with p = 1 - e^(-Z/R).
class Sampler {
public:
    void configure(double interval) { interval_ = interval; }
    double interval() const { return interval_; }
    bool enabled() const { return interval_ > 0; }

    // Returns how many allocations this one stands for; 0 = skip it.
    std::uint32_t weigh(std::size_t size) {
        if (!enabled()) return 1;
        if (!tRandom_) {
            tRandom_ = reinterpret_cast<std::uintptr_t>(&tRandom_) ^ 0x9E3779B97F4A7C15ULL;
            tBytesLeft_ = nextGap();
        }
        tBytesLeft_ -= static_cast<double>(size ? size : 1);
        if (tBytesLeft_ > 0) return 0;
        tBytesLeft_ = nextGap();
        // Random rounding keeps the integer weight unbiased.
        const double weight = 1 / (1 - std::exp(-static_cast<double>(size ? size : 1) / interval_));
        return static_cast<std::uint32_t>(std::min(weight + uniform(), 4e9));
    }

    // Lock-free check that spares most frees the lock.
    void remember(const void* pointer) { filter_[slot(pointer)].fetch_add(1, std::memory_order_relaxed); }
    void forget(const void* pointer) { filter_[slot(pointer)].fetch_sub(1, std::memory_order_relaxed); }
    bool mayKnow(const void* pointer) const {
        return !enabled() || filter_[slot(pointer)].load(std::memory_order_relaxed) != 0;
    }

private:
    static std::size_t slot(const void* pointer) {
        return (reinterpret_cast<std::uintptr_t>(pointer) >> 4) * 0x9E3779B1u % kSlots;
    }
    double uniform() {
        tRandom_ ^= tRandom_ << 13;
        tRandom_ ^= tRandom_ >> 7;
        tRandom_ ^= tRandom_ << 17;
        return static_cast<double>(tRandom_ >> 11) / 9007199254740992.0;
    }
    double nextGap() { return -std::log(1 - uniform()) * interval_; }

    static constexpr std::size_t kSlots = 65536;
    static MEMSCOPE_TLS double tBytesLeft_;
    static MEMSCOPE_TLS std::uint64_t tRandom_;
    double interval_ = 0;
    std::atomic<std::uint32_t> filter_[kSlots]{};
};
MEMSCOPE_TLS double Sampler::tBytesLeft_ = 0;
MEMSCOPE_TLS std::uint64_t Sampler::tRandom_ = 0;
Sampler gSampler;

// Fixed-size log; repeated errors only raise a counter.
class ErrorLog {
public:
    // Returns true for a new kind of error.
    bool add(HeapError error) {
        for (std::uint32_t i = 0; i < count_; ++i) {
            HeapError& known = errors_[i];
            const bool same = known.kind == error.kind && known.site == error.site &&
                              known.release.depth == error.release.depth &&
                              std::memcmp(known.release.frames, error.release.frames,
                                          error.release.depth * sizeof(void*)) == 0;
            if (!same) continue;
            ++known.count;
            return false;
        }
        if (count_ == kCapacity) return false;
        error.count = 1;
        errors_[count_++] = error;
        return true;
    }
    const HeapError* data() const { return errors_; }
    std::uint32_t size() const { return count_; }

private:
    static constexpr std::uint32_t kCapacity = 32;
    HeapError errors_[kCapacity]{};
    std::uint32_t count_ = 0;
};
ErrorLog gErrors;

// Fully passive unless the environment variable is set.
class Session {
public:
    Session() {
        const char* directory = std::getenv("MEMSCOPE_REPORT_DIR");
        if (!directory || !*directory) return;
#if defined(__MINGW32__) || defined(__APPLE__) || defined(MEMSCOPE_THREAD_KEY)
        tBusy.initialize();
#endif
        const BusyScope busy;
        new (writer_) ReportWriter(directory);
        if (!gTable.initialize()) return;
        if (const char* interval = std::getenv("MEMSCOPE_SAMPLE")) gSampler.configure(std::strtod(interval, nullptr));
        const char* guard = std::getenv("MEMSCOPE_GUARD");
        gGuard = guard && *guard == '1';
        installMallocHooks();
        installForkHandlers([] { gLock.lock(); }, [] { gLock.unlock(); });
        nextSnapshot_ = monotonicMs() + kSnapshotMs;
        gActive = true;
    }

    ~Session() {
        if (!gActive.exchange(false)) return;
        const BusyScope busy;
        // Collect roots first to avoid clashing with the loader lock.
        const std::size_t bytes = kMaxRanges * sizeof(MemoryRange);
        auto* roots = static_cast<MemoryRange*>(allocatePages(bytes));
        const std::size_t count = roots ? globalRanges(roots, kMaxRanges) : 0;
        report(true, roots, count);
        if (roots) releasePages(roots, bytes);
    }

    // Interim report for long-lived services.
    void snapshotIfDue() {
        const std::int64_t now = monotonicMs();
        std::int64_t due = nextSnapshot_.load(std::memory_order_relaxed);
        if (now < due || !nextSnapshot_.compare_exchange_strong(due, now + kSnapshotMs)) return;
        reportNow();
    }

    void reportNow() { report(false, nullptr, 0); }

private:
    static constexpr std::int64_t kSnapshotMs = 1000;
    static constexpr std::size_t kMaxRanges = 4096;

    // Thread TLS blocks live in the glibc cache; not leaks.
    static void dropLoaderSites(Site* sites, std::uint32_t count, Totals& totals) {
        for (std::uint32_t i = 1; i < count; ++i) {
            if (!sites[i].lostCount || !isLoaderFrame(sites[i].frames[0])) continue;
            totals.lostBytes -= sites[i].lostBytes;
            totals.lostCount -= sites[i].lostCount;
            sites[i].lostBytes = sites[i].lostCount = 0;
        }
    }

    static void checkGuards() {
        gTable.forEachBlock([](const Block& block) {
            if (block.guarded && !guardIntact(block))
                gErrors.add({ErrorKind::Overflow, block.origin, block.origin, block.site, block.size, 1, {}});
        });
    }

    void report(bool final, const MemoryRange* roots, std::size_t rootCount) {
        ReportData data{};
        HeapError errors[32];
        {
            const Guard guard(gLock);
            if (final) checkGuards();
            // A sampled graph has holes, so reachability would lie.
            if (final && !gSampler.enabled()) gTable.classifyLost(roots, rootCount);
            data.totals = gTable.totals();
            data.siteCount = gTable.siteCount();
            data.sites = static_cast<Site*>(allocatePages(data.siteCount * sizeof(Site)));
            if (data.sites) std::memcpy(data.sites, gTable.sites(), data.siteCount * sizeof(Site));
            data.errorCount = gErrors.size();
            std::copy_n(gErrors.data(), data.errorCount, errors);
        }
        if (!data.sites) return;
        data.errors = errors;
        data.sampleInterval = static_cast<std::uint64_t>(gSampler.interval());
        data.final = final;
        if (final) dropLoaderSites(data.sites, data.siteCount, data.totals);
        reinterpret_cast<const ReportWriter*>(writer_)->write(data);
        releasePages(data.sites, data.siteCount * sizeof(Site));
    }

    alignas(ReportWriter) unsigned char writer_[sizeof(ReportWriter)];
    std::atomic<std::int64_t> nextSnapshot_{0};
};

// Must be built before and destroyed after user globals.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(disable : 4073)
#pragma init_seg(lib)
Session gSession;
#elif defined(__APPLE__)
Session gSession;
#else
__attribute__((init_priority(101))) Session gSession;
#endif

}  // namespace

std::size_t guardBytes() noexcept { return gGuard && gActive.load(std::memory_order_relaxed) ? kGuardBytes : 0; }

void onAllocate(void* pointer, std::size_t size, void* caller, Origin origin, std::size_t guard) noexcept {
    if (!pointer || !gActive.load(std::memory_order_relaxed) || tBusy) return;
    const BusyScope busy;
    const std::uint32_t weight = gSampler.weigh(size);
    if (weight == 0) return;
    Stack stack;
    stack.depth = captureStack(caller, stack.frames, kMaxFrames);
    if (guard) fillGuard(pointer, size);
    {
        const Guard lock(gLock);
        gTable.insert(pointer, size, weight, origin, guard != 0, stack);
        if (gSampler.enabled()) gSampler.remember(pointer);
    }
    gSession.snapshotIfDue();
}

bool onRelease(void* pointer, void* caller, Origin origin) noexcept {
    if (!pointer || !gActive.load(std::memory_order_relaxed) || tBusy || !gSampler.mayKnow(pointer)) return false;
    const BusyScope busy;
    bool tracked = false;
    bool newError = false;
    {
        const Guard lock(gLock);
        HeapError error{};
        bool failed = false;
        if (const Block* found = gTable.find(pointer)) {
            const Block block = *found;
            tracked = true;
            error = {ErrorKind::MismatchedFree, block.origin, origin, block.site, block.size, 1, {}};
            failed = block.origin != origin;
            if (block.guarded && !guardIntact(block)) {
                error.kind = ErrorKind::Overflow;
                failed = true;
            }
            gTable.remove(pointer);
            if (gSampler.enabled()) gSampler.forget(pointer);
        } else if (const std::uint32_t site = kSeesEveryAllocation && !gSampler.enabled() ? gTable.recentlyFreed(pointer) : 0) {
            error = {ErrorKind::DoubleFree, origin, origin, site, 0, 1, {}};
            failed = true;
        }
        if (failed) {
            error.release.depth = captureStack(caller, error.release.frames, kMaxFrames);
            newError = gErrors.add(error);
        }
    }
    // The real free may abort, so save the evidence now.
    if (newError) gSession.reportNow();
    return tracked;
}

std::size_t guardedSize(const void* pointer) noexcept {
    if (!gGuard || !pointer || !gActive.load(std::memory_order_relaxed)) return 0;
    const Guard lock(gLock);
    const Block* block = gTable.find(pointer);
    return block && block->guarded ? block->size : 0;
}

}  // namespace memscope::agent
