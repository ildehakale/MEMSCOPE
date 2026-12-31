#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace memscope {

struct StackFrame {
    std::string module;
    std::string offset;    // hex, without 0x
    std::string function;
    std::string location;  // file:line
};

struct AllocationSite {
    std::uint64_t liveBytes = 0;
    std::uint64_t liveCount = 0;
    std::uint64_t lostBytes = 0;
    std::uint64_t lostCount = 0;
    std::uint64_t totalBytes = 0;
    std::uint64_t totalCount = 0;
    std::uint64_t temporaryCount = 0;  // freed before any other allocation
    std::uint64_t peakBytes = 0;       // live share at the heap peak
    std::vector<StackFrame> frames;
};

// Wrong use of the heap, seen while the program ran.
struct HeapErrorReport {
    std::string kind;  // mismatch, double-free, overflow
    std::string allocatedBy;
    std::string releasedBy;
    std::uint64_t size = 0;
    std::uint64_t count = 0;
    std::vector<StackFrame> allocation;
    std::vector<StackFrame> release;
};

// Agent report of a single process.
struct AgentReport {
    std::string executable;
    std::uint64_t pid = 0;
    bool final = false;  // the process exited normally
    std::uint64_t peakRss = 0;
    std::uint64_t liveBytes = 0;
    std::uint64_t peakBytes = 0;
    std::uint64_t lostBytes = 0;
    std::uint64_t lostCount = 0;
    std::uint64_t allocations = 0;
    std::uint64_t frees = 0;
    std::uint64_t temporary = 0;
    std::uint64_t sampleInterval = 0;  // 0 = exact
    std::vector<HeapErrorReport> errors;
    std::vector<AllocationSite> sites;
};

std::vector<AgentReport> readAgentReports(const std::filesystem::path& directory);

// Turns addresses into file:line information.
class ISymbolizer {
public:
    virtual ~ISymbolizer() = default;
    virtual void resolve(std::vector<AgentReport>& reports) const = 0;
};
std::unique_ptr<ISymbolizer> makeSymbolizer();

// Source location merged by user code.
struct HeapOrigin {
    std::string function;
    std::string location;
    std::uint64_t liveBytes = 0;
    std::uint64_t liveCount = 0;
    std::uint64_t lostBytes = 0;
    std::uint64_t lostCount = 0;
    std::uint64_t totalBytes = 0;
    std::uint64_t totalCount = 0;
    std::uint64_t temporaryCount = 0;
    std::uint64_t peakBytes = 0;
};

std::vector<HeapOrigin> summarizeOrigins(const AgentReport& report);
// First frame that belongs to the user's code.
const StackFrame* userFrame(const std::vector<StackFrame>& frames);
std::string describe(const StackFrame* frame);
// free, delete or delete[]
std::string releaseName(const HeapErrorReport& error);
// Removes entries whose stack contains any of these texts.
void applyIgnores(std::vector<AgentReport>& reports, const std::vector<std::string>& ignores);

}  // namespace memscope
