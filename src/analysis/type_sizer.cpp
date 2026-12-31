#include "analysis/type_sizer.hpp"

#include <algorithm>
#include <any>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <random>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <stack>
#include <string_view>
#include <thread>
#include <unordered_set>

#include "analysis/parser.hpp"

namespace memscope {
namespace {

constexpr int kMaxDepth = 64;

template <class T>
constexpr TypeLayout of() {
    return {sizeof(T), alignof(T), sizeof(T), false, false};
}

// Sizes are this compiler's real sizeof values.
const std::unordered_map<std::string, TypeLayout>& knownTypes() {
    static const std::unordered_map<std::string, TypeLayout> table = {
        {"bool", of<bool>()}, {"char", of<char>()}, {"short", of<short>()}, {"int", of<int>()},
        {"long", of<long>()}, {"long long", of<long long>()}, {"float", of<float>()}, {"double", of<double>()},
        {"long double", of<long double>()}, {"wchar_t", of<wchar_t>()}, {"char8_t", of<char>()},
        {"char16_t", of<char16_t>()}, {"char32_t", of<char32_t>()}, {"byte", of<std::byte>()},
        {"int8_t", of<std::int8_t>()}, {"uint8_t", of<std::uint8_t>()}, {"int16_t", of<std::int16_t>()},
        {"uint16_t", of<std::uint16_t>()}, {"int32_t", of<std::int32_t>()}, {"uint32_t", of<std::uint32_t>()},
        {"int64_t", of<std::int64_t>()}, {"uint64_t", of<std::uint64_t>()}, {"size_t", of<std::size_t>()},
        {"ssize_t", of<std::ptrdiff_t>()}, {"ptrdiff_t", of<std::ptrdiff_t>()}, {"intptr_t", of<std::intptr_t>()},
        {"uintptr_t", of<std::uintptr_t>()}, {"nullptr_t", of<std::nullptr_t>()}, {"time_t", of<std::time_t>()},
        {"string", of<std::string>()}, {"wstring", of<std::wstring>()}, {"string_view", of<std::string_view>()},
        {"vector", of<std::vector<int>>()}, {"deque", of<std::deque<int>>()}, {"list", of<std::list<int>>()},
        {"map", of<std::map<int, int>>()}, {"multimap", of<std::multimap<int, int>>()}, {"set", of<std::set<int>>()},
        {"multiset", of<std::multiset<int>>()}, {"unordered_map", of<std::unordered_map<int, int>>()},
        {"unordered_set", of<std::unordered_set<int>>()}, {"queue", of<std::queue<int>>()},
        {"stack", of<std::stack<int>>()}, {"priority_queue", of<std::priority_queue<int>>()},
        {"unique_ptr", of<std::unique_ptr<int>>()}, {"shared_ptr", of<std::shared_ptr<int>>()},
        {"weak_ptr", of<std::weak_ptr<int>>()}, {"function", of<std::function<void()>>()}, {"any", of<std::any>()},
        {"mutex", of<std::mutex>()}, {"recursive_mutex", of<std::recursive_mutex>()},
        {"shared_mutex", of<std::shared_mutex>()}, {"condition_variable", of<std::condition_variable>()},
        {"thread", of<std::thread>()}, {"jthread", {sizeof(std::thread) + sizeof(void*), alignof(void*), 0, false, false}},
        {"future", of<std::future<int>>()}, {"promise", of<std::promise<int>>()}, {"atomic_bool", of<std::atomic_bool>()},
        {"atomic_int", of<std::atomic_int>()}, {"atomic_flag", of<std::atomic_flag>()},
        {"lock_guard", of<std::lock_guard<std::mutex>>()}, {"unique_lock", of<std::unique_lock<std::mutex>>()},
        {"scoped_lock", of<std::scoped_lock<std::mutex>>()}, {"path", of<std::filesystem::path>()},
        {"ifstream", of<std::ifstream>()}, {"ofstream", of<std::ofstream>()}, {"fstream", of<std::fstream>()},
        {"stringstream", of<std::stringstream>()}, {"ostringstream", of<std::ostringstream>()},
        {"istringstream", of<std::istringstream>()}, {"mt19937", of<std::mt19937>()},
        {"mt19937_64", of<std::mt19937_64>()}, {"nanoseconds", of<std::chrono::nanoseconds>()},
        {"microseconds", of<std::chrono::microseconds>()}, {"milliseconds", of<std::chrono::milliseconds>()},
        {"seconds", of<std::chrono::seconds>()}, {"minutes", of<std::chrono::minutes>()},
        {"time_point", of<std::chrono::steady_clock::time_point>()}, {"error_code", of<std::error_code>()},
        {"span", {sizeof(void*) * 2, alignof(void*), 0, false, false}}, {"exception_ptr", of<std::exception_ptr>()},
    };
    return table;
}

std::uint64_t alignUp(std::uint64_t value, std::uint64_t align) { return (value + align - 1) / align * align; }

// Places fields in order.
class LayoutBuilder {
public:
    void add(std::uint64_t size, std::uint64_t align) {
        flushBits();
        offset_ = alignUp(offset_, align) + size;
        dataSize_ += size;
        align_ = std::max(align_, align);
    }
    void addBits(std::uint64_t bits, const TypeLayout& unit) {
        if (bitUnit_ != unit.size || bitsUsed_ + bits > unit.size * 8) {
            flushBits();
            bitUnit_ = unit.size;
        }
        bitsUsed_ += bits;
        align_ = std::max(align_, unit.align);
    }
    TypeLayout finish() {
        flushBits();
        TypeLayout out;
        out.align = align_;
        out.empty = offset_ == 0;
        out.size = std::max<std::uint64_t>(alignUp(offset_, align_), 1);
        out.packedSize = std::max<std::uint64_t>(alignUp(dataSize_, align_), 1);
        return out;
    }

private:
    void flushBits() {
        if (bitsUsed_ == 0) return;
        const std::uint64_t bytes = (bitsUsed_ + 7) / 8;
        offset_ = alignUp(offset_, bitUnit_) + bytes;
        dataSize_ += bytes;
        bitsUsed_ = bitUnit_ = 0;
    }
    std::uint64_t offset_ = 0, dataSize_ = 0, align_ = 1, bitsUsed_ = 0, bitUnit_ = 0;
};

struct DepthGuard {
    explicit DepthGuard(int& depth) : depth(depth) { ++depth; }
    ~DepthGuard() { --depth; }
    int& depth;
};

}  // namespace

// Small precedence-climbing expression evaluator.
class ExpressionEvaluator {
public:
    ExpressionEvaluator(const TypeSizer& sizer, const Tokens& tokens) : sizer_(sizer), t_(tokens) {}

    std::optional<std::uint64_t> run() {
        const auto value = expression(0);
        return at_ == t_.size() ? value : std::nullopt;
    }

private:
    using Value = std::optional<std::uint64_t>;

    // (precedence, length); precedence 0 = not an operator.
    std::pair<int, int> op() const {
        if (at_ >= t_.size()) return {0, 0};
        const Token& token = t_[at_];
        if (token.is("*") || token.is("/") || token.is("%")) return {4, 1};
        if (token.is("+") || token.is("-")) return {3, 1};
        const bool twice = at_ + 1 < t_.size() && t_[at_ + 1].text == token.text;
        if (twice && (token.is("<") || token.is(">"))) return {2, 2};
        if (token.is("|")) return {1, 1};
        return {0, 0};
    }

    Value expression(int minimum) {
        Value left = primary();
        for (;;) {
            const auto [precedence, length] = op();
            if (!left || precedence == 0 || precedence <= minimum) return left;
            const std::string symbol = t_[at_].text;
            at_ += static_cast<std::size_t>(length);
            const Value right = expression(precedence);
            if (!right) return std::nullopt;
            left = apply(symbol, *left, *right);
        }
    }

    static Value apply(const std::string& symbol, std::uint64_t a, std::uint64_t b) {
        if (symbol == "*") return b != 0 && a > UINT64_MAX / b ? Value{} : Value{a * b};
        if (symbol == "+") return a + b;
        if (symbol == "-") return a >= b ? Value{a - b} : Value{};
        if (symbol == "|") return a | b;
        if (symbol == "<") return b < 64 ? Value{a << b} : Value{};
        if (symbol == ">") return b < 64 ? Value{a >> b} : Value{};
        if (b == 0) return std::nullopt;
        return symbol == "/" ? a / b : a % b;
    }

    Value primary() {
        if (at_ >= t_.size()) return std::nullopt;
        const Token& token = t_[at_];
        if (token.is("(") || token.is("{")) {
            ++at_;
            const Value value = expression(0);
            if (at_ >= t_.size()) return std::nullopt;
            ++at_;
            return value;
        }
        if (token.kind == TokenKind::Number) return number(token.text);
        if (token.is("sizeof")) return sizeOf();
        if (!token.isIdentifier()) return std::nullopt;
        while (at_ + 2 < t_.size() && t_[at_ + 1].is("::")) at_ += 2;
        return sizer_.evaluateConstant(t_[at_++].text);
    }

    Value number(const std::string& text) {
        ++at_;
        char* end = nullptr;
        const bool binary = text.rfind("0b", 0) == 0 || text.rfind("0B", 0) == 0;
        const auto value = binary ? std::strtoull(text.c_str() + 2, &end, 2) : std::strtoull(text.c_str(), &end, 0);
        // "1.5" and "1e6" are not integers.
        if (*end == '.' || *end == 'e' || *end == 'E') return std::nullopt;
        return value;
    }

    Value sizeOf() {
        ++at_;
        if (at_ >= t_.size() || !t_[at_].is("(")) return std::nullopt;
        const std::size_t close = matchClose(t_, at_, t_.size());
        std::size_t p = at_ + 1;
        const auto type = parseType(t_, p, close);
        at_ = std::min(close + 1, t_.size());
        if (!type || p != close) return std::nullopt;
        const auto layout = sizer_.layout(*type);
        return layout ? Value{layout->size} : Value{};
    }

    const TypeSizer& sizer_;
    const Tokens& t_;
    std::size_t at_ = 0;
};

TypeSizer::TypeSizer(const Project& project, const TypeLayouts& exact) : exact_(exact) {
    for (const auto& file : project.files) {
        for (const auto& type : file.types) types_.emplace(type.name, &type);
        for (const auto& [name, tokens] : file.constants) constants_.emplace(name, &tokens);
    }
}

std::optional<std::uint64_t> TypeSizer::evaluate(const Tokens& expression) const {
    if (depth_ > kMaxDepth || expression.empty()) return std::nullopt;
    const DepthGuard guard(depth_);
    return ExpressionEvaluator(*this, expression).run();
}

std::optional<TypeLayout> TypeSizer::argumentLayout(const Tokens& argument) const {
    std::size_t at = 0;
    const auto type = parseType(argument, at, argument.size());
    if (!type || at != argument.size()) return std::nullopt;
    return layout(*type);
}

std::optional<TypeLayout> TypeSizer::standardLayout(const TypeRef& type) const {
    const std::string& name = type.name;
    if (type.args.empty()) return std::nullopt;
    if (name == "array" && type.args.size() == 2) {
        auto element = argumentLayout(type.args[0]);
        const auto count = evaluate(type.args[1]);
        if (!element || !count) return std::nullopt;
        element->size *= std::max<std::uint64_t>(*count, 1);
        element->packedSize = element->size;
        return element;
    }
    if (name == "atomic") return argumentLayout(type.args[0]);
    if (name != "pair" && name != "tuple" && name != "optional" && name != "variant") return std::nullopt;

    LayoutBuilder builder;
    TypeLayout widest;
    for (const Tokens& arg : type.args) {
        const auto item = argumentLayout(arg);
        if (!item) return std::nullopt;
        if (name != "variant") builder.add(item->size, item->align);
        widest.size = std::max(widest.size, item->size);
        widest.align = std::max(widest.align, item->align);
    }
    if (name == "variant") builder.add(alignUp(widest.size, widest.align), widest.align);
    if (name == "optional" || name == "variant") builder.add(1, 1);
    TypeLayout out = builder.finish();
    out.packedSize = out.size;
    return out;
}

std::optional<TypeLayout> TypeSizer::layout(const TypeRef& type) const {
    if (type.pointers > 0 || type.reference) return of<void*>();
    if (depth_ > kMaxDepth) return std::nullopt;
    const DepthGuard guard(depth_);
    if (const auto it = exact_.find(type.name); it != exact_.end() && type.args.empty()) return it->second;
    if (const auto it = types_.find(type.name); it != types_.end()) return layout(*it->second);
    if (const auto standard = standardLayout(type)) return standard;
    if (const auto it = knownTypes().find(type.name); it != knownTypes().end()) return it->second;
    return std::nullopt;
}

std::optional<TypeLayout> TypeSizer::layout(const TypeDef& def) const {
    const auto [cached, fresh] = layoutCache_.try_emplace(&def, std::nullopt);
    if (!fresh) return cached->second;
    const auto result = computeLayout(def);
    layoutCache_[&def] = result;
    return result;
}

std::optional<std::uint64_t> TypeSizer::evaluateConstant(const std::string& name) const {
    const auto constant = constants_.find(name);
    if (constant == constants_.end()) return std::nullopt;
    const auto [cached, fresh] = constantCache_.try_emplace(name, std::nullopt);
    if (!fresh) return cached->second;
    const auto result = evaluate(*constant->second);
    constantCache_[name] = result;
    return result;
}

std::optional<TypeLayout> TypeSizer::computeLayout(const TypeDef& def) const {
    if (const auto known = exact_.find(def.name); known != exact_.end()) return known->second;
    if (def.isTemplate) return std::nullopt;
    if (def.alias) return layout(*def.alias);

    LayoutBuilder builder;
    bool hasVtable = false;
    std::vector<TypeLayout> bases;
    for (const TypeRef& base : def.bases) {
        const auto item = layout(base);
        if (!item) return std::nullopt;
        hasVtable |= item->hasVtable;
        if (!item->empty) bases.push_back(*item);
    }
    if (def.hasVirtual && !hasVtable) {
        builder.add(sizeof(void*), alignof(void*));
        hasVtable = true;
    }
    for (const TypeLayout& base : bases) builder.add(base.size, base.align);

    TypeLayout widest;
    for (const VariableDecl& field : def.fields) {
        const auto unit = layout(field.type);
        const auto size = sizeOf(field);
        if (!unit || !size) return std::nullopt;
        if (field.bits) {
            const auto bits = evaluate(*field.bits);
            if (!bits) return std::nullopt;
            builder.addBits(*bits, *unit);
        } else if (!def.isUnion) {
            builder.add(*size, unit->align);
        }
        widest.size = std::max(widest.size, *size);
        widest.align = std::max(widest.align, unit->align);
    }
    if (def.isUnion) builder.add(widest.size, widest.align);
    TypeLayout out = builder.finish();
    out.hasVtable = hasVtable;
    return out;
}

std::optional<std::uint64_t> TypeSizer::sizeOf(const VariableDecl& variable) const {
    const auto element = layout(variable.type);
    if (!element) return std::nullopt;
    std::uint64_t size = element->size;
    for (const Tokens& dimension : variable.dimensions) {
        const auto count = evaluate(dimension);
        if (!count || (*count != 0 && size > UINT64_MAX / *count)) return std::nullopt;
        size *= *count;
    }
    return size;
}

}  // namespace memscope
