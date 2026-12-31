#include "cli/config_file.hpp"

#include <fstream>

#include "cli/arguments.hpp"
#include "core/messages.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

std::string trim(const std::string& text) {
    const auto begin = text.find_first_not_of(" \t\r");
    if (begin == std::string::npos) return {};
    return text.substr(begin, text.find_last_not_of(" \t\r") - begin + 1);
}

}  // namespace

std::multimap<std::string, std::string> readConfigFile(const fs::path& path) {
    std::ifstream file(path);
    if (!file) throw UsageError(t("cannot read {}", {path.string()}));
    std::multimap<std::string, std::string> values;
    int number = 0;
    for (std::string line; std::getline(file, line);) {
        ++number;
        line = trim(line.substr(0, line.find('#')));
        if (line.empty()) continue;
        const auto equals = line.find('=');
        const std::string key = trim(line.substr(0, equals));
        if (equals == std::string::npos || key.empty())
            throw UsageError(t("{}:{}: expected 'option = value'", {path.string(), std::to_string(number)}));
        values.emplace(key, trim(line.substr(equals + 1)));
    }
    return values;
}

fs::path findConfigFile(fs::path start) {
    std::error_code ec;
    start = fs::absolute(start, ec);
    for (;; start = start.parent_path()) {
        if (fs::is_regular_file(start / ".memscope", ec)) return start / ".memscope";
        if (!start.has_relative_path()) return {};
    }
}

}  // namespace memscope
