#include "analysis/parser.hpp"

#include <algorithm>
#include <set>

namespace memscope {
namespace {

const std::set<std::string> kQualifiers = {"const",    "constexpr", "static",       "inline",  "mutable",
                                           "volatile", "register",  "thread_local", "typename", "constinit",
                                           "struct",   "class",     "union",        "enum",    "_Thread_local"};
const std::set<std::string> kBuiltinWords = {"unsigned", "signed", "short", "long",
                                             "int",      "char",   "double"};
const std::set<std::string> kNotDeclaration = {
    "using",  "typedef", "friend", "template", "static_assert", "extern", "return",   "delete",   "goto",
    "if",     "else",    "for",    "while",    "do",            "switch", "case",     "break",    "continue",
    "throw",  "try",     "catch",  "public",   "private",       "protected", "namespace", "operator", "new",
    "default", "this",   "sizeof", "co_return", "co_await",     "co_yield", "concept", "requires"};

Tokens slice(const Tokens& t, std::size_t begin, std::size_t end) {
    return Tokens(t.begin() + static_cast<std::ptrdiff_t>(begin), t.begin() + static_cast<std::ptrdiff_t>(end));
}

// Finds the closing angle bracket; `end` on failure.
std::size_t matchAngle(const Tokens& t, std::size_t open, std::size_t end) {
    int depth = 0;
    for (std::size_t i = open; i < end; ++i) {
        if (t[i].is("<")) ++depth;
        else if (t[i].is(">") && --depth == 0) return i;
        else if (t[i].is("(") || t[i].is("[") || t[i].is("{")) i = matchClose(t, i, end);
        else if (t[i].is(";")) return end;
        if (i >= end) break;
    }
    return end;
}

std::size_t skipAttributes(const Tokens& t, std::size_t at, std::size_t end) {
    while (at < end) {
        if (at + 1 < end && t[at].is("[") && t[at + 1].is("[")) at = matchClose(t, at, end) + 1;
        else if (at + 1 < end && (t[at].is("alignas") || t[at].is("__attribute__") || t[at].is("__declspec")) &&
                 t[at + 1].is("("))
            at = matchClose(t, at + 1, end) + 1;
        else break;
    }
    return std::min(at, end);
}

std::size_t skipTemplateHeader(const Tokens& t, std::size_t at, std::size_t end) {
    while (at + 1 < end && t[at].is("template") && t[at + 1].is("<"))
        at = std::min(matchAngle(t, at + 1, end) + 1, end);
    return at;
}

std::vector<Tokens> splitCommas(const Tokens& t, std::size_t begin, std::size_t end) {
    std::vector<Tokens> parts;
    std::size_t start = begin;
    int angle = 0;
    for (std::size_t i = begin; i < end; ++i) {
        if (t[i].is("(") || t[i].is("[") || t[i].is("{")) i = std::min(matchClose(t, i, end), end - 1);
        else if (t[i].is("<")) ++angle;
        else if (t[i].is(">")) --angle;
        else if (t[i].is(",") && angle == 0) {
            parts.push_back(slice(t, start, i));
            start = i + 1;
        }
    }
    if (start < end) parts.push_back(slice(t, start, end));
    return parts;
}

std::vector<VariableDecl> parseDeclaration(const Tokens& t, std::size_t begin, std::size_t end, bool inFunction) {
    std::size_t at = skipAttributes(t, begin, end);
    if (at >= end || !t[at].isIdentifier() || kNotDeclaration.count(t[at].text)) return {};

    VariableDecl base;
    for (std::size_t i = at; i < end && t[i].isIdentifier(); ++i) {
        base.isStatic |= t[i].is("static") || t[i].is("thread_local");
        base.isConst |= t[i].is("const") || t[i].is("constexpr");
    }
    const auto type = parseType(t, at, end);
    if (!type) return {};
    base.type = *type;

    std::vector<VariableDecl> result;
    while (at < end) {
        VariableDecl decl = base;
        if (!result.empty()) {
            // "int *a, *b": the star belongs to each variable.
            decl.type.pointers = 0;
            decl.type.reference = false;
            for (; at < end && (t[at].is("*") || t[at].is("&")); ++at)
                (t[at].is("*") ? decl.type.pointers += 1 : (decl.type.reference = true, 0));
        }
        at = skipAttributes(t, at, end);
        if (at >= end || !t[at].isIdentifier() || kNotDeclaration.count(t[at].text)) return result;
        decl.name = t[at].text;
        decl.line = t[at].line;
        ++at;
        // "Foo::bar = ..." is not a declaration.
        if (at < end && t[at].is("::")) return result;
        at = skipAttributes(t, at, end);
        for (; at < end && t[at].is("["); ++at) {
            const std::size_t close = matchClose(t, at, end);
            decl.dimensions.push_back(slice(t, at + 1, std::min(close, end)));
            at = close;
        }
        at = std::min(at, end);
        if (at < end && t[at].is(":")) {
            const std::size_t start = ++at;
            while (at < end && !t[at].is(",") && !t[at].is("=")) ++at;
            decl.bits = slice(t, start, at);
        }
        if (at < end && t[at].is("(")) {
            if (!inFunction) return result;  // most likely a function declaration
            const std::size_t close = std::min(matchClose(t, at, end), end);
            decl.constructorArgs = slice(t, at + 1, close);
            at = std::min(close + 1, end);
        }
        const std::size_t init = at;
        int angle = 0;
        for (; at < end && !(t[at].is(",") && angle <= 0); ++at) {
            if (t[at].is("(") || t[at].is("[") || t[at].is("{")) at = std::min(matchClose(t, at, end), end - 1);
            else if (t[at].is("<")) ++angle;
            else if (t[at].is(">")) --angle;
        }
        if (init < at && !t[init].is("=") && !t[init].is("{")) return result;
        if (init < at) decl.initializer = slice(t, init + (t[init].is("=") ? 1 : 0), at);
        result.push_back(std::move(decl));
        ++at;
    }
    return result;
}

class FileParser {
public:
    FileParser(SourceFile& file, const Tokens& tokens) : file_(file), t_(tokens) {}

    void run() { scope(0, t_.size(), nullptr); }

private:
    // Walks a namespace or class body.
    void scope(std::size_t begin, std::size_t end, TypeDef* owner) {
        std::size_t start = begin;
        for (std::size_t i = begin; i < end; ++i) {
            const Token& token = t_[i];
            if (token.is(";")) {
                statement(start, i, owner);
                start = i + 1;
            } else if (token.is("(") || token.is("[")) {
                i = matchClose(t_, i, end);
            } else if (owner && token.is(":") && i == start + 1 && isAccess(t_[start])) {
                start = i + 1;
            } else if (token.is("{")) {
                const std::size_t close = std::min(matchClose(t_, i, end), end);
                if (openBrace(start, i, close, owner)) start = close + 1;
                i = close;
            } else if (token.is("}")) {
                start = i + 1;
            }
        }
    }

    static bool isAccess(const Token& t) {
        return t.is("public") || t.is("private") || t.is("protected") || t.is("signals") || t.is("slots");
    }

    // true: the statement ends here.
    bool openBrace(std::size_t start, std::size_t open, std::size_t close, TypeDef* owner) {
        std::size_t head = skipAttributes(t_, skipTemplateHeader(t_, start, open), open);
        const bool isTemplate = head != start && t_[start].is("template");
        if (head < open && t_[head].is("inline") && head + 1 < open && t_[head + 1].is("namespace")) ++head;
        if (head < open && (t_[head].is("namespace") || (t_[head].is("extern") && head + 2 == open))) {
            scope(open + 1, close, nullptr);
            return true;
        }
        while (head < open && (t_[head].is("typedef") || t_[head].is("static") || t_[head].is("const"))) ++head;
        if (head < open && t_[head].is("enum")) {
            enumeration(head, open, close);
            return false;
        }
        if (head < open && (t_[head].is("class") || t_[head].is("struct") || t_[head].is("union")) &&
            typeDefinition(head, open, close, isTemplate, owner))
            return false;
        return function(head, open, close, owner);
    }

    void enumeration(std::size_t head, std::size_t open, std::size_t close) {
        std::size_t at = head + 1;
        if (at < open && (t_[at].is("class") || t_[at].is("struct"))) ++at;
        TypeDef def;
        def.isEnum = true;
        def.file = file_.path;
        def.line = t_[head].line;
        if (at < open && t_[at].isIdentifier()) def.name = t_[at++].text;
        TypeRef base;
        base.name = "int";
        if (at < open && t_[at].is(":"))
            if (auto parsed = parseType(t_, ++at, open)) base = *parsed;
        def.alias = base;
        if (def.name.empty() && close + 1 < t_.size() && t_[close + 1].isIdentifier()) def.name = t_[close + 1].text;
        if (!def.name.empty()) file_.types.push_back(std::move(def));

        // Enumerators with explicit values can be array sizes.
        for (const Tokens& item : splitCommas(t_, open + 1, close))
            if (item.size() > 2 && item[1].is("=")) file_.constants[item[0].text] = slice(item, 2, item.size());
    }

    bool typeDefinition(std::size_t head, std::size_t open, std::size_t close, bool isTemplate, TypeDef* owner) {
        std::size_t at = skipAttributes(t_, head + 1, open);
        TypeDef def;
        def.file = file_.path;
        def.line = t_[head].line;
        def.isUnion = t_[head].is("union");
        def.isTemplate = isTemplate || (owner && owner->isTemplate);
        while (at < open && t_[at].isIdentifier()) {
            if (!t_[at].is("final")) def.name = t_[at].text;
            ++at;
            if (at < open && t_[at].is("::")) ++at;
        }
        if (at < open && t_[at].is("<")) {  // specialization
            def.isTemplate = true;
            at = std::min(matchAngle(t_, at, open) + 1, open);
        }
        if (at < open && !t_[at].is(":")) return false;  // e.g. "struct Foo f() {"
        if (at < open) {
            for (const Tokens& part : splitCommas(t_, at + 1, open)) {
                std::size_t p = 0;
                while (p < part.size() && (part[p].is("public") || part[p].is("private") ||
                                           part[p].is("protected") || part[p].is("virtual")))
                    ++p;
                if (auto base = parseType(part, p, part.size())) def.bases.push_back(*base);
            }
        }
        const bool anonymous = def.name.empty();
        if (anonymous && close + 1 < t_.size() && t_[close + 1].isIdentifier() && t_[head].line > 0)
            def.name = isTypedef(head) ? t_[close + 1].text : "";
        if (def.name.empty()) def.name = "<anonim:" + std::to_string(def.line) + ">";

        scope(open + 1, close, &def);

        // An anonymous struct/union is a member of its owner.
        if (anonymous && owner && close + 1 < t_.size() && !isTypedef(head)) {
            VariableDecl field;
            field.type.name = def.name;
            field.name = t_[close + 1].isIdentifier() ? t_[close + 1].text : "<anonim>";
            field.line = def.line;
            owner->fields.push_back(std::move(field));
        }
        file_.types.push_back(std::move(def));
        return true;
    }

    bool isTypedef(std::size_t head) const { return head > 0 && t_[head - 1].is("typedef"); }

    bool function(std::size_t head, std::size_t open, std::size_t close, TypeDef* owner) {
        std::size_t paren = open;
        bool assigned = false;
        std::size_t colon = open;
        for (std::size_t i = head; i < open; ++i) {
            if (t_[i].is("(")) {
                if (paren == open && i > head) paren = i;
                i = matchClose(t_, i, open);
            } else if (t_[i].is("{")) {
                i = matchClose(t_, i, open);
            } else if (t_[i].is("=") && paren == open && !(i > 0 && t_[i - 1].is("operator"))) {
                assigned = true;
            } else if (t_[i].is(":") && paren != open) {
                colon = std::min(colon, i);
            }
        }
        if (paren == open || assigned) return false;  // brace initializer
        // "a{1}" in a constructor initializer list is not a body.
        if (colon != open && (t_[open - 1].isIdentifier() || t_[open - 1].is(">"))) return false;

        if (owner)
            for (std::size_t i = head; i < paren; ++i) owner->hasVirtual |= t_[i].is("virtual");
        for (std::size_t i = paren; owner && i < open; ++i) owner->hasVirtual |= t_[i].is("override");

        FunctionDef fn;
        fn.name = functionName(head, paren);
        if (owner && !fn.name.empty()) fn.name = owner->name + "::" + fn.name;
        fn.line = t_[paren].line;
        fn.body = slice(t_, open + 1, close);
        locals(fn);
        file_.functions.push_back(std::move(fn));
        return true;
    }

    std::string functionName(std::size_t head, std::size_t paren) const {
        std::size_t at = paren;
        std::string name;
        while (at > head) {
            const Token& token = t_[at - 1];
            const bool wantsName = name.empty() || name.rfind("::", 0) == 0 || name[0] == '~';
            if (token.isIdentifier() && wantsName) name = token.text + name;
            else if (token.is("::") || token.is("~")) name = token.text + name;
            else break;
            --at;
        }
        return name.empty() ? "operator" : name;
    }

    void locals(FunctionDef& fn) const {
        std::size_t start = 0;
        const Tokens& body = fn.body;
        for (std::size_t i = 0; i < body.size(); ++i) {
            if (body[i].is("(") || body[i].is("[")) {
                i = matchClose(body, i, body.size());
            } else if (body[i].is(";")) {
                for (auto& decl : parseDeclaration(body, start, i, true)) fn.locals.push_back(std::move(decl));
                start = i + 1;
            } else if (body[i].is("{") && i > start && (body[i - 1].isIdentifier() || body[i - 1].is("=") ||
                                                       body[i - 1].is("]") || body[i - 1].is(">")) &&
                       !body[i - 1].is("else") && !body[i - 1].is("do") && !body[i - 1].is("try") &&
                       !body[start].is("struct") && !body[start].is("class")) {
                i = matchClose(body, i, body.size());  // int a[3]{...}
            } else if (body[i].is("{") || body[i].is("}")) {
                start = i + 1;
            }
        }
    }

    void statement(std::size_t begin, std::size_t end, TypeDef* owner) {
        const std::size_t head = skipTemplateHeader(t_, begin, end);
        if (head >= end) return;
        if (owner)
            for (std::size_t i = head; i < end; ++i)
                owner->hasVirtual |= t_[i].is("virtual") || t_[i].is("override");
        if (alias(head, end)) return;
        // Type whose body was just handled ("struct A {...} a;").
        std::size_t at = head;
        bool isStatic = false;
        for (std::size_t i = head; i < end; ++i) {
            if (t_[i].is("static")) isStatic = true;
            if (t_[i].is("(") || t_[i].is("=")) break;
            if (t_[i].is("{") && isTypeKeyword(t_[at])) {
                trailingDeclarators(at, matchClose(t_, i, end) + 1, end, owner, isStatic);
                return;
            }
            if (i == at && (t_[i].is("typedef") || t_[i].is("static") || t_[i].is("const"))) ++at;
        }
        // Forward declaration only.
        if (isTypeKeyword(t_[head]) && end - head <= 2) return;

        for (auto& decl : parseDeclaration(t_, head, end, false)) store(std::move(decl), owner);
    }

    static bool isTypeKeyword(const Token& t) {
        return t.is("struct") || t.is("class") || t.is("union") || t.is("enum");
    }

    void trailingDeclarators(std::size_t head, std::size_t after, std::size_t end, TypeDef* owner, bool isStatic) {
        if (after >= end || (head > 0 && isTypedef(head)) || t_[head].is("enum")) return;
        if (!t_[head + 1].isIdentifier()) return;  // anonymous type was already added
        Tokens decl = {t_[head + 1]};
        decl.insert(decl.end(), t_.begin() + static_cast<std::ptrdiff_t>(after),
                    t_.begin() + static_cast<std::ptrdiff_t>(end));
        for (auto& var : parseDeclaration(decl, 0, decl.size(), false)) {
            var.isStatic |= isStatic;
            store(std::move(var), owner);
        }
    }

    void store(VariableDecl decl, TypeDef* owner) {
        if (decl.isConst && decl.dimensions.empty() && decl.type.pointers == 0 && !decl.initializer.empty())
            file_.constants[decl.name] = decl.initializer;
        if (owner && !decl.isStatic) owner->fields.push_back(std::move(decl));
        else file_.globals.push_back(std::move(decl));
    }

    bool alias(std::size_t begin, std::size_t end) {
        TypeDef def;
        def.file = file_.path;
        def.line = t_[begin].line;
        if (t_[begin].is("using")) {
            if (begin + 3 >= end || !t_[begin + 2].is("=")) return true;
            def.name = t_[begin + 1].text;
            std::size_t at = begin + 3;
            def.alias = parseType(t_, at, end);
            if (def.alias && at == end) file_.types.push_back(std::move(def));
            return true;
        }
        if (!t_[begin].is("typedef")) return false;
        std::size_t at = begin + 1;
        if (at < end && t_[at].is("struct") && at + 1 < end && t_[at + 1].is("{")) return true;
        def.alias = parseType(t_, at, end);
        if (def.alias && at + 1 == end && t_[at].isIdentifier() && t_[at].text != def.alias->name) {
            def.name = t_[at].text;
            file_.types.push_back(std::move(def));
        }
        return true;
    }

    SourceFile& file_;
    const Tokens& t_;
};

}  // namespace

std::size_t matchClose(const Tokens& t, std::size_t open, std::size_t end) {
    int depth = 0;
    for (std::size_t i = open; i < end; ++i) {
        if (t[i].is("(") || t[i].is("[") || t[i].is("{")) ++depth;
        else if ((t[i].is(")") || t[i].is("]") || t[i].is("}")) && --depth == 0) return i;
    }
    return end;
}

std::optional<TypeRef> parseType(const Tokens& t, std::size_t& at, std::size_t end) {
    TypeRef type;
    auto skipQualifiers = [&] {
        while (at < end && t[at].isIdentifier() && kQualifiers.count(t[at].text)) ++at;
        at = skipAttributes(t, at, end);
    };
    skipQualifiers();
    if (at < end && t[at].is("::")) ++at;
    if (at >= end || !t[at].isIdentifier()) return std::nullopt;

    if (kBuiltinWords.count(t[at].text)) {
        int longs = 0;
        bool isShort = false, isChar = false, isDouble = false;
        for (; at < end && (kBuiltinWords.count(t[at].text) || t[at].is("const")); ++at) {
            longs += t[at].is("long");
            isShort |= t[at].is("short");
            isChar |= t[at].is("char");
            isDouble |= t[at].is("double");
        }
        type.name = isDouble  ? (longs ? "long double" : "double")
                    : isChar  ? "char"
                    : isShort ? "short"
                    : longs > 1 ? "long long"
                    : longs == 1 ? "long"
                                 : "int";
    } else {
        for (;;) {
            type.name = t[at].text;
            type.args.clear();
            ++at;
            if (at < end && t[at].is("<")) {
                const std::size_t close = matchAngle(t, at, end);
                if (close >= end) return std::nullopt;
                type.args = splitCommas(t, at + 1, close);
                at = close + 1;
            }
            if (at + 1 < end && t[at].is("::") && t[at + 1].isIdentifier()) ++at;
            else break;
        }
    }
    for (; at < end; ++at) {
        if (t[at].is("*")) ++type.pointers;
        else if (t[at].is("&") || t[at].is("&&")) type.reference = true;
        else if (!t[at].is("const") && !t[at].is("volatile") && !t[at].is("constexpr")) break;
    }
    return type;
}

SourceFile SourceParser::parse(const std::string& path, const std::string& source) const {
    LexedFile lexed = Lexer().lex(source);
    SourceFile file;
    file.path = path;
    file.lineCount = lexed.lineCount;
    file.constants = std::move(lexed.defines);
    file.ignores = std::move(lexed.ignores);
    file.ignoreFile = lexed.ignoreFile;
    FileParser(file, lexed.tokens).run();
    return file;
}

}  // namespace memscope
