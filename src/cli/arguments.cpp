#include "cli/arguments.hpp"

#include <cmath>
#include <cstdlib>

#include "core/messages.hpp"
#include "core/units.hpp"

namespace memscope {

Arguments::Arguments(const std::vector<std::string>& raw, const std::set<std::string>& options,
                     const std::set<std::string>& flags) {
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const std::string& arg = raw[i];
        if (arg == "--") {
            command_.assign(raw.begin() + static_cast<std::ptrdiff_t>(i) + 1, raw.end());
            return;
        }
        if (arg.rfind("--", 0) != 0) {
            positional_.push_back(arg);
            continue;
        }
        const auto equals = arg.find('=');
        const std::string name = arg.substr(2, equals == std::string::npos ? equals : equals - 2);
        if (flags.count(name) && equals == std::string::npos) {
            values_.emplace(name, "");
        } else if (!options.count(name)) {
            throw UsageError(t("unknown option: {}", {arg}));
        } else if (equals != std::string::npos) {
            values_.emplace(name, arg.substr(equals + 1));
        } else if (i + 1 < raw.size()) {
            values_.emplace(name, raw[++i]);
        } else {
            throw UsageError(t("--{} needs a value", {name}));
        }
    }
}

void Arguments::addDefaults(const std::multimap<std::string, std::string>& defaults,
                            const std::set<std::string>& options, const std::set<std::string>& flags) {
    // Lists add up; for the rest the command line wins.
    static const std::set<std::string> kLists = {"exclude", "ignore", "disable"};
    std::multimap<std::string, std::string> extra;
    for (const auto& [name, value] : defaults) {
        if (!kLists.count(name) && values_.count(name)) continue;
        if (flags.count(name)) {
            if (value == "true" || value == "yes" || value == "1") extra.emplace(name, "");
        } else if (options.count(name)) {
            extra.emplace(name, value);
        }
    }
    values_.insert(extra.begin(), extra.end());
}

std::optional<std::string> Arguments::value(const std::string& name) const {
    const auto range = values_.equal_range(name);
    if (range.first == range.second) return std::nullopt;
    return std::prev(range.second)->second;
}

std::vector<std::string> Arguments::all(const std::string& name) const {
    std::vector<std::string> out;
    const auto range = values_.equal_range(name);
    for (auto it = range.first; it != range.second; ++it) out.push_back(it->second);
    return out;
}

std::optional<double> Arguments::number(const std::string& name) const {
    const auto text = value(name);
    if (!text) return std::nullopt;
    char* end = nullptr;
    const double result = std::strtod(text->c_str(), &end);
    if (text->empty() || *end || !std::isfinite(result) || result <= 0)
        throw UsageError(t("--{} must be a positive number: {}", {name, *text}));
    return result;
}

std::optional<std::uint64_t> Arguments::bytes(const std::string& name) const {
    const auto text = value(name);
    if (!text) return std::nullopt;
    const auto result = parseBytes(*text);
    if (!result) throw UsageError(t("--{}: invalid size: {} (example: 64MB)", {name, *text}));
    return result;
}

}  // namespace memscope
