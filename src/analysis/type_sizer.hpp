#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "analysis/model.hpp"

namespace memscope {

struct TypeLayout {
    std::uint64_t size = 0;
    std::uint64_t align = 1;
    std::uint64_t packedSize = 0;  // if fields were sorted by alignment
    bool hasVtable = false;
    bool empty = false;
};

using TypeLayouts = std::map<std::string, TypeLayout>;

// Estimates sizeof for types on this platform.
class TypeSizer {
public:
    explicit TypeSizer(const Project& project, const TypeLayouts& exact = {});

    std::optional<TypeLayout> layout(const TypeRef& type) const;
    std::optional<TypeLayout> layout(const TypeDef& def) const;
    std::optional<std::uint64_t> sizeOf(const VariableDecl& variable) const;
    // Evaluates a constant integer expression.
    std::optional<std::uint64_t> evaluate(const Tokens& expression) const;

private:
    friend class ExpressionEvaluator;
    std::optional<TypeLayout> computeLayout(const TypeDef& def) const;
    std::optional<std::uint64_t> evaluateConstant(const std::string& name) const;
    std::optional<TypeLayout> standardLayout(const TypeRef& type) const;
    std::optional<TypeLayout> argumentLayout(const Tokens& argument) const;

    std::unordered_map<std::string, const TypeDef*> types_;
    std::unordered_map<std::string, const Tokens*> constants_;
    // Empty while computing, which cuts cycles immediately.
    mutable std::unordered_map<const TypeDef*, std::optional<TypeLayout>> layoutCache_;
    mutable std::unordered_map<std::string, std::optional<std::uint64_t>> constantCache_;
    TypeLayouts exact_;
    mutable int depth_ = 0;  // guards against recursive definitions
};

}  // namespace memscope
