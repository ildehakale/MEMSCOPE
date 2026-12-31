#include "report/agent_report.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>

#include "core/messages.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

std::vector<std::string> splitTabs(const std::string& text) {
    std::vector<std::string> parts;
    std::size_t begin = 0;
    for (std::size_t tab; (tab = text.find('\t', begin)) != std::string::npos; begin = tab + 1)
        parts.push_back(text.substr(begin, tab - begin));
    parts.push_back(text.substr(begin));
    return parts;
}

std::optional<AgentReport> parseReport(const fs::path& path) {
    std::ifstream file(path);
    std::string line;
    if (!std::getline(file, line) || line != "memscope-report 2") return std::nullopt;
    AgentReport report;
    std::vector<StackFrame>* frames = nullptr;  // where the next frames go
    while (std::getline(file, line)) {
        std::istringstream in(line);
        std::string key;
        in >> key;
        if (key == "exe") report.executable = line.size() > 4 ? line.substr(4) : "";
        else if (key == "pid") in >> report.pid;
        else if (key == "final") in >> report.final;
        else if (key == "rss") in >> report.peakRss;
        else if (key == "live") in >> report.liveBytes;
        else if (key == "peak") in >> report.peakBytes;
        else if (key == "lost") in >> report.lostBytes >> report.lostCount;
        else if (key == "allocations") in >> report.allocations;
        else if (key == "frees") in >> report.frees;
        else if (key == "temporary") in >> report.temporary;
        else if (key == "sample") in >> report.sampleInterval;
        else if (key == "error") {
            HeapErrorReport error;
            in >> error.kind >> error.allocatedBy >> error.releasedBy >> error.size >> error.count;
            report.errors.push_back(std::move(error));
            frames = &report.errors.back().allocation;
        } else if (key == "released" && !report.errors.empty()) {
            frames = &report.errors.back().release;
        }
        else if (key == "site") {
            AllocationSite site;
            in >> site.liveBytes >> site.liveCount >> site.lostBytes >> site.lostCount >> site.totalBytes >>
                site.totalCount >> site.temporaryCount >> site.peakBytes;
            report.sites.push_back(std::move(site));
            frames = &report.sites.back().frames;
        } else if (key == "f" && frames) {
            const auto parts = splitTabs(line.substr(2));
            if (parts.size() == 4) frames->push_back({parts[1], parts[0], parts[2], parts[3]});
        }
    }
    return report;
}

bool startsWith(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

// Resolved lines: address -> nested (inline) frames.
using Resolved = std::map<std::string, std::vector<StackFrame>>;

// Batch lookup per module; subclasses handle each tool.
class ToolSymbolizer : public ISymbolizer {
public:
    void resolve(std::vector<AgentReport>& reports) const override {
        std::map<std::string, std::vector<std::string>> addresses;
        forEachStack(reports, [&](std::vector<StackFrame>& frames) {
            for (const auto& frame : frames) addresses[frame.module].push_back(frame.offset);
        });

        std::map<std::string, Resolved> modules;
        for (auto& [module, offsets] : addresses) {
            std::error_code ec;
            if (!fs::exists(module, ec)) continue;
            std::sort(offsets.begin(), offsets.end());
            offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
            constexpr std::size_t kBatch = 500;
            for (std::size_t i = 0; i < offsets.size(); i += kBatch) {
                const auto first = offsets.begin() + static_cast<std::ptrdiff_t>(i);
                const auto last = offsets.begin() + static_cast<std::ptrdiff_t>(std::min(i + kBatch, offsets.size()));
                query(module, {first, last}, modules[module]);
            }
        }
        forEachStack(reports, [&](std::vector<StackFrame>& frames) { frames = expand(frames, modules); });
    }

protected:
    template <class Fn>
    static void forEachStack(std::vector<AgentReport>& reports, Fn fn) {
        for (auto& report : reports) {
            for (auto& site : report.sites) fn(site.frames);
            for (auto& error : report.errors) {
                fn(error.allocation);
                fn(error.release);
            }
        }
    }
    virtual void query(const std::string& module, const std::vector<std::string>& offsets, Resolved& out) const = 0;

private:
    static std::vector<StackFrame> expand(const std::vector<StackFrame>& frames,
                                          const std::map<std::string, Resolved>& modules) {
        std::vector<StackFrame> out;
        for (const auto& frame : frames) {
            const auto module = modules.find(frame.module);
            const auto hit = module == modules.end() ? Resolved::const_iterator{} : module->second.find(frame.offset);
            if (module == modules.end() || hit == module->second.end()) {
                out.push_back(frame);
                continue;
            }
            for (StackFrame inlined : hit->second) {
                inlined.module = frame.module;
                inlined.offset = frame.offset;
                if (inlined.function.empty()) inlined.function = frame.function;
                out.push_back(std::move(inlined));
            }
        }
        return out;
    }
};

class Addr2LineSymbolizer final : public ToolSymbolizer {
protected:
    void query(const std::string& module, const std::vector<std::string>& offsets, Resolved& out) const override {
        std::vector<std::string> command = {"addr2line", "-a", "-f", "-C", "-i", "-e", module};
        for (const auto& offset : offsets) command.push_back("0x" + offset);
        std::vector<StackFrame>* current = nullptr;
        std::size_t index = 0;
        std::string function;
        bool expectFunction = true;
        for (const std::string& line : captureLines(command)) {
            if (startsWith(line, "0x") && expectFunction && index < offsets.size()) {
                current = &out[offsets[index++]];
            } else if (expectFunction) {
                function = line == "??" ? "" : line;
                expectFunction = false;
            } else {
                std::string location = line.substr(0, line.find(" (discriminator"));
                if (startsWith(location, "??")) location.clear();
                if (current) current->push_back({"", "", function, location});
                expectFunction = true;
            }
        }
    }
};

class AtosSymbolizer final : public ToolSymbolizer {
protected:
    void query(const std::string& module, const std::vector<std::string>& offsets, Resolved& out) const override {
        // Assume load address 0x100000000 and add the offsets.
        std::vector<std::string> command = {"atos", "-fullPath", "-o", module, "-l", "0x100000000"};
        for (const auto& offset : offsets) {
            std::ostringstream address;
            address << "0x" << std::hex << (0x100000000ULL + std::stoull(offset, nullptr, 16));
            command.push_back(address.str());
        }
        const auto lines = captureLines(command);
        for (std::size_t i = 0; i < lines.size() && i < offsets.size(); ++i) {
            // "f() (in app) (main.cpp:12)"
            const auto in = lines[i].find(" (in ");
            if (in == std::string::npos) continue;
            const auto open = lines[i].rfind(" (");
            std::string location;
            if (open != in && lines[i].back() == ')') location = lines[i].substr(open + 2, lines[i].size() - open - 3);
            out[offsets[i]].push_back({"", "", lines[i].substr(0, in), location});
        }
    }
};

class NullSymbolizer final : public ISymbolizer {
public:
    void resolve(std::vector<AgentReport>&) const override {}
};

bool isRuntimeFrame(const StackFrame& frame) {
    static const char* const kModules[] = {"libstdc++", "libc++", "libc.so", "libgcc", "ld-linux", "ld-musl",
                                           "libmemscope_agent", "ucrtbase", "vcruntime", "msvcp", "ntdll",
                                           "KERNEL32", "kernel32", "libsystem", "/usr/lib/dyld"};
    static const char* const kPaths[] = {"/include/c++/", "/include/bits/", "\\include\\", "/c++/v1/",
                                         "\\vctools\\", "crt\\src"};
    static const char* const kFunctions[] = {"std::", "__gnu_cxx::", "operator new", "void* std::", "_start",
                                             "__libc_start"};
    const std::string module = frame.module.substr(frame.module.find_last_of("/\\") + 1);
    for (const char* name : kModules)
        if (module.find(name) != std::string::npos) return true;
    for (const char* path : kPaths)
        if (frame.location.find(path) != std::string::npos) return true;
    for (const char* name : kFunctions)
        if (startsWith(frame.function, name)) return true;
    return false;
}

}  // namespace

const StackFrame* userFrame(const std::vector<StackFrame>& frames) {
    for (const auto& frame : frames)
        if (!isRuntimeFrame(frame)) return &frame;
    return frames.empty() ? nullptr : &frames.front();
}

std::string releaseName(const HeapErrorReport& error) {
    return error.releasedBy == "malloc" ? "free" : error.releasedBy == "new" ? "delete" : "delete[]";
}

std::string describe(const StackFrame* frame) {
    if (!frame) return "??";
    const std::string function = frame->function.empty() ? "??" : frame->function;
    const std::string location =
        frame->location.empty() ? fs::path(frame->module).filename().string() + "+0x" + frame->offset : frame->location;
    return function + "  " + location;
}

std::vector<AgentReport> readAgentReports(const fs::path& directory) {
    std::vector<AgentReport> reports;
    std::error_code ec;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".msr")
            if (auto report = parseReport(it->path())) reports.push_back(std::move(*report));
    std::sort(reports.begin(), reports.end(), [](const auto& a, const auto& b) { return a.pid < b.pid; });
    return reports;
}

std::unique_ptr<ISymbolizer> makeSymbolizer() {
#if defined(_WIN32)
    return std::make_unique<NullSymbolizer>();
#elif defined(__APPLE__)
    return std::make_unique<AtosSymbolizer>();
#else
    return std::make_unique<Addr2LineSymbolizer>();
#endif
}

std::vector<HeapOrigin> summarizeOrigins(const AgentReport& report) {
    std::map<std::string, HeapOrigin> grouped;
    for (const auto& site : report.sites) {
        const StackFrame* frame = userFrame(site.frames);
        HeapOrigin origin;
        origin.function = frame && !frame->function.empty() ? frame->function : "??";
        if (frame) {
            origin.location = frame->location;
            if (origin.location.empty())
                origin.location = fs::path(frame->module).filename().string() + "+0x" + frame->offset;
        }
        HeapOrigin& total = grouped.try_emplace(origin.function + '\n' + origin.location, origin).first->second;
        total.liveBytes += site.liveBytes;
        total.liveCount += site.liveCount;
        total.lostBytes += site.lostBytes;
        total.lostCount += site.lostCount;
        total.totalBytes += site.totalBytes;
        total.totalCount += site.totalCount;
        total.temporaryCount += site.temporaryCount;
        total.peakBytes += site.peakBytes;
    }
    std::vector<HeapOrigin> out;
    for (auto& [key, origin] : grouped) out.push_back(std::move(origin));
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.lostBytes != b.lostBytes ? a.lostBytes > b.lostBytes : a.liveBytes > b.liveBytes;
    });
    return out;
}

void applyIgnores(std::vector<AgentReport>& reports, const std::vector<std::string>& ignores) {
    auto matches = [&](const std::vector<StackFrame>& frames) {
        for (const auto& text : ignores)
            for (const auto& frame : frames)
                if (frame.module.find(text) != std::string::npos || frame.function.find(text) != std::string::npos ||
                    frame.location.find(text) != std::string::npos)
                    return true;
        return false;
    };
    auto ignored = [&](const AllocationSite& site) { return matches(site.frames); };
    auto ignoredError = [&](const HeapErrorReport& e) { return matches(e.allocation) || matches(e.release); };
    for (auto& report : reports) {
        for (const auto& site : report.sites) {
            if (!ignored(site)) continue;
            report.lostBytes -= std::min(report.lostBytes, site.lostBytes);
            report.lostCount -= std::min(report.lostCount, site.lostCount);
        }
        report.sites.erase(std::remove_if(report.sites.begin(), report.sites.end(), ignored), report.sites.end());
        report.errors.erase(std::remove_if(report.errors.begin(), report.errors.end(), ignoredError), report.errors.end());
    }
}

}  // namespace memscope
