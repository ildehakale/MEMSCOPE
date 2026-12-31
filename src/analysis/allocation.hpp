#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "analysis/model.hpp"
#include "analysis/type_sizer.hpp"

namespace memscope {

enum class AllocationKind { New, NewArray, Malloc, Realloc, Smart, Container };

struct Allocation {
    AllocationKind kind = AllocationKind::New;
    std::string typeName;
    std::string target;           // variable it is assigned to
    bool targetIsMember = false;  // e.g. "a.b = new"
    bool discarded = false;       // result is unused
    bool hasThisArgument = false; // Qt-style parent ownership
    std::optional<std::uint64_t> bytes;
    std::size_t token = 0;
    int line = 0;

    bool isRaw() const { return kind != AllocationKind::Smart && kind != AllocationKind::Container; }
};

// Finds heap allocations in a function body.
class AllocationFinder {
public:
    explicit AllocationFinder(const TypeSizer& sizer) : sizer_(sizer) {}
    std::vector<Allocation> find(const FunctionDef& function) const;

private:
    std::optional<Allocation> fromNew(const Tokens& body, std::size_t at) const;
    std::optional<Allocation> fromCall(const Tokens& body, std::size_t at) const;
    void containers(const FunctionDef& function, std::vector<Allocation>& out) const;

    const TypeSizer& sizer_;
};

}  // namespace memscope
