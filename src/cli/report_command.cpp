#include "cli/commands.hpp"
#include "cli/common.hpp"
#include "core/messages.hpp"

namespace memscope {
namespace {

// Reads reports left by an agent running in a service.
class ReportCommand final : public ICommand {
public:
    std::string name() const override { return "report"; }
    int execute(const std::vector<std::string>& raw) override {
        const Arguments args = parseArguments(
            raw, {"json", "top", "ignore", "baseline", "tolerance", "html", "folded", "metric"}, {"ascii", "details"});
        if (args.positional().size() != 1) throw UsageError(t("usage: memscope report <report folder>"));
        const Terminal terminal(args.has("ascii"));
        const ResultOutput output(args, terminal);
        const auto reports = loadReports(args.positional()[0], args);
        if (reports.empty()) throw std::runtime_error(t("no reports found in {}", {args.positional()[0]}));
        return output.finish(reports);
    }
};

}  // namespace

std::unique_ptr<ICommand> makeReportCommand() { return std::make_unique<ReportCommand>(); }

}  // namespace memscope
