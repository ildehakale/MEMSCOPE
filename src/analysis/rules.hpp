#pragma once
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "analysis/allocation.hpp"

namespace memscope {

enum class Severity { Info, Warning, High };

struct Finding {
    Severity severity = Severity::Info;
    std::string rule;
    std::string file;
    int line = 0;
    std::string message;
    std::string advice;
    std::string subject;  // variable or type, stable across languages
};

// Per-function context the rules look at.
struct FunctionContext {
    const SourceFile& file;
    const FunctionDef& function;
    const std::vector<Allocation>& allocations;
    const std::set<std::string>& freedNames;  // names freed anywhere in the project
    const TypeSizer& sizer;
};

// Implement this interface to add a rule.
class IRule {
public:
    virtual ~IRule() = default;
    virtual void check(const FunctionContext& context, std::vector<Finding>& out) const = 0;
};

std::vector<std::unique_ptr<IRule>> defaultRules();
// Names of variables freed in the body.
void collectFreedNames(const FunctionDef& function, std::set<std::string>& out);

}  // namespace memscope
