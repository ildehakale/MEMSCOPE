#pragma once
#include <sstream>
#include <string>

namespace memscope {

// Small JSON writer that handles commas itself.
class JsonWriter {
public:
    JsonWriter& open(char bracket);
    JsonWriter& close(char bracket);
    JsonWriter& key(const char* name);
    void text(const std::string& value);
    void boolean(bool value) { number(value ? "true" : "false"); }
    template <class T>
    void number(T value) {
        separate();
        out_ << value;
    }
    std::string str() const { return out_.str() + "\n"; }

private:
    void separate();
    std::ostringstream out_;
    bool first_ = true;
};

}  // namespace memscope
