#pragma once
#include <cstddef>
#include <cstdint>

// Narrow interface used by the hooks.
namespace memscope::agent {

enum class Origin : std::uint8_t { Malloc, New, NewArray };

// Extra bytes to request behind each block; 0 unless overflow checks are on.
std::size_t guardBytes() noexcept;
void onAllocate(void* pointer, std::size_t size, void* caller, Origin origin, std::size_t guard) noexcept;
// Call BEFORE the real free; true if the block was tracked.
bool onRelease(void* pointer, void* caller, Origin origin) noexcept;
// Requested size of a guarded block; 0 = not tracked.
std::size_t guardedSize(const void* pointer) noexcept;

}  // namespace memscope::agent

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#define MEMSCOPE_CALLER() _ReturnAddress()
#else
#define MEMSCOPE_CALLER() __builtin_extract_return_addr(__builtin_return_address(0))
#endif
