#pragma once
#include "allocation_table.hpp"

namespace memscope::agent {

enum class ErrorKind : std::uint8_t { MismatchedFree, DoubleFree, Overflow };

struct HeapError {
    ErrorKind kind;
    Origin allocatedBy;
    Origin releasedBy;
    std::uint32_t site;  // where the block was allocated
    std::uint64_t size;
    std::uint64_t count;
    Stack release;       // depth 0: found at exit
};

struct ReportData {
    Totals totals;
    Site* sites;
    std::uint32_t siteCount;
    const HeapError* errors;
    std::uint32_t errorCount;
    std::uint64_t sampleInterval;  // 0 = every allocation
    bool final;
};

// Writes the report to a temp file, then moves it into place.
class ReportWriter {
public:
    explicit ReportWriter(const char* directory);
    void write(const ReportData& data) const;

private:
    char directory_[1024];
};

}  // namespace memscope::agent
