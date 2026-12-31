#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "analysis/token.hpp"

namespace memscope {

struct TypeRef {
    std::string name;          // unqualified name: "vector"
    std::vector<Tokens> args;  // template arguments
    int pointers = 0;
    bool reference = false;
};

struct VariableDecl {
    TypeRef type;
    std::string name;
    std::vector<Tokens> dimensions;
    Tokens constructorArgs;
    Tokens initializer;
    std::optional<Tokens> bits;  // bit-field
    bool isStatic = false;
    bool isConst = false;
    int line = 0;
};

struct TypeDef {
    std::string name;
    std::string file;
    int line = 0;
    bool isUnion = false;
    bool isTemplate = false;
    bool isEnum = false;
    bool hasVirtual = false;
    std::vector<TypeRef> bases;
    std::optional<TypeRef> alias;  // using/typedef/enum base
    std::vector<VariableDecl> fields;
};

struct FunctionDef {
    std::string name;
    int line = 0;
    Tokens body;
    std::vector<VariableDecl> locals;
};

struct SourceFile {
    std::string path;  // relative to the root
    int lineCount = 0;
    std::vector<TypeDef> types;
    std::vector<VariableDecl> globals;
    std::vector<FunctionDef> functions;
    std::map<std::string, Tokens> constants;
    std::map<int, std::string> ignores;  // line -> rule, empty = all
    bool ignoreFile = false;
};

struct Project {
    std::string root;
    std::vector<SourceFile> files;
};

}  // namespace memscope
