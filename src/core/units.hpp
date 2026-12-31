#pragma once
#include <cstdint>
#include <optional>
#include <string>

namespace memscope {

// 1536 -> "1.5 KB"
std::string formatBytes(double bytes);
// "64MB", "1.5g", "4096" -> byte
std::optional<std::uint64_t> parseBytes(const std::string& text);
// 75 -> "01:15"
std::string formatDuration(double seconds);

}  // namespace memscope
