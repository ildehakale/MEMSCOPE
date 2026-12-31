#include "analysis/clang_layouts.hpp"

#include <stdexcept>

#include "core/messages.hpp"

#ifdef MEMSCOPE_WITH_CLANG
#include <clang-c/CXCompilationDatabase.h>
#include <clang-c/Index.h>

#include <algorithm>
#include <filesystem>
#include <memory>

namespace memscope {
namespace fs = std::filesystem;
namespace {

std::string take(CXString value) {
    const char* text = clang_getCString(value);
    std::string out = text ? text : "";
    clang_disposeString(value);
    return out;
}

struct FieldTotals {
    std::uint64_t bytes = 0;
    std::uint64_t bits = 0;
    bool valid = true;
    bool hasVirtual = false;
    bool hasBase = false;
};

CXVisitorResult addField(CXCursor field, CXClientData data) {
    auto& totals = *static_cast<FieldTotals*>(data);
    const CXType type = clang_getCursorType(field);
    const long long size = clang_Type_getSizeOf(type);
    if (clang_Cursor_isBitField(field)) totals.bits += static_cast<std::uint64_t>(clang_getFieldDeclBitWidth(field));
    else if (size >= 0) totals.bytes += static_cast<std::uint64_t>(size);
    else totals.valid = false;
    return CXVisit_Continue;
}

CXChildVisitResult addBases(CXCursor cursor, CXCursor, CXClientData data) {
    auto& totals = *static_cast<FieldTotals*>(data);
    if (clang_CXXMethod_isVirtual(cursor)) totals.hasVirtual = true;
    if (clang_getCursorKind(cursor) != CXCursor_CXXBaseSpecifier) return CXChildVisit_Continue;
    totals.hasBase = true;
    if (clang_isVirtualBase(cursor)) totals.valid = false;  // layout is too special
    const long long size = clang_Type_getSizeOf(clang_getCursorType(cursor));
    if (size > 1) totals.bytes += static_cast<std::uint64_t>(size);
    return CXChildVisit_Continue;
}

struct Visit {
    TypeLayouts* layouts;
    std::string root;
};

CXChildVisitResult visitCursor(CXCursor cursor, CXCursor, CXClientData data) {
    const auto& visit = *static_cast<Visit*>(data);
    if (clang_Location_isInSystemHeader(clang_getCursorLocation(cursor))) return CXChildVisit_Continue;
    const CXCursorKind kind = clang_getCursorKind(cursor);
    const bool record = kind == CXCursor_StructDecl || kind == CXCursor_ClassDecl || kind == CXCursor_UnionDecl;
    if (!record || !clang_isCursorDefinition(cursor) || clang_Cursor_isAnonymous(cursor)) return CXChildVisit_Recurse;

    const CXType type = clang_getCursorType(cursor);
    const long long size = clang_Type_getSizeOf(type), align = clang_Type_getAlignOf(type);
    if (size < 0 || align <= 0) return CXChildVisit_Recurse;
    TypeLayout layout;
    layout.size = static_cast<std::uint64_t>(size);
    layout.align = static_cast<std::uint64_t>(align);
    layout.packedSize = layout.size;

    FieldTotals fields;
    clang_Type_visitFields(type, addField, &fields);
    clang_visitChildren(cursor, addBases, &fields);
    if (fields.hasVirtual && !fields.hasBase) fields.bytes += sizeof(void*);  // vtable pointer
    const std::uint64_t used = fields.bytes + (fields.bits + 7) / 8;
    layout.empty = used == 0;
    if (fields.valid && used > 0 && kind != CXCursor_UnionDecl) {
        const std::uint64_t packed = (used + layout.align - 1) / layout.align * layout.align;
        layout.packedSize = std::min(packed, layout.size);
    }
    visit.layouts->emplace(take(clang_getCursorSpelling(cursor)), layout);
    return CXChildVisit_Recurse;
}

struct DatabaseCloser {
    void operator()(void* database) const { clang_CompilationDatabase_dispose(database); }
};
struct IndexCloser {
    void operator()(void* index) const { clang_disposeIndex(index); }
};

// Compiler flags without the compiler, output and input file.
std::vector<std::string> flagsFor(CXCompilationDatabase database, const std::string& file) {
    std::vector<std::string> flags;
    if (database) {
        const CXCompileCommands commands = clang_CompilationDatabase_getCompileCommands(database, file.c_str());
        if (clang_CompileCommands_getSize(commands) > 0) {
            const CXCompileCommand command = clang_CompileCommands_getCommand(commands, 0);
            const unsigned count = clang_CompileCommand_getNumArgs(command);
            for (unsigned i = 1; i < count; ++i) {
                const std::string arg = take(clang_CompileCommand_getArg(command, i));
                if (arg == "-o" || arg == "-c" || arg == "--") {
                    i += arg == "-o";
                    continue;
                }
                if (arg.empty() || (arg[0] != '-' && arg == file)) continue;
                flags.push_back(arg);
            }
            const std::string directory = take(clang_CompileCommand_getDirectory(command));
            flags.push_back("-working-directory=" + directory);
        }
        clang_CompileCommands_dispose(commands);
    }
    if (flags.empty()) flags = {"-std=c++17"};
    return flags;
}

}  // namespace

bool hasClang() { return true; }

TypeLayouts readClangLayouts(const std::string& root, const std::vector<std::string>& files,
                             const std::string& buildDirectory) {
    CXCompilationDatabase_Error error = CXCompilationDatabase_NoError;
    std::unique_ptr<void, DatabaseCloser> database;
    if (fs::exists(fs::path(buildDirectory) / "compile_commands.json"))
        database.reset(clang_CompilationDatabase_fromDirectory(buildDirectory.c_str(), &error));
    const std::unique_ptr<void, IndexCloser> index(clang_createIndex(0, 0));

    TypeLayouts layouts;
    Visit visit{&layouts, root};
    for (const auto& name : files) {
        const std::string extension = fs::path(name).extension().string();
        // Headers are reached through the sources that include them.
        if (extension != ".cpp" && extension != ".cc" && extension != ".cxx" && extension != ".c" && files.size() > 1)
            continue;
        const std::string file = fs::is_directory(root) ? (fs::path(root) / name).string() : root;
        auto flags = flagsFor(database.get(), file);
        if (extension == ".c" && flags.size() == 1) flags = {"-std=c11"};
        if (extension == ".h" || extension == ".hpp") flags.insert(flags.begin(), {"-x", "c++"});
        if (!database) flags.push_back("-I" + (fs::is_directory(root) ? root : fs::path(root).parent_path().string()));
        std::vector<const char*> arguments;
        for (const auto& flag : flags) arguments.push_back(flag.c_str());
        CXTranslationUnit unit = clang_parseTranslationUnit(
            index.get(), file.c_str(), arguments.data(), static_cast<int>(arguments.size()), nullptr, 0,
            CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_KeepGoing);
        if (!unit) continue;
        clang_visitChildren(clang_getTranslationUnitCursor(unit), visitCursor, &visit);
        clang_disposeTranslationUnit(unit);
    }
    return layouts;
}

}  // namespace memscope

#else

namespace memscope {

bool hasClang() { return false; }

TypeLayouts readClangLayouts(const std::string&, const std::vector<std::string>&, const std::string&) {
    throw std::runtime_error(t("this build has no libclang support; configure it with -DMEMSCOPE_WITH_CLANG=ON"));
}

}  // namespace memscope
#endif
