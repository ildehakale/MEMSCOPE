#include "report_writer.hpp"

#include <fcntl.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

namespace memscope::agent {
namespace {

constexpr std::uint32_t kSitesPerMetric = 128;
constexpr std::uint32_t kNamedSites = 64;  // dladdr is slow, limit it

// Buffered writer that never uses malloc.
class FileWriter {
public:
    explicit FileWriter(const char* path)
#ifdef _WIN32
        : fd_(_open(path, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE)) {}
#else
        : fd_(::open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600)) {}
#endif
    ~FileWriter() {
        if (fd_ < 0) return;
        flush();
#ifdef _WIN32
        _close(fd_);
#else
        ::close(fd_);
#endif
    }
    FileWriter(const FileWriter&) = delete;
    FileWriter& operator=(const FileWriter&) = delete;
    bool isOpen() const { return fd_ >= 0; }

#if defined(__GNUC__) && !defined(_WIN32)
    __attribute__((format(printf, 2, 3)))
#endif
    void print(const char* format, ...) {
        if (sizeof buffer_ - used_ < kLineLimit) flush();
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(buffer_ + used_, kLineLimit, format, args);
        va_end(args);
        if (n > 0) used_ += std::min<std::size_t>(static_cast<std::size_t>(n), kLineLimit - 1);
    }

private:
    static constexpr std::size_t kLineLimit = 3072;

    void flush() {
        const char* at = buffer_;
        while (used_ > 0) {
#ifdef _WIN32
            const auto n = _write(fd_, at, static_cast<unsigned>(used_));
#else
            const auto n = ::write(fd_, at, used_);
#endif
            if (n <= 0) break;
            at += n;
            used_ -= static_cast<std::size_t>(n);
        }
        used_ = 0;
    }

    int fd_;
    std::size_t used_ = 0;
    char buffer_[8192];
};

using U64 = unsigned long long;

// Keeps the top sites of every metric, not just the live ones.
void selectSites(Site* sites, std::uint32_t count) {
    using Metric = std::uint64_t Site::*;
    // The last sort wins: losses first in the file.
    for (const Metric metric : {&Site::totalCount, &Site::temporaryCount, &Site::peakBytes, &Site::liveBytes,
                                &Site::lostBytes}) {
        std::sort(sites, sites + count, [metric](const Site& a, const Site& b) { return a.*metric > b.*metric; });
        for (std::uint32_t i = 0; i < std::min(count, kSitesPerMetric) && sites[i].*metric; ++i) sites[i].selected = true;
    }
}

void printFrames(FileWriter& out, void* const* frames, std::uint32_t depth, bool full) {
    FrameInfo frame;
    for (std::uint32_t i = 0; i < depth; ++i) {
        describeFrame(frames[i], full, frame);
        out.print("f %llx\t%s\t%s\t%s\n", U64(frame.offset), frame.module, frame.symbol, frame.location);
    }
}

const char* name(ErrorKind kind) {
    return kind == ErrorKind::MismatchedFree ? "mismatch" : kind == ErrorKind::DoubleFree ? "double-free" : "overflow";
}
const char* name(Origin origin) {
    return origin == Origin::New ? "new" : origin == Origin::NewArray ? "new[]" : "malloc";
}

}  // namespace

ReportWriter::ReportWriter(const char* directory) { std::snprintf(directory_, sizeof directory_, "%s", directory); }

void ReportWriter::write(const ReportData& data) const {
    char target[1100], temporary[1110];
    const auto pid = static_cast<U64>(currentPid());
    std::snprintf(target, sizeof target, "%s/%llu.msr", directory_, pid);
    std::snprintf(temporary, sizeof temporary, "%s.tmp", target);
    {
        FileWriter out(temporary);
        if (!out.isOpen()) return;
        char exe[1024];
        executableName(exe, sizeof exe);
        const Totals& t = data.totals;
        out.print("memscope-report 2\nexe %s\npid %llu\nfinal %d\nsample %llu\n", exe, pid, data.final ? 1 : 0,
                  U64(data.sampleInterval));
        out.print("rss %llu\nlive %llu\npeak %llu\nlost %llu %llu\nallocations %llu\nfrees %llu\ntemporary %llu\n",
                  U64(peakRss()), U64(t.liveBytes), U64(t.peakBytes), U64(t.lostBytes), U64(t.lostCount),
                  U64(t.allocations), U64(t.frees), U64(t.temporary));

        // Errors come first: they refer to sites by their original index.
        for (std::uint32_t i = 0; i < data.errorCount; ++i) {
            const HeapError& error = data.errors[i];
            out.print("error %s %s %s %llu %llu\n", name(error.kind), name(error.allocatedBy), name(error.releasedBy),
                      U64(error.size), U64(error.count));
            printFrames(out, data.sites[error.site].frames, data.sites[error.site].depth, true);
            out.print("released\n");
            printFrames(out, error.release.frames, error.release.depth, true);
        }

        selectSites(data.sites, data.siteCount);
        for (std::uint32_t i = 0; i < data.siteCount; ++i) {
            const Site& site = data.sites[i];
            if (!site.selected) continue;
            out.print("site %llu %llu %llu %llu %llu %llu %llu %llu\n", U64(site.liveBytes), U64(site.liveCount),
                      U64(site.lostBytes), U64(site.lostCount), U64(site.totalBytes), U64(site.totalCount),
                      U64(site.temporaryCount), U64(site.peakBytes));
            printFrames(out, site.frames, site.depth, data.final && (kResolvesSymbols || i < kNamedSites));
        }
        out.print("end\n");
    }
#ifdef _WIN32
    std::remove(target);
#endif
    std::rename(temporary, target);
}

}  // namespace memscope::agent
