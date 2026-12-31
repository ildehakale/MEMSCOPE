// Linux: wraps the malloc family via LD_PRELOAD.
#include <cstdlib>
#include <dlfcn.h>
#include <errno.h>
#include <malloc.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "tracker.hpp"

#define MEMSCOPE_EXPORT extern "C" __attribute__((visibility("default")))

namespace {

using MallocFn = void* (*)(std::size_t);
using FreeFn = void (*)(void*);
using CallocFn = void* (*)(std::size_t, std::size_t);
using ReallocFn = void* (*)(void*, std::size_t);
using AlignedFn = void* (*)(std::size_t, std::size_t);
using PosixAlignedFn = int (*)(void**, std::size_t, std::size_t);

struct RealFunctions {
    MallocFn malloc;
    FreeFn free;
    CallocFn calloc;
    ReallocFn realloc;
    AlignedFn alignedAlloc;
    AlignedFn memalign;
    PosixAlignedFn posixMemalign;
    std::size_t (*usableSize)(void*);
};
RealFunctions gReal;
std::atomic<bool> gReady{false};

// Small arena used when dlsym itself needs memory.
alignas(16) char gBootstrap[16384];
std::atomic<std::size_t> gBootstrapUsed{0};

void* bootstrapAllocate(std::size_t size) {
    const std::size_t rounded = (size + 15) & ~std::size_t{15};
    const std::size_t at = gBootstrapUsed.fetch_add(rounded);
    return at + rounded <= sizeof gBootstrap ? gBootstrap + at : nullptr;
}

bool isBootstrap(const void* p) {
    return p >= static_cast<const void*>(gBootstrap) && p < static_cast<const void*>(gBootstrap + sizeof gBootstrap);
}

template <class Fn>
void load(Fn& target, const char* name) {
    void* symbol = ::dlsym(RTLD_NEXT, name);
    ::memcpy(&target, &symbol, sizeof symbol);
}

__attribute__((tls_model("initial-exec"))) thread_local bool tResolving = false;

// false: still resolving, use the bootstrap arena.
bool resolve() {
    if (gReady.load(std::memory_order_acquire)) return true;
    if (tResolving) return false;
    tResolving = true;
    RealFunctions real{};
    load(real.malloc, "malloc");
    load(real.free, "free");
    load(real.calloc, "calloc");
    load(real.realloc, "realloc");
    load(real.alignedAlloc, "aligned_alloc");
    load(real.memalign, "memalign");
    load(real.posixMemalign, "posix_memalign");
    load(real.usableSize, "malloc_usable_size");
    if (!gReady.load(std::memory_order_acquire)) {
        gReal = real;
        gReady.store(true, std::memory_order_release);
    }
    tResolving = false;
    return true;
}

using memscope::agent::Origin;

// operator new announces itself here before calling malloc.
__attribute__((tls_model("initial-exec"))) thread_local Origin tOrigin = Origin::Malloc;

void announce(Origin origin) {
    if (tOrigin == Origin::Malloc) tOrigin = origin;  // new[] calls new; keep the outer one
}

Origin takeOrigin() {
    const Origin origin = tOrigin;
    tOrigin = Origin::Malloc;
    return origin;
}

// Block that operator delete has already reported; free must not repeat it.
__attribute__((tls_model("initial-exec"))) thread_local void* tReleased = nullptr;

void* track(void* pointer, std::size_t size, void* caller, std::size_t guard) {
    const Origin origin = takeOrigin();
    const int saved = errno;
    memscope::agent::onAllocate(pointer, size, caller, origin, guard);
    errno = saved;
    return pointer;
}

// Room for the guard, unless it would overflow.
std::size_t guardFor(std::size_t size) {
    const std::size_t guard = memscope::agent::guardBytes();
    return size <= SIZE_MAX - guard ? guard : 0;
}

void* reallocate(void* old, std::size_t size, void* caller) {
    if (!resolve()) return bootstrapAllocate(size);
    const std::size_t guard = size ? guardFor(size) : 0;
    if (isBootstrap(old)) {
        void* fresh = gReal.malloc(size + guard);
        const auto available = static_cast<std::size_t>(gBootstrap + sizeof gBootstrap - static_cast<char*>(old));
        if (fresh) ::memcpy(fresh, old, size < available ? size : available);
        return track(fresh, size, caller, guard);
    }
    const std::size_t oldSize = old ? gReal.usableSize(old) : 0;
    const bool tracked = memscope::agent::onRelease(old, caller, Origin::Malloc);
    void* fresh = gReal.realloc(old, size + guard);
    if (fresh) return track(fresh, size, caller, guard);
    if (tracked && size != 0) track(old, oldSize, caller, 0);  // failed: the old block is still alive
    return nullptr;
}

// The next definition after ours, normally libstdc++.
template <class Fn>
Fn next(Fn, const char* name) {
    Fn function = nullptr;
    load(function, name);
    return function;
}

}  // namespace

MEMSCOPE_EXPORT void* malloc(std::size_t size) {
    if (!resolve()) return bootstrapAllocate(size);
    const std::size_t guard = guardFor(size);
    return track(gReal.malloc(size + guard), size, MEMSCOPE_CALLER(), guard);
}

MEMSCOPE_EXPORT void free(void* pointer) {
    if (!pointer || isBootstrap(pointer) || !resolve()) return;
    if (pointer != tReleased) {
        const int saved = errno;
        memscope::agent::onRelease(pointer, MEMSCOPE_CALLER(), Origin::Malloc);
        errno = saved;
    }
    tReleased = nullptr;
    gReal.free(pointer);
}

MEMSCOPE_EXPORT void* calloc(std::size_t count, std::size_t size) {
    const bool overflow = size && count > SIZE_MAX / size;
    if (!resolve()) return overflow ? nullptr : bootstrapAllocate(count * size);
    const std::size_t guard = overflow ? 0 : guardFor(count * size);
    void* pointer = guard ? gReal.calloc(1, count * size + guard) : gReal.calloc(count, size);
    return track(pointer, count * size, MEMSCOPE_CALLER(), guard);
}

MEMSCOPE_EXPORT void* realloc(void* pointer, std::size_t size) {
    return reallocate(pointer, size, MEMSCOPE_CALLER());
}

MEMSCOPE_EXPORT void* reallocarray(void* pointer, std::size_t count, std::size_t size) {
    if (size && count > SIZE_MAX / size) {
        errno = ENOMEM;
        return nullptr;
    }
    return reallocate(pointer, count * size, MEMSCOPE_CALLER());
}

MEMSCOPE_EXPORT void* aligned_alloc(std::size_t alignment, std::size_t size) {
    if (!resolve()) return nullptr;
    // memalign accepts sizes that are not a multiple of the alignment.
    const std::size_t guard = gReal.memalign ? guardFor(size) : 0;
    void* pointer = guard ? gReal.memalign(alignment, size + guard) : gReal.alignedAlloc(alignment, size);
    return track(pointer, size, MEMSCOPE_CALLER(), guard);
}

MEMSCOPE_EXPORT void* memalign(std::size_t alignment, std::size_t size) {
    if (!resolve()) return nullptr;
    const std::size_t guard = guardFor(size);
    return track(gReal.memalign(alignment, size + guard), size, MEMSCOPE_CALLER(), guard);
}

MEMSCOPE_EXPORT int posix_memalign(void** out, std::size_t alignment, std::size_t size) {
    if (!resolve()) return ENOMEM;
    const std::size_t guard = guardFor(size);
    const int result = gReal.posixMemalign(out, alignment, size + guard);
    if (result == 0) track(*out, size, MEMSCOPE_CALLER(), guard);
    return result;
}

MEMSCOPE_EXPORT std::size_t malloc_usable_size(void* pointer) {
    if (!pointer || isBootstrap(pointer) || !resolve()) return 0;
    // The guard must not be handed out as usable space.
    const std::size_t size = memscope::agent::guardedSize(pointer);
    return size ? size : gReal.usableSize(pointer);
}

#ifdef __LP64__
// Defined by mangled name, so C programs do not pull in libstdc++.
// The fallback serves C++ plugins loaded into C programs.
#define MEMSCOPE_NEW(symbol, origin, parameters, arguments, fallback)    \
    MEMSCOPE_EXPORT void* symbol parameters {                            \
        static void*(*const real) parameters = next(real, #symbol);      \
        announce(origin);                                                \
        void* pointer = real ? real arguments : fallback;                \
        return finishNew(pointer, n, MEMSCOPE_CALLER());                 \
    }
#define MEMSCOPE_DELETE(symbol, origin, parameters, arguments)           \
    MEMSCOPE_EXPORT void symbol parameters {                             \
        static void (*const real) parameters = next(real, #symbol);      \
        if (!p) return;                                                  \
        beginDelete(p, MEMSCOPE_CALLER(), origin);                       \
        real ? real arguments : free(p);                                 \
        tReleased = nullptr;                                             \
    }

namespace {
void* orAbort(void* pointer) {
    if (!pointer) std::abort();  // cannot throw without libstdc++
    return pointer;
}
std::size_t atLeastOne(std::size_t size) { return size ? size : 1; }

// tcmalloc and jemalloc serve operator new without calling malloc.
void* finishNew(void* pointer, std::size_t size, void* caller) {
    return tOrigin == Origin::Malloc ? pointer : track(pointer, size, caller, 0);
}

void beginDelete(void* pointer, void* caller, Origin origin) {
    if (pointer == tReleased) return;  // delete[] calling delete
    const int saved = errno;
    memscope::agent::onRelease(pointer, caller, origin);
    errno = saved;
    tReleased = pointer;
}
}  // namespace

MEMSCOPE_NEW(_Znwm, Origin::New, (std::size_t n), (n), orAbort(malloc(atLeastOne(n))))
MEMSCOPE_NEW(_Znam, Origin::NewArray, (std::size_t n), (n), orAbort(malloc(atLeastOne(n))))
MEMSCOPE_NEW(_ZnwmRKSt9nothrow_t, Origin::New, (std::size_t n, const void* t), (n, t), malloc(atLeastOne(n)))
MEMSCOPE_NEW(_ZnamRKSt9nothrow_t, Origin::NewArray, (std::size_t n, const void* t), (n, t), malloc(atLeastOne(n)))
MEMSCOPE_NEW(_ZnwmSt11align_val_t, Origin::New, (std::size_t n, std::size_t a), (n, a), orAbort(memalign(a, atLeastOne(n))))
MEMSCOPE_NEW(_ZnamSt11align_val_t, Origin::NewArray, (std::size_t n, std::size_t a), (n, a), orAbort(memalign(a, atLeastOne(n))))
MEMSCOPE_NEW(_ZnwmSt11align_val_tRKSt9nothrow_t, Origin::New, (std::size_t n, std::size_t a, const void* t), (n, a, t), memalign(a, atLeastOne(n)))
MEMSCOPE_NEW(_ZnamSt11align_val_tRKSt9nothrow_t, Origin::NewArray, (std::size_t n, std::size_t a, const void* t),
             (n, a, t), memalign(a, atLeastOne(n)))
MEMSCOPE_DELETE(_ZdlPv, Origin::New, (void* p), (p))
MEMSCOPE_DELETE(_ZdaPv, Origin::NewArray, (void* p), (p))
MEMSCOPE_DELETE(_ZdlPvm, Origin::New, (void* p, std::size_t n), (p, n))
MEMSCOPE_DELETE(_ZdaPvm, Origin::NewArray, (void* p, std::size_t n), (p, n))
MEMSCOPE_DELETE(_ZdlPvRKSt9nothrow_t, Origin::New, (void* p, const void* t), (p, t))
MEMSCOPE_DELETE(_ZdaPvRKSt9nothrow_t, Origin::NewArray, (void* p, const void* t), (p, t))
MEMSCOPE_DELETE(_ZdlPvSt11align_val_t, Origin::New, (void* p, std::size_t a), (p, a))
MEMSCOPE_DELETE(_ZdaPvSt11align_val_t, Origin::NewArray, (void* p, std::size_t a), (p, a))
MEMSCOPE_DELETE(_ZdlPvmSt11align_val_t, Origin::New, (void* p, std::size_t n, std::size_t a), (p, n, a))
MEMSCOPE_DELETE(_ZdaPvmSt11align_val_t, Origin::NewArray, (void* p, std::size_t n, std::size_t a), (p, n, a))
#endif
