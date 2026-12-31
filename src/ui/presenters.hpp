#pragma once
#include <vector>

#include "analysis/analyzer.hpp"
#include "report/baseline.hpp"
#include "report/verdict.hpp"
#include "ui/terminal.hpp"

namespace memscope {

// Shows static analysis results with animated lines.
class ScanPresenter {
public:
    ScanPresenter(const Terminal& terminal, std::size_t rows) : terminal_(terminal), rows_(rows) {}
    void show(const ScanReport& report, std::optional<std::uint64_t> limit) const;

private:
    void components(const ScanReport& report) const;
    void types(const ScanReport& report) const;
    void findings(const ScanReport& report) const;

    const Terminal& terminal_;
    std::size_t rows_;
};

// Summary, chart and leak origins after monitoring.
class ResultPresenter {
public:
    ResultPresenter(const Terminal& terminal, std::size_t rows, bool details)
        : terminal_(terminal), rows_(rows), details_(details) {}
    void summary(const MonitorResult& result) const;
    void heap(const std::vector<AgentReport>& reports) const;
    void growth(const std::vector<AgentReport>& growth, double seconds) const;
    void comparison(const Comparison& comparison) const;
    void verdict(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict,
                 bool agentExpected) const;

private:
    void errors(const AgentReport& report) const;
    void origins(const AgentReport& report) const;
    void details(const AgentReport& report) const;
    std::string row(Color color, const std::string& value, const std::string& count, const HeapOrigin& origin) const;

    const Terminal& terminal_;
    std::size_t rows_;
    bool details_;
};

}  // namespace memscope
