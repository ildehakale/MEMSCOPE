#pragma once
#include <map>
#include <string>
#include <vector>

namespace memscope {

enum class TokenKind { Identifier, Number, String, Punct };

struct Token {
    TokenKind kind = TokenKind::Punct;
    std::string text;
    int line = 0;

    bool is(const char* value) const { return kind != TokenKind::String && text == value; }
    bool isIdentifier() const { return kind == TokenKind::Identifier; }
};

using Tokens = std::vector<Token>;

struct LexedFile {
    Tokens tokens;
    std::map<std::string, Tokens> defines;  // #defines without parameters
    std::map<int, std::string> ignores;     // line -> rule, empty = all
    bool ignoreFile = false;
    int lineCount = 0;
};

// Tokenizes C/C++ text; strips comments and directives.
class Lexer {
public:
    LexedFile lex(const std::string& source) const;
};

}  // namespace memscope
