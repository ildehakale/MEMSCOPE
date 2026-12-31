#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h must come first
#include <dbghelp.h>
#include <psapi.h>

#include <cstdio>

#include "platform.hpp"

namespace memscope::agent {

void* allocatePages(std::size_t bytes) {
    return VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

void releasePages(void* pages, std::size_t) { VirtualFree(pages, 0, MEM_RELEASE); }

std::uint32_t captureStack(void* caller, void** frames, std::uint32_t capacity) {
    void* raw[kMaxFrames + 8];
    const std::uint32_t total = CaptureStackBackTrace(0, kMaxFrames + 8, raw, nullptr);
    std::uint32_t start = 0;
    while (start < total && raw[start] != caller) ++start;  // skip agent frames
    std::uint32_t count = 0;
    for (std::uint32_t i = start; i < total && count < capacity; ++i) frames[count++] = raw[i];
    if (count == 0) frames[count++] = caller;
    return count;
}

std::int64_t monotonicMs() { return static_cast<std::int64_t>(GetTickCount64()); }

std::uint64_t currentPid() { return GetCurrentProcessId(); }

void executableName(char* out, std::size_t size) {
    out[GetModuleFileNameA(nullptr, out, static_cast<DWORD>(size))] = '\0';
}

void installForkHandlers(void (*)(), void (*)()) {}

// Writable sections of loaded modules.
std::size_t globalRanges(MemoryRange* out, std::size_t capacity) {
    HMODULE modules[512];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &bytes)) return 0;
    const std::size_t total = bytes < sizeof modules ? bytes / sizeof(HMODULE) : 512;
    std::size_t count = 0;
    for (std::size_t m = 0; m < total; ++m) {
        const auto base = reinterpret_cast<std::uintptr_t>(modules[m]);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
        const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections && count < capacity; ++i, ++section) {
            const DWORD wanted = IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_READ;
            if ((section->Characteristics & wanted) != wanted || !section->Misc.VirtualSize) continue;
            const std::uintptr_t begin = base + section->VirtualAddress;
            out[count++] = {begin, begin + section->Misc.VirtualSize};
        }
    }
    return count;
}
bool isLoaderFrame(void*) { return false; }
std::uint64_t peakRss() { return 0; }  // memscope reads it itself

void describeFrame(void* pc, bool full, FrameInfo& out) {
    out = {};
    HMODULE module = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (GetModuleHandleExA(flags, static_cast<LPCSTR>(pc), &module)) {
        GetModuleFileNameA(module, out.module, sizeof out.module - 1);
        out.offset = reinterpret_cast<std::uintptr_t>(pc) - reinterpret_cast<std::uintptr_t>(module) - 1;
    }
    if (!full) return;

    const HANDLE process = GetCurrentProcess();
    static const BOOL ready = (SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES), SymInitialize(process, nullptr, TRUE));
    if (!ready) return;
    const auto address = static_cast<DWORD64>(reinterpret_cast<std::uintptr_t>(pc)) - 1;
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512] = {};
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 511;
    if (SymFromAddr(process, address, nullptr, symbol))
        std::snprintf(out.symbol, sizeof out.symbol, "%s", symbol->Name);
    IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof line;
    DWORD displacement = 0;
    if (SymGetLineFromAddr64(process, address, &displacement, &line))
        std::snprintf(out.location, sizeof out.location, "%s:%lu", line.FileName, line.LineNumber);
}

}  // namespace memscope::agent
