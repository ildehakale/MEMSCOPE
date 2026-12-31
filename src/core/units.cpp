#include "core/units.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace memscope {

std::string formatBytes(double bytes) {
    static const char* const kUnits[] = {"B", "KB", "MB", "GB", "TB"};
    const bool negative = bytes < 0;
    double value = std::fabs(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, unit == 0 ? "%s%.0f %s" : "%s%.1f %s", negative ? "-" : "",
                  value, kUnits[unit]);
    return buffer;
}

std::optional<std::uint64_t> parseBytes(const std::string& text) {
    if (text.empty() || !std::isdigit(static_cast<unsigned char>(text[0]))) return std::nullopt;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    std::string suffix;
    for (; *end; ++end)
        if (!std::isspace(static_cast<unsigned char>(*end)))
            suffix += static_cast<char>(std::tolower(static_cast<unsigned char>(*end)));

    double factor = 1;
    if (suffix == "k" || suffix == "kb" || suffix == "kib") factor = 1024.0;
    else if (suffix == "m" || suffix == "mb" || suffix == "mib") factor = 1024.0 * 1024;
    else if (suffix == "g" || suffix == "gb" || suffix == "gib") factor = 1024.0 * 1024 * 1024;
    else if (!suffix.empty() && suffix != "b") return std::nullopt;

    const double bytes = value * factor;
    if (!std::isfinite(bytes) || bytes < 1 || bytes > 9e18) return std::nullopt;
    return static_cast<std::uint64_t>(bytes);
}

std::string formatDuration(double seconds) {
    const auto total = static_cast<long long>(seconds);
    char buffer[48];
    if (total >= 3600)
        std::snprintf(buffer, sizeof buffer, "%lld:%02lld:%02lld", total / 3600, total / 60 % 60, total % 60);
    else
        std::snprintf(buffer, sizeof buffer, "%02lld:%02lld", total / 60, total % 60);
    return buffer;
}

}  // namespace memscope
