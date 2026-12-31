#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "report/json_value.hpp"
#include "report/verdict.hpp"

namespace memscope {

struct Change {
    std::string name;
    double before = 0;
    double after = 0;
    bool isBytes = true;
    bool regression = false;

    // Growth in percent; a rise from zero counts as 100.
    double percent() const { return before > 0 ? (after - before) / before * 100 : after > 0 ? 100 : 0; }
};

struct Comparison {
    std::vector<Change> changes;
    std::vector<std::string> added;    // new leaks or findings
    std::vector<std::string> removed;  // fixed ones

    bool regressed() const;
};

// Compares two reports written with --json.
class BaselineComparator {
public:
    explicit BaselineComparator(double tolerancePercent) : tolerance_(tolerancePercent) {}
    // Throws when the reports are of different kinds.
    Comparison compare(const JsonValue& before, const JsonValue& after) const;

private:
    Change change(std::string name, double before, double after, double noise, bool isBytes = true) const;
    void compareRuns(const JsonValue& before, const JsonValue& after, Comparison& out) const;
    void compareScans(const JsonValue& before, const JsonValue& after, Comparison& out) const;

    double tolerance_;
};

// Final exit code. With a baseline only new problems count.
int exitCode(const Verdict& verdict, const std::optional<Comparison>& comparison);

}  // namespace memscope
