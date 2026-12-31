#include <chrono>
#include <thread>

#include "cli/commands.hpp"
#include "cli/common.hpp"
#include "core/messages.hpp"
#include "platform/system.hpp"
#include "ui/presenters.hpp"

namespace memscope {
namespace {

// Shows which code gained live memory between two agent snapshots.
class GrowthCommand final : public ICommand {
public:
    std::string name() const override { return "growth"; }
    int execute(const std::vector<std::string>& raw) override {
        const Arguments args = parseArguments(raw, {"duration", "limit", "top", "ignore"}, {"ascii"});
        const auto& folders = args.positional();
        if (folders.empty() || folders.size() > 2)
            throw UsageError(t("usage: memscope growth <report folder> [later copy of the folder]"));

        const auto before = read(folders.front());
        double seconds = 0;
        if (folders.size() == 1) {
            seconds = wait(args.number("duration").value_or(30));
        }
        const auto growth = prepare(growthReports(compareSnapshots(before, read(folders.back()))), args);
        ResultPresenter(Terminal(args.has("ascii")), topRows(args), false).growth(growth, seconds);

        std::uint64_t total = 0;
        for (const auto& site : growth.front().sites) total += site.liveBytes;
        if (total == 0) Terminal(args.has("ascii")).write("\n " + t("No allocation site grew.") + "\n\n");
        const auto limit = args.bytes("limit");
        return limit && total > *limit ? kLimitExceeded : kOk;
    }

private:
    static std::vector<AgentReport> read(const std::string& folder) {
        auto reports = readAgentReports(folder);
        if (reports.empty()) throw std::runtime_error(t("no reports found in {}", {folder}));
        return reports;
    }

    // Returns the time actually waited; Ctrl+C ends it early.
    static double wait(double seconds) {
        StopSignal::install();
        const auto start = std::chrono::steady_clock::now();
        double passed = 0;
        while (passed < seconds && !StopSignal::requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            passed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        }
        return passed;
    }
};

}  // namespace

std::unique_ptr<ICommand> makeGrowthCommand() { return std::make_unique<GrowthCommand>(); }

}  // namespace memscope
