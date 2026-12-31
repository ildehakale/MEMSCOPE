// Windows: redirects malloc/free by patching module import tables.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h must come first
#include <psapi.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "platform.hpp"
#include "real_malloc.hpp"
#include "tracker.hpp"

namespace memscope::agent {
namespace {

using MallocFn = void*(__cdecl*)(std::size_t);
using FreeFn = void(__cdecl*)(void*);
using CallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using ReallocFn = void*(__cdecl*)(void*, std::size_t);

// Taken before patching; statically linked CRTs have no imports to patch.
MallocFn gMalloc = nullptr;
FreeFn gFree = nullptr;
CallocFn gCalloc = nullptr;
ReallocFn gRealloc = nullptr;

std::size_t guardFor(std::size_t size) {
    const std::size_t guard = guardBytes();
    return size <= SIZE_MAX - guard ? guard : 0;
}

void* __cdecl hookedMalloc(std::size_t size) {
    const std::size_t guard = guardFor(size);
    void* pointer = gMalloc(size + guard);
    onAllocate(pointer, size, MEMSCOPE_CALLER(), Origin::Malloc, guard);
    return pointer;
}

void* __cdecl hookedCalloc(std::size_t count, std::size_t size) {
    if (size && count > SIZE_MAX / size) return nullptr;
    const std::size_t guard = guardFor(count * size);
    void* pointer = gCalloc(1, count * size + guard);
    onAllocate(pointer, count * size, MEMSCOPE_CALLER(), Origin::Malloc, guard);
    return pointer;
}

void __cdecl hookedFree(void* pointer) {
    onRelease(pointer, MEMSCOPE_CALLER(), Origin::Malloc);
    gFree(pointer);
}

void* __cdecl hookedRealloc(void* old, std::size_t size) {
    const std::size_t guard = size ? guardFor(size) : 0;
    onRelease(old, MEMSCOPE_CALLER(), Origin::Malloc);
    void* fresh = gRealloc(old, size + guard);
    if (fresh) onAllocate(fresh, size, MEMSCOPE_CALLER(), Origin::Malloc, guard);
    return fresh;
}

struct Hook {
    const char* name;
    void* replacement;
    void** original;
};

void patchSlot(IMAGE_THUNK_DATA& slot, void* replacement) {
    DWORD previous = 0;
    if (!VirtualProtect(&slot, sizeof slot, PAGE_READWRITE, &previous)) return;
    slot.u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
    VirtualProtect(&slot, sizeof slot, previous, &previous);
}

template <class Fn>
void forEachImport(HMODULE module, Fn fn) {
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress) return;
    const auto* import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
    for (; import->Name; ++import) {
        if (!import->OriginalFirstThunk) continue;
        auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            fn(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name, *slots);
        }
    }
}

bool isSystemModule(HMODULE module) {
    char path[MAX_PATH] = {}, windows[MAX_PATH] = {};
    GetModuleFileNameA(module, path, MAX_PATH - 1);
    const UINT length = GetWindowsDirectoryA(windows, MAX_PATH);
    return length && _strnicmp(path, windows, length) == 0;
}

}  // namespace

void* realMalloc(std::size_t size) { return gMalloc ? gMalloc(size) : std::malloc(size); }
void realFree(void* pointer) { gFree ? gFree(pointer) : std::free(pointer); }

void installMallocHooks() {
    const Hook hooks[] = {
        {"malloc", reinterpret_cast<void*>(&hookedMalloc), reinterpret_cast<void**>(&gMalloc)},
        {"free", reinterpret_cast<void*>(&hookedFree), reinterpret_cast<void**>(&gFree)},
        {"calloc", reinterpret_cast<void*>(&hookedCalloc), reinterpret_cast<void**>(&gCalloc)},
        {"realloc", reinterpret_cast<void*>(&hookedRealloc), reinterpret_cast<void**>(&gRealloc)},
    };
    // Take the originals from our own module: same CRT as this code.
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&installMallocHooks), &self);
    if (!self) return;
    forEachImport(self, [&](const char* name, IMAGE_THUNK_DATA& slot) {
        for (const Hook& hook : hooks)
            if (std::strcmp(name, hook.name) == 0) *hook.original = reinterpret_cast<void*>(slot.u1.Function);
    });
    if (!gMalloc || !gFree || !gCalloc || !gRealloc) {
        gMalloc = nullptr;
        gFree = nullptr;
        return;
    }

    HMODULE modules[512];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &bytes)) return;
    const std::size_t count = bytes < sizeof modules ? bytes / sizeof(HMODULE) : 512;
    for (std::size_t i = 0; i < count; ++i) {
        if (isSystemModule(modules[i])) continue;
        forEachImport(modules[i], [&](const char* name, IMAGE_THUNK_DATA& slot) {
            for (const Hook& hook : hooks)
                if (std::strcmp(name, hook.name) == 0 && slot.u1.Function == reinterpret_cast<ULONG_PTR>(*hook.original))
                    patchSlot(slot, hook.replacement);
        });
    }
}

}  // namespace memscope::agent
