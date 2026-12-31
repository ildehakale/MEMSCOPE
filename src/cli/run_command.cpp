#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>

#include "cli/commands.hpp"
#include "cli/common.hpp"
#include "core/messages.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

void configureAgent(const Arguments& args, const fs::path& directory, LaunchSpec& spec) {
    spec.environment.emplace_back("MEMSCOPE_REPORT_DIR", directory.string());
    if (const auto interval = args.bytes("sample")) spec.environment.emplace_back("MEMSCOPE_SAMPLE", std::to_string(*interval));
    if (args.has("guard")) spec.environment.emplace_back("MEMSCOPE_GUARD", "1");
#ifdef __linux__
    if (const auto agent = findAgent()) {
        const char* existing = std::getenv("LD_PRELOAD");
        const std::string rest = existing && *existing ? std::string(":") + existing : "";
        spec.environment.emplace_back("LD_PRELOAD", agent->string() + rest);
    } else {
        std::cerr << t("warning: libmemscope_agent.so not found, only the memory trend will be analyzed") << "\n";
    }
#endif
}

void showLastLines(const Terminal& terminal, const std::string& file) {
    std::ifstream log(file);
    std::vector<std::string> lines;
    for (std::string line; std::getline(log, line);) {
        lines.push_back(line);
        if (lines.size() > 10) lines.erase(lines.begin());
    }
    if (!lines.empty()) terminal.write("\n " + terminal.paint(Color::Dim, t("program output (last lines)")) + "\n");
    for (const auto& line : lines) terminal.write("   " + line + "\n");
}

class RunCommand final : public ICommand {
public:
    std::string name() const override { return "run"; }
    int execute(const std::vector<std::string>& raw) override {
        const Arguments args = parseArguments(raw, merge(kMonitorOptions, {"log", "sample"}),
                                              merge(kMonitorFlags, {"no-agent", "kill-on-limit", "guard"}));
        if (args.command().empty() || !args.positional().empty())
            throw UsageError(t("usage: memscope run [options] -- <command> [arguments]"));
        return monitorCommand(args, args.command(), joined(args.command()));
    }
};

}  // namespace

int monitorCommand(const Arguments& args, const std::vector<std::string>& command, const std::string& label) {
    const Terminal terminal(args.has("ascii"));
    const ResultOutput output(args, terminal);
    const TempDirectory workspace;
    const bool dashboard = wantsDashboard(args, terminal);
    const bool useAgent = !args.has("no-agent");

    LaunchSpec spec;
    spec.command = command;
    // Keep program output from breaking the dashboard.
    if (dashboard || jsonOnly(args)) spec.outputFile = (workspace.path() / "output.log").string();
    if (const auto log = args.value("log")) spec.outputFile = *log;
    if (useAgent) configureAgent(args, workspace.path(), spec);

    MonitorOptions options = monitorOptions(args);
    options.killOnLimit = args.has("kill-on-limit");
    if (!options.limit) options.limit = containerMemoryLimit();

    StopSignal::install();
    const auto probe = makeProcessProbe();
    LaunchedTarget target(makeProcessLauncher()->launch(spec), label);
    SnapshotRecorder recorder(workspace.path());
    MonitorResult result;
    {
        const auto view = makeView(args, terminal, dashboard);
        SampleHook recording(*view, [&](const MonitorState& state) {
            if (useAgent) recorder.tick(state.now);
        });
        result = MonitorSession(*probe, options, StopSignal::requested).run(target, recording);
    }

    if (dashboard && !args.value("log")) showLastLines(terminal, spec.outputFile);
    const auto reports = loadReports(workspace.path(), args);
    // A finished program has exact leaks; growth matters for the rest.
    const bool finished = std::any_of(reports.begin(), reports.end(), [](const auto& r) { return r.final; });
    std::vector<AgentReport> growth;
    if (!finished || result.state.trend.kind == TrendKind::Growing) growth = prepare(growthReports(recorder.growth()), args);
    return output.finish(result, reports, growth, recorder.span(), useAgent);
}

std::unique_ptr<ICommand> makeRunCommand() { return std::make_unique<RunCommand>(); }

}  // namespace memscope
