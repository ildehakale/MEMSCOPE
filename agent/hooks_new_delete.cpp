// macOS/Windows: replaces global operator new/delete.
#include <cstdint>
#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <malloc.h>
#endif

#include "real_malloc.hpp"
#include "tracker.hpp"

namespace {

using memscope::agent::Origin;
constexpr std::size_t kDefaultAlign = __STDCPP_DEFAULT_NEW_ALIGNMENT__;

void* rawAllocate(std::size_t size, std::size_t align) {
    if (align <= kDefaultAlign) return memscope::agent::realMalloc(size ? size : 1);
#ifdef _WIN32
    return _aligned_malloc(size ? size : 1, align);
#else
    void* out = nullptr;
    return ::posix_memalign(&out, align, size ? size : 1) == 0 ? out : nullptr;
#endif
}

void rawRelease(void* pointer, std::size_t align) {
#ifdef _WIN32
    if (align > kDefaultAlign) return _aligned_free(pointer);
#else
    (void)align;
#endif
    memscope::agent::realFree(pointer);
}

void* allocate(std::size_t size, std::size_t align, void* caller, Origin origin) {
    std::size_t guard = memscope::agent::guardBytes();
    if (size > SIZE_MAX - guard) guard = 0;
    for (;;) {
        if (void* pointer = rawAllocate(size + guard, align)) {
            memscope::agent::onAllocate(pointer, size, caller, origin, guard);
            return pointer;
        }
        const std::new_handler handler = std::get_new_handler();
        if (!handler) throw std::bad_alloc();
        handler();
    }
}

void* allocateQuiet(std::size_t size, std::size_t align, void* caller, Origin origin) noexcept {
    try {
        return allocate(size, align, caller, origin);
    } catch (...) {
        return nullptr;
    }
}

void release(void* pointer, void* caller, Origin origin, std::size_t align = 1) noexcept {
    if (!pointer) return;
    memscope::agent::onRelease(pointer, caller, origin);
    rawRelease(pointer, align);
}

std::size_t value(std::align_val_t align) { return static_cast<std::size_t>(align); }

}  // namespace

#define ONE MEMSCOPE_CALLER(), Origin::New
#define MANY MEMSCOPE_CALLER(), Origin::NewArray

void* operator new(std::size_t n) { return allocate(n, 1, ONE); }
void* operator new[](std::size_t n) { return allocate(n, 1, MANY); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return allocateQuiet(n, 1, ONE); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return allocateQuiet(n, 1, MANY); }
void* operator new(std::size_t n, std::align_val_t a) { return allocate(n, value(a), ONE); }
void* operator new[](std::size_t n, std::align_val_t a) { return allocate(n, value(a), MANY); }
void* operator new(std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept {
    return allocateQuiet(n, value(a), ONE);
}
void* operator new[](std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept {
    return allocateQuiet(n, value(a), MANY);
}

void operator delete(void* p) noexcept { release(p, ONE); }
void operator delete[](void* p) noexcept { release(p, MANY); }
void operator delete(void* p, std::size_t) noexcept { release(p, ONE); }
void operator delete[](void* p, std::size_t) noexcept { release(p, MANY); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p, ONE); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p, MANY); }
void operator delete(void* p, std::align_val_t a) noexcept { release(p, ONE, value(a)); }
void operator delete[](void* p, std::align_val_t a) noexcept { release(p, MANY, value(a)); }
void operator delete(void* p, std::size_t, std::align_val_t a) noexcept { release(p, ONE, value(a)); }
void operator delete[](void* p, std::size_t, std::align_val_t a) noexcept { release(p, MANY, value(a)); }
void operator delete(void* p, std::align_val_t a, const std::nothrow_t&) noexcept { release(p, ONE, value(a)); }
void operator delete[](void* p, std::align_val_t a, const std::nothrow_t&) noexcept { release(p, MANY, value(a)); }
