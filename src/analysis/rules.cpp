#include "analysis/rules.hpp"

#include <algorithm>
#include <map>
#include <optional>

#include "analysis/parser.hpp"
#include "core/messages.hpp"
#include "core/units.hpp"

namespace memscope {
namespace {

enum class FreeKind { Delete, DeleteArray, Free };

struct FreeSite {
    std::string name;
    FreeKind kind;
    std::size_t token;
    bool element;  // delete p[i]
};

std::vector<FreeSite> findFrees(const Tokens& t) {
    std::vector<FreeSite> out;
    for (std::size_t i = 0; i < t.size(); ++i) {
        std::size_t p = i + 1;
        FreeKind kind = FreeKind::Delete;
        if (t[i].is("free") && p < t.size() && t[p].is("(")) {
            kind = FreeKind::Free;
            ++p;
        } else if (t[i].is("delete")) {
            if (p + 1 < t.size() && t[p].is("[")) {
                kind = FreeKind::DeleteArray;
                p += 2;
            }
        } else {
            continue;
        }
        std::string name;
        for (; p < t.size() && !t[p].is(";") && !t[p].is(")") && !t[p].is("[") && !t[p].is(","); ++p)
            if (t[p].isIdentifier()) name = t[p].text;
        if (!name.empty()) out.push_back({name, kind, i, p < t.size() && t[p].is("[")});
    }
    return out;
}

// Life of a local pointer after the allocation.
struct PointerUsage {
    bool escapes = false;
    std::optional<FreeSite> firstFree;
    std::optional<int> earlyExitLine;
};

bool isBorrowingCall(const std::string& name) {
    static const std::set<std::string> kNames = {
        "if",     "while",  "for",     "switch",  "assert", "memset",  "memcpy", "memmove", "memcmp", "strlen",
        "strcpy", "strncpy", "strcat", "strcmp",  "printf", "fprintf", "sprintf", "snprintf", "puts", "sizeof",
        "fread",  "fwrite", "fgets",  "fputs",  "fscanf", "fseek", "ftell", "feof", "ferror", "readdir",
        "fgetc",  "getc",   "fputc",  "putc",   "fprintf", "fflush", "rewind", "fileno", "getline", "dlsym", "setvbuf",   "read",    "write",  "fill",    "fill_n", "copy",    "sort",   "free"};
    return kNames.count(name) != 0;
}

// Name of the call enclosing position `at`.
std::string enclosingCall(const Tokens& t, std::size_t at) {
    int depth = 0;
    for (std::size_t i = at; i-- > 0;) {
        if (t[i].is(")") || t[i].is("]") || t[i].is("}")) ++depth;
        else if (t[i].is("(") || t[i].is("[") || t[i].is("{")) {
            if (depth-- == 0) return i > 0 ? t[i - 1].text : "";
        } else if (t[i].is(";")) {
            break;
        }
    }
    return "";
}

bool transfersOwnership(const Tokens& t, std::size_t at, bool inReturn) {
    const Token previous = at > 0 ? t[at - 1] : Token{};
    const Token next = at + 1 < t.size() ? t[at + 1] : Token{};
    if (next.is("->") || next.is(".") || next.is("[") || previous.is("*")) return false;
    if (next.is("==") || next.is("!=") || previous.is("==") || previous.is("!=") || previous.is("!")) return false;
    if (previous.is("&")) return true;  // address handed out
    if (inReturn) return true;
    if (previous.is("=") && !next.is("=")) return true;
    if (previous.is(")") && next.is(";")) return true;     // x = (T*)p
    if (previous.is("[") && next.is("]")) return true;  // lambda capture
    const bool argument = (previous.is("(") || previous.is(",") || previous.is("{") || previous.is(")")) &&
                          (next.is(")") || next.is(",") || next.is("}"));
    return argument && !isBorrowingCall(enclosingCall(t, at));
}

PointerUsage traceUsage(const Tokens& t, const Allocation& allocation, const std::vector<FreeSite>& frees) {
    PointerUsage usage;
    for (const FreeSite& site : frees)
        if (site.name == allocation.target && site.token > allocation.token && !site.element) {
            usage.firstFree = site;
            break;
        }

    bool inReturn = false;
    std::size_t lastMention = allocation.token;
    for (std::size_t i = allocation.token; i < t.size(); ++i) {
        if (t[i].is("return") || t[i].is("co_return")) inReturn = true;
        if (t[i].is(";")) inReturn = false;
        const bool exits = t[i].is("return") || t[i].is("throw");
        // "if (!p) return" is just a null check.
        if (exits && usage.firstFree && i < usage.firstFree->token && !usage.earlyExitLine && i - lastMention > 8)
            usage.earlyExitLine = t[i].line;
        if (!t[i].isIdentifier() || t[i].text != allocation.target) continue;
        if (i > 0 && (t[i - 1].is(".") || t[i - 1].is("->") || t[i - 1].is("::"))) continue;
        lastMention = i;
        usage.escapes |= transfersOwnership(t, i, inReturn);
    }
    return usage;
}

const VariableDecl* findLocal(const FunctionDef& function, const Allocation& allocation) {
    if (allocation.target.empty() || allocation.targetIsMember) return nullptr;
    for (const auto& local : function.locals)
        if (local.name == allocation.target) return &local;
    return nullptr;
}

std::string describe(const Allocation& a) {
    switch (a.kind) {
        case AllocationKind::New: return "new " + a.typeName;
        case AllocationKind::NewArray: return "new " + a.typeName + "[]";
        default: return a.typeName + "()";
    }
}

Finding finding(const FunctionContext& c, Severity severity, const char* rule, int line, std::string subject,
                std::string message, std::string advice) {
    return {severity, rule, c.file.path, line, std::move(message), std::move(advice), std::move(subject)};
}

// Allocation whose result is never stored.
class DiscardedAllocationRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        for (const auto& a : c.allocations) {
            if (!a.isRaw() || !a.discarded) continue;
            out.push_back(finding(c, a.hasThisArgument ? Severity::Info : Severity::High, "discarded-allocation",
                                  a.line, a.typeName, t("result of {} is never stored", {describe(a)}), t("use std::make_unique")));
        }
    }
};

// Local pointer: never freed, or skipped on some exits.
class LocalLeakRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        const auto frees = findFrees(c.function.body);
        for (const auto& a : c.allocations) {
            const VariableDecl* local = a.isRaw() ? findLocal(c.function, a) : nullptr;
            if (!local || local->isStatic || (local->type.pointers == 0 && local->type.name != "auto")) continue;
            const PointerUsage usage = traceUsage(c.function.body, a, frees);
            if (usage.escapes) continue;
            if (!usage.firstFree) {
                out.push_back(finding(c, a.hasThisArgument ? Severity::Warning : Severity::High, "local-leak", a.line,
                                      a.target, t("'{}' ({}) is never freed", {a.target, describe(a)}),
                                      t("use std::unique_ptr / std::vector")));
            } else if (usage.earlyExitLine) {
                out.push_back(finding(c, Severity::Warning, "early-exit-leak", *usage.earlyExitLine, a.target,
                                      t("can exit without freeing '{}' (allocated on line {})",
                                        {a.target, std::to_string(a.line)}),
                                      t("own it with RAII")));
            }
        }
    }
};

// Mixed-up new[]/delete or malloc/delete.
class MismatchedFreeRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        const auto frees = findFrees(c.function.body);
        for (const auto& a : c.allocations) {
            if (!findLocal(c.function, a) || !a.isRaw()) continue;
            for (const auto& site : frees) {
                if (site.name != a.target || site.element || site.token < a.token || site.kind == expected(a.kind)) continue;
                out.push_back(finding(c, Severity::High, "mismatched-free", c.function.body[site.token].line,
                                      a.target,
                                      t("'{}' was allocated with {} but freed with {}",
                                        {a.target, describe(a), label(site.kind)}),
                                      t("use {}", {label(expected(a.kind))})));
                break;
            }
        }
    }

private:
    static FreeKind expected(AllocationKind kind) {
        if (kind == AllocationKind::New) return FreeKind::Delete;
        return kind == AllocationKind::NewArray ? FreeKind::DeleteArray : FreeKind::Free;
    }
    static const char* label(FreeKind kind) {
        return kind == FreeKind::Delete ? "delete" : kind == FreeKind::DeleteArray ? "delete[]" : "free()";
    }
};

// Memory assigned to a member but never freed in the project.
class MemberLeakRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        for (const auto& a : c.allocations) {
            if (!a.isRaw() || a.target.empty() || a.hasThisArgument || findLocal(c.function, a)) continue;
            if (c.freedNames.count(a.target)) continue;
            out.push_back(finding(c, Severity::Warning, "member-leak", a.line, a.target,
                                  t("'{}' ({}) is not freed anywhere in the project", {a.target, describe(a)}),
                                  t("make it a std::unique_ptr")));
        }
    }
};

// p = realloc(p, n): the old block is lost on failure.
class ReallocOverwriteRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        const Tokens& body = c.function.body;
        for (const auto& a : c.allocations) {
            if (a.kind != AllocationKind::Realloc || a.target.empty() || a.token + 2 >= body.size()) continue;
            if (body[a.token + 2].text == a.target)
                out.push_back(finding(c, Severity::Warning, "realloc-overwrite", a.line, a.target,
                                      t("'{}' is lost if realloc fails", {a.target}),
                                      t("assign to a temporary first")));
        }
    }
};

// fopen & co. without a matching close.
class ResourceLeakRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        static const std::map<std::string, std::string> kPairs = {
            {"fopen", "fclose"}, {"popen", "pclose"}, {"opendir", "closedir"}, {"fdopen", "fclose"},
            {"tmpfile", "fclose"}, {"dlopen", "dlclose"}, {"mmap", "munmap"}};
        const Tokens& t_ = c.function.body;
        for (std::size_t i = 2; i + 1 < t_.size(); ++i) {
            const auto pair = kPairs.find(t_[i].text);
            if (pair == kPairs.end() || !t_[i].isIdentifier() || !t_[i + 1].is("(")) continue;
            const std::size_t at = t_[i - 1].is("::") ? i - 1 : i;
            if (at < 2 || !t_[at - 1].is("=")) continue;
            Allocation handle;
            handle.target = t_[at - 2].text;
            handle.targetIsMember = at >= 3 && (t_[at - 3].is(".") || t_[at - 3].is("->"));
            handle.token = i;
            const VariableDecl* local = findLocal(c.function, handle);
            if (!local || local->isStatic || (local->type.pointers == 0 && local->type.name != "auto")) continue;
            if (closes(t_, i, pair->second, handle.target) || traceUsage(t_, handle, {}).escapes) continue;
            out.push_back(finding(c, Severity::High, "resource-leak", t_[i].line, handle.target,
                                  t("'{}' from {}() is never closed", {handle.target, pair->first}),
                                  t("call {}() or use RAII", {pair->second})));
        }
    }

private:
    static bool closes(const Tokens& body, std::size_t from, const std::string& call, const std::string& name) {
        for (std::size_t i = from; i + 2 < body.size(); ++i)
            if (body[i].text == call && body[i + 2].text == name) return true;
        return false;
    }
};

class LargeStackRule final : public IRule {
public:
    void check(const FunctionContext& c, std::vector<Finding>& out) const override {
        constexpr std::uint64_t kLimit = 256 * 1024;
        for (const auto& local : c.function.locals) {
            const auto size = local.isStatic ? std::nullopt : c.sizer.sizeOf(local);
            if (size && *size >= kLimit)
                out.push_back(finding(c, Severity::Warning, "large-stack", local.line, local.name,
                                      t("'{}' takes {} of stack", {local.name, formatBytes(static_cast<double>(*size))}),
                                      t("move it to the heap with std::vector")));
        }
    }
};

}  // namespace

std::vector<std::unique_ptr<IRule>> defaultRules() {
    std::vector<std::unique_ptr<IRule>> rules;
    rules.push_back(std::make_unique<DiscardedAllocationRule>());
    rules.push_back(std::make_unique<LocalLeakRule>());
    rules.push_back(std::make_unique<MismatchedFreeRule>());
    rules.push_back(std::make_unique<MemberLeakRule>());
    rules.push_back(std::make_unique<ReallocOverwriteRule>());
    rules.push_back(std::make_unique<ResourceLeakRule>());
    rules.push_back(std::make_unique<LargeStackRule>());
    return rules;
}

void collectFreedNames(const FunctionDef& function, std::set<std::string>& out) {
    for (const auto& site : findFrees(function.body)) out.insert(site.name);
}

}  // namespace memscope
