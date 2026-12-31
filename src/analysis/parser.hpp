#pragma once
#include <string>

#include "analysis/model.hpp"

namespace memscope {

// Not a full compiler; extracts declarations heuristically.
class SourceParser {
public:
    SourceFile parse(const std::string& path, const std::string& source) const;
};

// Reads a type at `at` and advances it.
std::optional<TypeRef> parseType(const Tokens& tokens, std::size_t& at, std::size_t end);
// Position of the matching close bracket, or `end`.
std::size_t matchClose(const Tokens& tokens, std::size_t open, std::size_t end);

}  // namespace memscope
