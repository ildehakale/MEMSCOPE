#pragma once
#include <map>
#include <string>
#include <vector>

namespace memscope {

// Read-only JSON tree; missing keys yield an empty value.
class JsonValue {
public:
    // Throws std::runtime_error on malformed input.
    static JsonValue parse(const std::string& text);

    const JsonValue& operator[](const std::string& key) const;
    bool has(const std::string& key) const { return members_.count(key) != 0; }
    const std::vector<JsonValue>& items() const { return items_; }
    const std::string& text() const { return text_; }
    double number() const { return number_; }

private:
    friend class JsonParser;
    std::map<std::string, JsonValue> members_;
    std::vector<JsonValue> items_;
    std::string text_;
    double number_ = 0;
};

}  // namespace memscope
