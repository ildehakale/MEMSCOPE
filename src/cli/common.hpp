#pragma once
#include <filesystem>
#include <optional>

#include "cli/arguments.hpp"
#include "monitor/session.hpp"
#include "report/baseline.hpp"
#include "report/heap_growth.hpp"
#include "report/verdict.hpp"
#include "ui/monitor_views.hpp"

namespace memscope {

using Names = std::set<std::string>;
Names merge(Names a, const Names& b);

// Options shared by the commands that watch a process.
extern const Names kMonitorOptions;
extern const Names kMonitorFlags;

// Parses the command line, then fills gaps from the .memscope file near `start`.
Arguments parseArguments(const std::vector<std::string>& raw, const Names& options, const Names& flags,
                         const std::filesystem::path& start = ".");

std::size_t topRows(const Arguments& args);
// With JSON on "-", nothing else goes to stdout.
bool jsonOnly(const Arguments& args);
bool wantsDashboard(const Arguments& args, const Terminal& terminal);
std::string joined(const std::vector<std::string>& command);

MonitorOptions monitorOptions(const Arguments& args);
std::unique_ptr<IMonitorView> makeView(const Arguments& args, const Terminal& terminal, bool dashboard);

// Reads, symbolizes and filters the agent's reports.
std::vector<AgentReport> loadReports(const std::filesystem::path& directory, const Arguments& args);
std::vector<AgentReport> prepare(std::vector<AgentReport> reports, const Arguments& args);
std::optional<std::filesystem::path> findAgent();

// The report named by --baseline, if any.
class BaselineCheck {
public:
    // Fails early, before a long run.
    explicit BaselineCheck(const Arguments& args);
    std::optional<Comparison> compare(const std::string& json) const;

private:
    std::optional<JsonValue> before_;
    double tolerance_;
};

// Shows the result and writes every requested report.
class ResultOutput {
public:
    ResultOutput(const Arguments& args, const Terminal& terminal);
    // Returns the exit code.
    int finish(MonitorResult result, const std::vector<AgentReport>& reports, const std::vector<AgentReport>& growth,
               double growthSeconds, bool agentExpected) const;
    // Same for reports without a watched process.
    int finish(const std::vector<AgentReport>& reports) const;

private:
    void write(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict,
               const std::string& json) const;

    const Arguments& args_;
    const Terminal& terminal_;
    BaselineCheck baseline_;
    std::string metric_;
};

// Runs a program with the agent and watches it to the end.
int monitorCommand(const Arguments& args, const std::vector<std::string>& command, const std::string& label);

}  // namespace memscope
