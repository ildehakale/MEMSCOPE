#include "report/json_value.hpp"

#include <cctype>
#include <cstdlib>
#include <stdexcept>

#include "core/messages.hpp"

namespace memscope {

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    JsonValue run() {
        JsonValue value = parse(0);
        skipSpace();
        if (at_ != text_.size()) fail();
        return value;
    }

private:
    static constexpr int kMaxDepth = 64;

    [[noreturn]] void fail() const { throw std::runtime_error(t("invalid JSON at byte {}", {std::to_string(at_)})); }

    void skipSpace() {
        while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_]))) ++at_;
    }
    bool accept(char c) {
        skipSpace();
        if (at_ >= text_.size() || text_[at_] != c) return false;
        ++at_;
        return true;
    }
    void expect(char c) {
        if (!accept(c)) fail();
    }

    JsonValue parse(int depth) {
        if (depth > kMaxDepth) fail();
        skipSpace();
        if (at_ >= text_.size()) fail();
        JsonValue value;
        if (accept('{')) {
            if (accept('}')) return value;
            do {
                skipSpace();
                std::string key = string();
                expect(':');
                value.members_[std::move(key)] = parse(depth + 1);
            } while (accept(','));
            expect('}');
        } else if (accept('[')) {
            if (accept(']')) return value;
            do value.items_.push_back(parse(depth + 1));
            while (accept(','));
            expect(']');
        } else if (text_[at_] == '"') {
            value.text_ = string();
        } else if (std::isalpha(static_cast<unsigned char>(text_[at_]))) {
            const std::size_t begin = at_;
            while (at_ < text_.size() && std::isalpha(static_cast<unsigned char>(text_[at_]))) ++at_;
            value.text_ = text_.substr(begin, at_ - begin);
            if (value.text_ != "true" && value.text_ != "false" && value.text_ != "null") fail();
            value.number_ = value.text_ == "true";
        } else {
            char* end = nullptr;
            value.number_ = std::strtod(text_.c_str() + at_, &end);
            const auto next = static_cast<std::size_t>(end - text_.c_str());
            if (next == at_) fail();
            at_ = next;
        }
        return value;
    }

    std::string string() {
        if (at_ >= text_.size() || text_[at_] != '"') fail();
        std::string out;
        for (++at_; at_ < text_.size() && text_[at_] != '"'; ++at_) {
            if (text_[at_] != '\\') {
                out += text_[at_];
                continue;
            }
            if (++at_ >= text_.size()) fail();
            switch (text_[at_]) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': out += unicode(); break;
                default: out += text_[at_];
            }
        }
        expect('"');
        return out;
    }

    // Our own files only escape control characters this way.
    std::string unicode() {
        if (at_ + 4 >= text_.size()) fail();
        const long code = std::strtol(text_.substr(at_ + 1, 4).c_str(), nullptr, 16);
        at_ += 4;
        if (code < 0x80) return {static_cast<char>(code)};
        if (code < 0x800) return {static_cast<char>(0xC0 | (code >> 6)), static_cast<char>(0x80 | (code & 0x3F))};
        return {static_cast<char>(0xE0 | (code >> 12)), static_cast<char>(0x80 | ((code >> 6) & 0x3F)),
                static_cast<char>(0x80 | (code & 0x3F))};
    }

    const std::string& text_;
    std::size_t at_ = 0;
};

JsonValue JsonValue::parse(const std::string& text) { return JsonParser(text).run(); }

const JsonValue& JsonValue::operator[](const std::string& key) const {
    static const JsonValue empty;
    const auto found = members_.find(key);
    return found == members_.end() ? empty : found->second;
}

}  // namespace memscope
