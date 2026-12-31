#pragma once
#include <cstddef>
#include <cstdint>

namespace memscope::agent {

constexpr std::uint32_t kMaxFrames = 24;

// Zeroed pages; never goes through malloc.
void* allocatePages(std::size_t bytes);
void releasePages(void* pages, std::size_t bytes);

// Call stack starting at `caller`.
std::uint32_t captureStack(void* caller, void** frames, std::uint32_t capacity);

// Windows has no external symbol tool, so the agent does it all.
#ifdef _WIN32
constexpr bool kResolvesSymbols = true;
#else
constexpr bool kResolvesSymbols = false;
#endif

// Only Linux sees every allocation; elsewhere an unknown address proves nothing.
#ifdef __linux__
constexpr bool kSeesEveryAllocation = true;
#else
constexpr bool kSeesEveryAllocation = false;
#endif

struct FrameInfo {
    char module[1024];
    char symbol[512];
    char location[1024];  // filled on Windows only
    std::uint64_t offset;
};
// `full`: also resolve the symbol name (slow).
void describeFrame(void* pc, bool full, FrameInfo& out);

struct MemoryRange {
    std::uintptr_t begin;
    std::uintptr_t end;
};
// Global ranges (plus TLS on Linux); 0 = unsupported.
std::size_t globalRanges(MemoryRange* out, std::size_t capacity);

// Is this the loader's own allocation (e.g. thread TLS)?
bool isLoaderFrame(void* pc);
// Peak physical memory of the process; 0 = unknown.
std::uint64_t peakRss();

// Redirects malloc/free where preloading is not possible (Windows).
void installMallocHooks();

std::int64_t monotonicMs();
std::uint64_t currentPid();
void executableName(char* out, std::size_t size);
// Keeps the lock consistent across fork.
void installForkHandlers(void (*before)(), void (*after)());

}  // namespace memscope::agent
