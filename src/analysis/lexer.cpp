#include <algorithm>
#include <array>
#include <cctype>

#include "analysis/token.hpp"

namespace memscope {
namespace {

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

class Scanner {
public:
    explicit Scanner(const std::string& source) : src_(source) {}

    LexedFile run() {
        bool lineStart = true;
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == '\n') {
                ++line_;
                ++pos_;
                lineStart = true;
            } else if (std::isspace(static_cast<unsigned char>(c)) || c == '\\') {
                ++pos_;
            } else if (skipComment()) {
                continue;
            } else if (c == '#' && lineStart) {
                directive();
            } else {
                lineStart = false;
                token();
            }
        }
        out_.lineCount = src_.empty() || src_.back() == '\n' ? line_ - 1 : line_;
        return std::move(out_);
    }

private:
    char peek(std::size_t ahead = 0) const { return pos_ + ahead < src_.size() ? src_[pos_ + ahead] : '\0'; }

    void advance() {
        if (src_[pos_] == '\n') ++line_;
        ++pos_;
    }

    bool skipComment() {
        if (peek() != '/') return false;
        if (peek(1) == '/') {
            const std::size_t begin = pos_;
            const int line = line_;
            while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
            readMarker(src_.substr(begin, pos_ - begin), line);
            return true;
        }
        if (peek(1) != '*') return false;
        const std::size_t begin = pos_;
        pos_ += 2;
        while (pos_ < src_.size() && !(peek() == '*' && peek(1) == '/')) advance();
        readMarker(src_.substr(begin, pos_ - begin), line_);
        pos_ = std::min(pos_ + 2, src_.size());
        return true;
    }

    // "memscope-ignore[: rule]" and "memscope-ignore-file"
    void readMarker(const std::string& comment, int line) {
        static const std::string kMarker = "memscope-ignore";
        const std::size_t found = comment.find(kMarker);
        if (found == std::string::npos) return;
        std::size_t at = found + kMarker.size();
        if (comment.compare(at, 5, "-file") == 0) {
            out_.ignoreFile = true;
            return;
        }
        std::string rule;
        if (at < comment.size() && comment[at] == ':')
            for (++at; at < comment.size(); ++at) {
                if (isIdentChar(comment[at]) || comment[at] == '-') rule += comment[at];
                else if (!rule.empty()) break;
            }
        out_.ignores[line] = rule;
    }

    // Reads a directive including line continuations.
    std::string directiveText() {
        std::string text;
        while (pos_ < src_.size() && src_[pos_] != '\n') {
            if (src_[pos_] == '\\' && (peek(1) == '\n' || (peek(1) == '\r' && peek(2) == '\n'))) {
                while (src_[pos_] != '\n') ++pos_;
                advance();
                text += ' ';
            } else if (skipComment()) {
                text += ' ';
            } else {
                text += src_[pos_++];
            }
        }
        return text;
    }

    static std::string takeWord(const std::string& text, std::size_t& at) {
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
        const std::size_t begin = at;
        while (at < text.size() && isIdentChar(text[at])) ++at;
        return text.substr(begin, at - begin);
    }

    void directive() {
        ++pos_;
        const std::string text = directiveText();
        std::size_t at = 0;
        const std::string name = takeWord(text, at);
        if (name == "define") {
            const std::string macro = takeWord(text, at);
            if (!macro.empty() && at < text.size() && text[at] != '(') {
                Tokens body = Lexer().lex(text.substr(at)).tokens;
                if (!body.empty()) out_.defines[macro] = std::move(body);
            }
        } else if (name == "if" && takeWord(text, at) == "0") {
            skipBranch();
        } else if (name == "else" || name == "elif") {
            // Only the first conditional branch is read.
            skipToEndif();
        }
    }

    // Returns the next directive name in a skipped region.
    std::string nextSkippedDirective() {
        while (pos_ < src_.size()) {
            while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
            if (pos_ >= src_.size()) break;
            advance();
            while (peek() == ' ' || peek() == '\t') ++pos_;
            if (peek() != '#') continue;
            ++pos_;
            const std::string text = directiveText();
            std::size_t at = 0;
            return takeWord(text, at);
        }
        return {};
    }

    void skipUntil(bool stopAtElse) {
        for (int depth = 0;;) {
            const std::string name = nextSkippedDirective();
            if (name.empty() && pos_ >= src_.size()) return;
            if (name == "if" || name == "ifdef" || name == "ifndef") ++depth;
            else if (name == "endif" && depth-- == 0) return;
            else if (stopAtElse && depth == 0 && (name == "else" || name == "elif")) return;
        }
    }
    void skipBranch() { skipUntil(true); }
    void skipToEndif() { skipUntil(false); }

    void token() {
        const char c = peek();
        if (isIdentStart(c)) identifier();
        else if (isDigit(c) || (c == '.' && isDigit(peek(1)))) number();
        else if (c == '"' || c == '\'') quoted(c);
        else punct();
    }

    void push(TokenKind kind, std::string text, int line) {
        out_.tokens.push_back({kind, std::move(text), line});
    }

    void identifier() {
        const std::size_t begin = pos_;
        while (isIdentChar(peek())) ++pos_;
        std::string text = src_.substr(begin, pos_ - begin);
        if (peek() == '"' && !text.empty() && text.back() == 'R' && text.size() <= 3) return rawString();
        const bool prefix = text == "L" || text == "u" || text == "U" || text == "u8";
        if (prefix && (peek() == '"' || peek() == '\'')) return quoted(peek());
        push(TokenKind::Identifier, std::move(text), line_);
    }

    void number() {
        std::string text;
        while (isIdentChar(peek()) || peek() == '.' || (peek() == '\'' && isIdentChar(peek(1))) ||
               ((peek() == '+' || peek() == '-') && !text.empty() && (text.back() == 'e' || text.back() == 'E') &&
                text.rfind("0x", 0) != 0)) {
            if (peek() != '\'') text += peek();
            ++pos_;
        }
        push(TokenKind::Number, std::move(text), line_);
    }

    void quoted(char quote) {
        const int line = line_;
        std::string text;
        ++pos_;
        while (pos_ < src_.size() && src_[pos_] != quote && src_[pos_] != '\n') {
            if (src_[pos_] == '\\' && pos_ + 1 < src_.size()) advance();
            text += src_[pos_];
            advance();
        }
        if (peek() == quote) ++pos_;
        push(TokenKind::String, std::move(text), line);
    }

    void rawString() {
        const int line = line_;
        ++pos_;
        std::string close = ")";
        while (pos_ < src_.size() && src_[pos_] != '(') close += src_[pos_++];
        close += '"';
        const std::size_t end = src_.find(close, pos_);
        const std::size_t stop = end == std::string::npos ? src_.size() : end + close.size();
        while (pos_ < stop) advance();
        push(TokenKind::String, "", line);
    }

    void punct() {
        static const std::array<const char*, 18> kPairs = {"::", "->", "==", "!=", "<=", ">=", "&&", "||", "+=",
                                                           "-=", "*=", "/=", "%=", "|=", "&=", "^=", "++", "--"};
        const std::string two = src_.substr(pos_, 2);
        const bool pair = std::any_of(kPairs.begin(), kPairs.end(), [&](const char* p) { return two == p; });
        const std::string text = pair ? two : two.substr(0, 1);
        pos_ += text.size();
        push(TokenKind::Punct, text, line_);
    }

    const std::string& src_;
    std::size_t pos_ = 0;
    int line_ = 1;
    LexedFile out_;
};

}  // namespace

LexedFile Lexer::lex(const std::string& source) const { return Scanner(source).run(); }

}  // namespace memscope
