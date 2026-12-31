#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace memscope {

struct SourceText {
    std::string path;
    std::string content;
};

// Provides the sources to analyze.
class ISourceReader {
public:
    virtual ~ISourceReader() = default;
    virtual std::vector<SourceText> read() const = 0;
};

// A file or a whole repository.
class PathSourceReader final : public ISourceReader {
public:
    PathSourceReader(std::filesystem::path root, std::vector<std::string> excludes);
    std::vector<SourceText> read() const override;

private:
    bool excluded(const std::filesystem::path& relative) const;
    std::filesystem::path root_;
    std::vector<std::string> excludes_;
};

// "scan -": the snippet comes from stdin.
class StdinSourceReader final : public ISourceReader {
public:
    std::vector<SourceText> read() const override;
};

}  // namespace memscope
