#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace memscope {

struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Parses "--name value", "--name=value" and "-- command".
class Arguments {
public:
    Arguments(const std::vector<std::string>& raw, const std::set<std::string>& options,
              const std::set<std::string>& flags);

    // Fills in options that were not given on the command line.
    void addDefaults(const std::multimap<std::string, std::string>& defaults, const std::set<std::string>& options,
                     const std::set<std::string>& flags);

    bool has(const std::string& flag) const { return values_.count(flag) != 0; }
    std::optional<std::string> value(const std::string& name) const;
    std::vector<std::string> all(const std::string& name) const;
    std::optional<double> number(const std::string& name) const;       // > 0
    std::optional<std::uint64_t> bytes(const std::string& name) const;
    const std::vector<std::string>& positional() const { return positional_; }
    const std::vector<std::string>& command() const { return command_; }

private:
    std::multimap<std::string, std::string> values_;
    std::vector<std::string> positional_;
    std::vector<std::string> command_;
};

}  // namespace memscope
