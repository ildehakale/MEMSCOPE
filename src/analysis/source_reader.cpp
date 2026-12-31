#include "analysis/source_reader.hpp"
#include "core/messages.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace memscope {
namespace fs = std::filesystem;
namespace {

constexpr std::uintmax_t kMaxFileSize = 8 * 1024 * 1024;

bool isSource(const fs::path& path) {
    static const std::set<std::string> kExtensions = {".c",   ".cc", ".cpp", ".cxx", ".h",  ".hh",
                                                      ".hpp", ".hxx", ".ipp", ".inl", ".tpp"};
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return kExtensions.count(ext) != 0;
}

bool isGeneratedDirectory(const std::string& name) {
    static const std::set<std::string> kNames = {"build", "out", "node_modules", "CMakeFiles", "_deps"};
    return kNames.count(name) != 0 || name.rfind("cmake-build", 0) == 0 || (name.size() > 1 && name[0] == '.');
}

std::string readFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

}  // namespace

PathSourceReader::PathSourceReader(fs::path root, std::vector<std::string> excludes)
    : root_(std::move(root)), excludes_(std::move(excludes)) {}

bool PathSourceReader::excluded(const fs::path& relative) const {
    const std::string text = relative.generic_string();
    return std::any_of(excludes_.begin(), excludes_.end(),
                       [&](const std::string& e) { return text.find(e) != std::string::npos; });
}

std::vector<SourceText> PathSourceReader::read() const {
    if (!fs::exists(root_)) throw std::runtime_error(t("path not found: {}", {root_.string()}));
    if (fs::is_regular_file(root_)) return {{root_.filename().string(), readFile(root_)}};

    std::vector<SourceText> out;
    std::error_code ec;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const fs::path relative = it->path().lexically_relative(root_);
        std::error_code local;
        if (it->is_directory(local)) {
            if (isGeneratedDirectory(it->path().filename().string()) || excluded(relative))
                it.disable_recursion_pending();
        } else if (it->is_regular_file(local) && isSource(it->path()) && !excluded(relative) &&
                   it->file_size(local) <= kMaxFileSize) {
            out.push_back({relative.generic_string(), readFile(it->path())});
        }
    }
    if (ec) throw std::runtime_error(t("cannot read folder: {}", {ec.message()}));
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    return out;
}

std::vector<SourceText> StdinSourceReader::read() const {
    return {{"<stdin>", {std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()}}};
}

}  // namespace memscope
