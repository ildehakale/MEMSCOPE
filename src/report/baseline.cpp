#include "report/baseline.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>

#include "core/messages.hpp"

namespace memscope {
namespace {

using Counts = std::map<std::string, int>;

// Multiset difference, so a second identical finding is still new.
void difference(const Counts& before, const Counts& after, Comparison& out) {
    for (const auto& [name, count] : after) {
        const auto old = before.find(name);
        if (count > (old == before.end() ? 0 : old->second)) out.added.push_back(name);
    }
    for (const auto& [name, count] : before) {
        const auto now = after.find(name);
        if (count > (now == after.end() ? 0 : now->second)) out.removed.push_back(name);
    }
}

std::string fileName(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }

// Line numbers move between versions, so they are left out.
Counts leakNames(const JsonValue& report) {
    Counts names;
    for (const auto& process : report["processes"].items())
        for (const auto& origin : process["origins"].items()) {
            if (origin["lost_bytes"].number() <= 0) continue;
            std::string location = fileName(origin["location"].text());
            location = location.substr(0, location.find_last_of(":+"));
            ++names[origin["function"].text() + " (" + location + ")"];
        }
    return names;
}

Counts findingNames(const JsonValue& report) {
    Counts names;
    for (const auto& finding : report["findings"].items())
        ++names[finding["file"].text() + ": " + finding["rule"].text() + " '" + finding["subject"].text() + "'"];
    return names;
}

double heapTotal(const JsonValue& report, const char* key) {
    double total = 0;
    for (const auto& process : report["processes"].items()) total += process[key].number();
    return total;
}

}  // namespace

bool Comparison::regressed() const {
    return !added.empty() || std::any_of(changes.begin(), changes.end(), [](const Change& c) { return c.regression; });
}

Change BaselineComparator::change(std::string name, double before, double after, double noise, bool isBytes) const {
    Change out{std::move(name), before, after, isBytes, false};
    out.regression = after - before > noise && after > before * (1 + tolerance_ / 100);
    return out;
}

Comparison BaselineComparator::compare(const JsonValue& before, const JsonValue& after) const {
    if (before["kind"].text().empty()) throw std::runtime_error(t("the baseline was not written by memscope --json"));
    if (before["kind"].text() != after["kind"].text())
        throw std::runtime_error(t("the baseline is a '{}' report, expected '{}'",
                                   {before["kind"].text(), after["kind"].text()}));
    Comparison out;
    if (after["kind"].text() == "scan") compareScans(before, after, out);
    else compareRuns(before, after, out);
    return out;
}

void BaselineComparator::compareRuns(const JsonValue& before, const JsonValue& after, Comparison& out) const {
    // RSS moves by a few pages from run to run.
    constexpr double kRssNoise = 512 * 1024;
    out.changes.push_back(change(t("Peak memory"), before["peak_rss_bytes"].number(), after["peak_rss_bytes"].number(),
                                 kRssNoise));
    out.changes.push_back(change(t("Leaked"), before["lost_bytes"].number(), after["lost_bytes"].number(), 0));
    if (!before["processes"].items().empty() && !after["processes"].items().empty()) {
        out.changes.push_back(change(t("Heap peak"), heapTotal(before, "heap_peak_bytes"),
                                     heapTotal(after, "heap_peak_bytes"), 4096));
        out.changes.push_back(change(t("Allocations"), heapTotal(before, "allocations"), heapTotal(after, "allocations"),
                                     100, false));
    }
    difference(leakNames(before), leakNames(after), out);
    if (after["leak"].text() == "suspected" && before["leak"].text() != "suspected")
        out.added.push_back(t("memory keeps growing"));
}

void BaselineComparator::compareScans(const JsonValue& before, const JsonValue& after, Comparison& out) const {
    out.changes.push_back(change(t("Estimated total"), before["total"]["total_bytes"].number(),
                                 after["total"]["total_bytes"].number(), 0));
    std::map<std::string, double> known;
    for (const auto& component : before["components"].items())
        known[component["name"].text()] = component["total_bytes"].number();
    for (const auto& component : after["components"].items()) {
        const auto old = known.find(component["name"].text());
        const Change item = change(component["name"].text(), old == known.end() ? 0 : old->second,
                                   component["total_bytes"].number(), 1024);
        if (item.before != item.after && old != known.end()) out.changes.push_back(item);
    }
    difference(findingNames(before), findingNames(after), out);
}

int exitCode(const Verdict& verdict, const std::optional<Comparison>& comparison) {
    if (!comparison) return verdict.exitCode();
    if (verdict.limitExceeded) return kLimitExceeded;
    if (verdict.heapErrors > 0) return kHeapError;
    if (comparison->regressed()) return kRegression;
    return verdict.targetFailed ? kTargetFailed : kOk;
}

}  // namespace memscope
