#pragma once
#include <filesystem>
#include <map>
#include <string>

namespace memscope {

// Lines of "option = value"; '#' starts a comment.
std::multimap<std::string, std::string> readConfigFile(const std::filesystem::path& path);
// The nearest .memscope file, from `start` up to the file system root.
std::filesystem::path findConfigFile(std::filesystem::path start);

}  // namespace memscope
