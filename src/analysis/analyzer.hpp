#pragma once
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "analysis/rules.hpp"
#include "analysis/source_reader.hpp"

namespace memscope {

struct ComponentUsage {
    std::string name;
    int files = 0;
    int lines = 0;
    int types = 0;
    int functions = 0;
    int findings = 0;
    int unresolved = 0;           // items whose size is unknown
    std::uint64_t staticBytes = 0;
    std::uint64_t stackBytes = 0; // largest single function
    std::uint64_t heapBytes = 0;  // if every allocation runs once

    std::uint64_t total() const { return staticBytes + stackBytes + heapBytes; }
};

struct TypeUsage {
    std::string name;
    std::string file;
    int line = 0;
    std::uint64_t size = 0;
    std::uint64_t packedSize = 0;
    std::uint64_t waste() const { return size > packedSize ? size - packedSize : 0; }
};

struct ScanReport {
    std::string root;
    std::vector<ComponentUsage> components;  // largest first
    std::vector<TypeUsage> types;
    std::vector<Finding> findings;           // by severity
    ComponentUsage total;
    int suppressed = 0;  // hidden by comments or config
    bool exactSizes = false;
};

class StaticAnalyzer {
public:
    explicit StaticAnalyzer(std::vector<std::unique_ptr<IRule>> rules, int componentDepth = 2);
    void disableRules(std::set<std::string> rules) { disabled_ = std::move(rules); }
    // Exact layouts, e.g. from libclang, replace the estimates.
    void useLayouts(TypeLayouts layouts) { layouts_ = std::move(layouts); }
    ScanReport analyze(const std::string& root, const std::vector<SourceText>& sources) const;

private:
    std::string componentOf(const std::string& path, bool singleDirectory) const;
    bool suppressed(const SourceFile& file, const Finding& finding) const;

    std::vector<std::unique_ptr<IRule>> rules_;
    std::set<std::string> disabled_;
    TypeLayouts layouts_;
    int depth_;
};

}  // namespace memscope
