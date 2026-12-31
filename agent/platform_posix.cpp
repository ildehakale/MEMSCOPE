#include <dlfcn.h>
#include <pthread.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include <unwind.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/vm_prot.h>
#else
#include <link.h>
#endif

#include "platform.hpp"

namespace memscope::agent {
namespace {

struct Capture {
    void* caller;
    void** frames;
    std::uint32_t capacity;
    std::uint32_t count;
    bool started;
};

_Unwind_Reason_Code onFrame(_Unwind_Context* context, void* data) {
    auto& capture = *static_cast<Capture*>(data);
    void* pc = reinterpret_cast<void*>(_Unwind_GetIP(context));
    if (!pc) return _URC_END_OF_STACK;
    capture.started = capture.started || pc == capture.caller;  // skip agent frames
    if (!capture.started) return _URC_NO_REASON;
    capture.frames[capture.count++] = pc;
    return capture.count < capture.capacity ? _URC_NO_REASON : _URC_END_OF_STACK;
}

void copyText(char* out, std::size_t size, const char* text) { std::snprintf(out, size, "%s", text ? text : ""); }

}  // namespace

void* allocatePages(std::size_t bytes) {
    void* pages = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return pages == MAP_FAILED ? nullptr : pages;
}

void releasePages(void* pages, std::size_t bytes) { ::munmap(pages, bytes); }

std::uint32_t captureStack(void* caller, void** frames, std::uint32_t capacity) {
    Capture capture{caller, frames, capacity, 0, false};
    _Unwind_Backtrace(onFrame, &capture);
    if (capture.count == 0) {
        frames[0] = caller;
        capture.count = 1;
    }
    return capture.count;
}

std::uint64_t currentPid() { return static_cast<std::uint64_t>(::getpid()); }

std::int64_t monotonicMs() {
    timespec now{};
    ::clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<std::int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

void installMallocHooks() {}

void installForkHandlers(void (*before)(), void (*after)()) { ::pthread_atfork(before, after, after); }

#ifdef __APPLE__

void executableName(char* out, std::size_t size) {
    auto length = static_cast<std::uint32_t>(size);
    if (_NSGetExecutablePath(out, &length) != 0) out[0] = '\0';
}

void describeFrame(void* pc, bool, FrameInfo& out) {
    out = {};
    Dl_info info{};
    if (!::dladdr(pc, &info)) return;
    copyText(out.module, sizeof out.module, info.dli_fname);
    copyText(out.symbol, sizeof out.symbol, info.dli_sname);
    out.offset = reinterpret_cast<std::uintptr_t>(pc) - reinterpret_cast<std::uintptr_t>(info.dli_fbase) - 1;
}

// Writable segments outside system libraries.
std::size_t globalRanges(MemoryRange* out, std::size_t capacity) {
    std::size_t count = 0;
    for (std::uint32_t i = 0; i < _dyld_image_count(); ++i) {
        const char* name = _dyld_get_image_name(i);
        const auto* header = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(i));
        if (!name || !header || header->magic != MH_MAGIC_64) continue;
        if (std::strncmp(name, "/usr/lib/", 9) == 0 || std::strncmp(name, "/System/", 8) == 0) continue;
        const auto slide = static_cast<std::uintptr_t>(_dyld_get_image_vmaddr_slide(i));
        const auto* command = reinterpret_cast<const load_command*>(header + 1);
        for (std::uint32_t c = 0; c < header->ncmds && count < capacity; ++c) {
            if (command->cmd == LC_SEGMENT_64) {
                const auto* segment = reinterpret_cast<const segment_command_64*>(command);
                const int wanted = VM_PROT_READ | VM_PROT_WRITE;
                if ((segment->initprot & wanted) == wanted && segment->vmsize) {
                    const std::uintptr_t begin = slide + segment->vmaddr;
                    out[count++] = {begin, begin + segment->vmsize};
                }
            }
            command = reinterpret_cast<const load_command*>(reinterpret_cast<const char*>(command) + command->cmdsize);
        }
    }
    return count;
}
bool isLoaderFrame(void*) { return false; }

std::uint64_t peakRss() {
    rusage usage{};
    return ::getrusage(RUSAGE_SELF, &usage) == 0 ? static_cast<std::uint64_t>(usage.ru_maxrss) : 0;
}

#else

void executableName(char* out, std::size_t size) {
    const ssize_t length = ::readlink("/proc/self/exe", out, size - 1);
    out[length > 0 ? length : 0] = '\0';
}

namespace {

struct ModuleQuery {
    std::uintptr_t pc;
    FrameInfo* out;
};

int findModule(dl_phdr_info* info, std::size_t, void* data) {
    auto& query = *static_cast<ModuleQuery*>(data);
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        const auto& header = info->dlpi_phdr[i];
        const std::uintptr_t begin = info->dlpi_addr + header.p_vaddr;
        if (header.p_type != PT_LOAD || query.pc < begin || query.pc >= begin + header.p_memsz) continue;
        // One byte before the return address is the call line.
        query.out->offset = query.pc - info->dlpi_addr - 1;
        if (info->dlpi_name && info->dlpi_name[0])
            copyText(query.out->module, sizeof query.out->module, info->dlpi_name);
        else
            executableName(query.out->module, sizeof query.out->module);
        return 1;
    }
    return 0;
}

struct RangeQuery {
    MemoryRange* out;
    std::size_t capacity;
    std::size_t count;
    void add(std::uintptr_t begin, std::size_t size) {
        if (count < capacity && size) out[count++] = {begin, begin + size};
    }
};

int collectRanges(dl_phdr_info* info, std::size_t size, void* data) {
    auto& query = *static_cast<RangeQuery*>(data);
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        const auto& header = info->dlpi_phdr[i];
        if (header.p_type == PT_LOAD && (header.p_flags & PF_W))
            query.add(info->dlpi_addr + header.p_vaddr, header.p_memsz);
        const bool hasTls = size >= offsetof(dl_phdr_info, dlpi_tls_data) + sizeof info->dlpi_tls_data;
        if (header.p_type == PT_TLS && hasTls && info->dlpi_tls_data)
            query.add(reinterpret_cast<std::uintptr_t>(info->dlpi_tls_data), header.p_memsz);
    }
    return 0;
}

}  // namespace

void describeFrame(void* pc, bool full, FrameInfo& out) {
    out = {};
    ModuleQuery query{reinterpret_cast<std::uintptr_t>(pc), &out};
    ::dl_iterate_phdr(findModule, &query);
    Dl_info info{};
    if (full && ::dladdr(pc, &info)) copyText(out.symbol, sizeof out.symbol, info.dli_sname);
}

bool isLoaderFrame(void* pc) {
    FrameInfo frame;
    describeFrame(pc, false, frame);
    const char* slash = std::strrchr(frame.module, '/');
    const char* name = slash ? slash + 1 : frame.module;
    return std::strncmp(name, "ld-linux", 8) == 0 || std::strncmp(name, "ld64", 4) == 0;
}

std::uint64_t peakRss() {
    // getrusage includes pre-exec usage; VmHWM does not.
    const int fd = ::open("/proc/self/status", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    char text[4096];
    const ssize_t length = ::read(fd, text, sizeof text - 1);
    ::close(fd);
    text[length > 0 ? length : 0] = '\0';
    const char* line = std::strstr(text, "VmHWM:");
    return line ? std::strtoull(line + 6, nullptr, 10) * 1024 : 0;
}

std::size_t globalRanges(MemoryRange* out, std::size_t capacity) {
    RangeQuery query{out, capacity, 0};
    ::dl_iterate_phdr(collectRanges, &query);
    return query.count;
}

#endif

}  // namespace memscope::agent
