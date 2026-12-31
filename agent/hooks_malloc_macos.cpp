// macOS (opt-in): dyld interposing for malloc/free.
#include <malloc/malloc.h>
#include <stdlib.h>

#include <cstdint>

#include "real_malloc.hpp"
#include "tracker.hpp"

// dyld never redirects calls made from this library itself.
namespace memscope::agent {

void* realMalloc(std::size_t size) { return ::malloc(size); }
void realFree(void* pointer) { ::free(pointer); }

}  // namespace memscope::agent

#ifdef MEMSCOPE_MACOS_MALLOC
namespace {

using namespace memscope::agent;

void* hookedMalloc(std::size_t size) {
    void* pointer = ::malloc(size);
    onAllocate(pointer, size, MEMSCOPE_CALLER(), Origin::Malloc, 0);
    return pointer;
}

void* hookedCalloc(std::size_t count, std::size_t size) {
    void* pointer = ::calloc(count, size);
    onAllocate(pointer, count * size, MEMSCOPE_CALLER(), Origin::Malloc, 0);
    return pointer;
}

void* hookedRealloc(void* old, std::size_t size) {
    onRelease(old, MEMSCOPE_CALLER(), Origin::Malloc);
    void* fresh = ::realloc(old, size);
    onAllocate(fresh, size, MEMSCOPE_CALLER(), Origin::Malloc, 0);
    return fresh;
}

void hookedFree(void* pointer) {
    onRelease(pointer, MEMSCOPE_CALLER(), Origin::Malloc);
    ::free(pointer);
}

struct Interpose {
    const void* replacement;
    const void* original;
};
__attribute__((used, section("__DATA,__interpose"))) const Interpose kInterpose[] = {
    {reinterpret_cast<const void*>(&hookedMalloc), reinterpret_cast<const void*>(&::malloc)},
    {reinterpret_cast<const void*>(&hookedCalloc), reinterpret_cast<const void*>(&::calloc)},
    {reinterpret_cast<const void*>(&hookedRealloc), reinterpret_cast<const void*>(&::realloc)},
    {reinterpret_cast<const void*>(&hookedFree), reinterpret_cast<const void*>(&::free)},
};

}  // namespace
#endif
