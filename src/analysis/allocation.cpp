#include "analysis/allocation.hpp"

#include <algorithm>

#include "analysis/parser.hpp"

namespace memscope {
namespace {

using Bytes = std::optional<std::uint64_t>;

Tokens slice(const Tokens& t, std::size_t begin, std::size_t end) {
    return Tokens(t.begin() + static_cast<std::ptrdiff_t>(begin), t.begin() + static_cast<std::ptrdiff_t>(end));
}

Bytes multiply(Bytes a, Bytes b) {
    if (!a || !b || (*b != 0 && *a > UINT64_MAX / *b)) return std::nullopt;
    return *a * *b;
}

std::size_t matchOpen(const Tokens& t, std::size_t close) {
    int depth = 0;
    for (std::size_t i = close + 1; i-- > 0;) {
        if (t[i].is(")") || t[i].is("]") || t[i].is("}")) ++depth;
        else if ((t[i].is("(") || t[i].is("[") || t[i].is("{")) && --depth == 0) return i;
    }
    return 0;
}

// Resolves the "p =" part left of the allocation.
void resolveTarget(const Tokens& t, Allocation& allocation) {
    std::size_t at = allocation.token;
    if (at >= 2 && t[at - 1].is("::")) at -= t[at - 2].is("std") ? 2 : 1;
    // Skip casts: (T*)malloc, static_cast<T*>(malloc(...))
    while (at >= 2) {
        if (t[at - 1].is(")")) {
            const std::size_t open = matchOpen(t, at - 1);
            if (open == 0 || open + 2 >= at || !t[at - 2].is("*")) break;
            at = open;
        } else if (t[at - 1].is("(") && t[at - 2].is(">")) {
            std::size_t i = at - 2;
            for (int depth = 0; i > 0; --i) {
                if (t[i].is(">")) ++depth;
                else if (t[i].is("<") && --depth == 0) break;
            }
            if (i == 0 || t[i - 1].text.find("_cast") == std::string::npos) break;
            at = i - 1;
        } else {
            break;
        }
    }
    if (at == 0) {
        allocation.discarded = true;
        return;
    }
    const Token& previous = t[at - 1];
    if (previous.is("=") && at >= 2) {
        std::size_t name = at - 2;
        if (t[name].is("]")) {  // array[i] = new ...
            name = matchOpen(t, name);
            if (name == 0) return;
            --name;
            allocation.targetIsMember = true;
        }
        if (!t[name].isIdentifier()) return;
        allocation.target = t[name].text;
        if (name > 0 && (t[name - 1].is(".") || t[name - 1].is("->") || t[name - 1].is("::")))
            allocation.targetIsMember = true;
        return;
    }
    const bool blockStart =
        previous.is("{") && (at == 1 || t[at - 2].is(")") || t[at - 2].is(";") || t[at - 2].is("{") ||
                             t[at - 2].is("}") || t[at - 2].is("else") || t[at - 2].is("do") || t[at - 2].is("try"));
    allocation.discarded = previous.is(";") || previous.is("}") || blockStart || previous.is("else");
}

}  // namespace

std::optional<Allocation> AllocationFinder::fromNew(const Tokens& body, std::size_t at) const {
    if (at > 0 && body[at - 1].is("operator")) return std::nullopt;
    std::size_t p = at + 1;
    if (p < body.size() && body[p].is("(")) {
        const std::size_t close = matchClose(body, p, body.size());
        bool nothrow = false;
        for (std::size_t i = p; i < close; ++i) nothrow |= body[i].is("nothrow");
        if (!nothrow) return std::nullopt;  // placement new allocates nothing
        p = close + 1;
    }
    const auto type = parseType(body, p, body.size());
    if (!type) return std::nullopt;

    Allocation out;
    out.token = at;
    out.line = body[at].line;
    out.typeName = type->name + std::string(static_cast<std::size_t>(type->pointers), '*');
    const auto layout = sizer_.layout(*type);
    out.bytes = layout ? Bytes(layout->size) : std::nullopt;
    for (; p < body.size() && body[p].is("["); ++p) {
        const std::size_t close = std::min(matchClose(body, p, body.size()), body.size());
        out.kind = AllocationKind::NewArray;
        out.bytes = multiply(out.bytes, sizer_.evaluate(slice(body, p + 1, close)));
        p = close;
    }
    if (p < body.size() && (body[p].is("(") || body[p].is("{"))) {
        const std::size_t close = matchClose(body, p, body.size());
        for (std::size_t i = p; i < close; ++i) out.hasThisArgument |= body[i].is("this");
        p = close + 1;
    }
    resolveTarget(body, out);
    // Uses like "(new T)->run()" do not count as discarded.
    if (p < body.size() && !body[p].is(";")) out.discarded = false;
    return out;
}

std::optional<Allocation> AllocationFinder::fromCall(const Tokens& body, std::size_t at) const {
    const std::string& name = body[at].text;
    Allocation out;
    out.token = at;
    out.line = body[at].line;

    if (name == "make_unique" || name == "make_shared") {
        std::size_t p = at + 1;
        if (p >= body.size() || !body[p].is("<")) return std::nullopt;
        ++p;
        const auto type = parseType(body, p, body.size());
        if (!type) return std::nullopt;
        out.kind = AllocationKind::Smart;
        out.typeName = type->name;
        const auto layout = sizer_.layout(*type);
        out.bytes = layout ? Bytes(layout->size) : std::nullopt;
        if (p + 3 < body.size() && body[p].is("[") && body[p + 1].is("]")) {
            const std::size_t open = p + 3;
            const std::size_t close = std::min(matchClose(body, open, body.size()), body.size());
            out.bytes = body[open].is("(") ? multiply(out.bytes, sizer_.evaluate(slice(body, open + 1, close)))
                                           : std::nullopt;
        }
        // shared_ptr control block: two counters + vtable.
        if (out.bytes && name == "make_shared") *out.bytes += 16;
        return out;
    }

    const bool isMalloc = name == "malloc", isCalloc = name == "calloc", isRealloc = name == "realloc";
    if (!isMalloc && !isCalloc && !isRealloc && name != "strdup") return std::nullopt;
    if (at + 1 >= body.size() || !body[at + 1].is("(")) return std::nullopt;
    if (at > 0 && (body[at - 1].is(".") || body[at - 1].is("->"))) return std::nullopt;

    const std::size_t close = std::min(matchClose(body, at + 1, body.size()), body.size());
    std::size_t comma = close;
    for (std::size_t i = at + 2, depth = 0; i < close; ++i) {
        if (body[i].is("(")) ++depth;
        else if (body[i].is(")")) --depth;
        else if (body[i].is(",") && depth == 0) {
            comma = i;
            break;
        }
    }
    out.kind = isRealloc ? AllocationKind::Realloc : AllocationKind::Malloc;
    out.typeName = name;
    if (isMalloc) out.bytes = sizer_.evaluate(slice(body, at + 2, close));
    else if (comma < close) {
        out.bytes = sizer_.evaluate(slice(body, comma + 1, close));
        if (isCalloc) out.bytes = multiply(out.bytes, sizer_.evaluate(slice(body, at + 2, comma)));
    }
    resolveTarget(body, out);
    return out;
}

// std::vector<T> v(N) counts as heap when N is constant.
void AllocationFinder::containers(const FunctionDef& function, std::vector<Allocation>& out) const {
    for (const auto& local : function.locals) {
        if (local.type.name != "vector" || local.type.args.empty() || local.type.pointers || local.type.reference)
            continue;
        Tokens count;
        for (const Token& token : local.constructorArgs) {
            if (token.is(",")) break;
            count.push_back(token);
        }
        std::size_t at = 0;
        const auto element = parseType(local.type.args[0], at, local.type.args[0].size());
        const auto layout = element ? sizer_.layout(*element) : std::nullopt;
        const auto n = sizer_.evaluate(count);
        if (!layout || !n) continue;
        Allocation allocation;
        allocation.kind = AllocationKind::Container;
        allocation.typeName = "vector<" + element->name + ">";
        allocation.bytes = multiply(layout->size, n);
        allocation.line = local.line;
        out.push_back(allocation);
    }
}

std::vector<Allocation> AllocationFinder::find(const FunctionDef& function) const {
    std::vector<Allocation> out;
    const Tokens& body = function.body;
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (!body[i].isIdentifier()) continue;
        if (auto allocation = body[i].is("new") ? fromNew(body, i) : fromCall(body, i))
            out.push_back(std::move(*allocation));
    }
    containers(function, out);
    return out;
}

}  // namespace memscope
