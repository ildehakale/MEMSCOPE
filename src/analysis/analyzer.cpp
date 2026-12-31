#include "analysis/analyzer.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "analysis/parser.hpp"
#include "core/messages.hpp"

namespace memscope {

StaticAnalyzer::StaticAnalyzer(std::vector<std::unique_ptr<IRule>> rules, int componentDepth)
    : rules_(std::move(rules)), depth_(std::max(componentDepth, 1)) {}

std::string StaticAnalyzer::componentOf(const std::string& path, bool singleDirectory) const {
    if (singleDirectory) return path;  // single folder: each file is a component
    std::size_t end = std::string::npos, from = 0;
    for (int level = 0; level < depth_; ++level) {
        const std::size_t slash = path.find('/', from);
        if (slash == std::string::npos) break;
        end = slash;
        from = slash + 1;
    }
    return end == std::string::npos ? "(root)" : path.substr(0, end);
}

// The marker works on its own line or on the line above.
bool StaticAnalyzer::suppressed(const SourceFile& file, const Finding& finding) const {
    if (file.ignoreFile || disabled_.count(finding.rule)) return true;
    for (const int line : {finding.line, finding.line - 1}) {
        const auto marker = file.ignores.find(line);
        if (marker != file.ignores.end() && (marker->second.empty() || marker->second == finding.rule)) return true;
    }
    return false;
}

ScanReport StaticAnalyzer::analyze(const std::string& root, const std::vector<SourceText>& sources) const {
    Project project;
    project.root = root;
    const SourceParser parser;
    std::set<std::string> directories;
    for (const auto& source : sources) {
        project.files.push_back(parser.parse(source.path, source.content));
        const auto slash = source.path.rfind('/');
        directories.insert(slash == std::string::npos ? "" : source.path.substr(0, slash));
    }

    std::set<std::string> freed;
    for (const auto& file : project.files)
        for (const auto& function : file.functions) collectFreedNames(function, freed);

    const TypeSizer sizer(project, layouts_);
    const AllocationFinder finder(sizer);
    std::map<std::string, ComponentUsage> components;
    ScanReport report;
    report.root = root;
    report.exactSizes = !layouts_.empty();

    for (const auto& file : project.files) {
        ComponentUsage& usage = components[componentOf(file.path, directories.size() <= 1)];
        ++usage.files;
        usage.lines += file.lineCount;
        usage.functions += static_cast<int>(file.functions.size());

        for (const auto& type : file.types) {
            if (type.alias) continue;
            ++usage.types;
            const auto layout = sizer.layout(type);
            if (layout)
                report.types.push_back({type.name, type.file, type.line, layout->size, layout->packedSize});
            else if (!type.isTemplate)
                ++usage.unresolved;
        }

        auto addStatic = [&](const VariableDecl& variable) {
            const auto size = sizer.sizeOf(variable);
            if (size) usage.staticBytes += *size;
            else ++usage.unresolved;
        };
        for (const auto& global : file.globals) addStatic(global);

        for (const auto& function : file.functions) {
            std::uint64_t frame = 0;
            for (const auto& local : function.locals) {
                if (local.isStatic) addStatic(local);
                else frame += sizer.sizeOf(local).value_or(0);
            }
            usage.stackBytes = std::max(usage.stackBytes, frame);

            const auto allocations = finder.find(function);
            for (const auto& allocation : allocations) {
                if (allocation.bytes) usage.heapBytes += *allocation.bytes;
                else ++usage.unresolved;
            }
            const std::size_t before = report.findings.size();
            const FunctionContext context{file, function, allocations, freed, sizer};
            for (const auto& rule : rules_) rule->check(context, report.findings);
            const auto first = report.findings.begin() + static_cast<std::ptrdiff_t>(before);
            const auto last = std::remove_if(first, report.findings.end(),
                                             [&](const Finding& f) { return suppressed(file, f); });
            report.suppressed += static_cast<int>(report.findings.end() - last);
            report.findings.erase(last, report.findings.end());
            usage.findings += static_cast<int>(report.findings.size() - before);
        }
    }

    for (auto& [name, usage] : components) {
        usage.name = name;
        ComponentUsage& total = report.total;
        total.files += usage.files;
        total.lines += usage.lines;
        total.types += usage.types;
        total.functions += usage.functions;
        total.findings += usage.findings;
        total.unresolved += usage.unresolved;
        total.staticBytes += usage.staticBytes;
        total.heapBytes += usage.heapBytes;
        total.stackBytes = std::max(total.stackBytes, usage.stackBytes);
        report.components.push_back(usage);
    }
    report.total.name = "TOTAL";
    std::stable_sort(report.components.begin(), report.components.end(),
                     [](const auto& a, const auto& b) { return a.total() > b.total(); });
    std::stable_sort(report.types.begin(), report.types.end(),
                     [](const auto& a, const auto& b) { return a.size > b.size; });
    std::stable_sort(report.findings.begin(), report.findings.end(),
                     [](const auto& a, const auto& b) { return a.severity > b.severity; });
    return report;
}

}  // namespace memscope
