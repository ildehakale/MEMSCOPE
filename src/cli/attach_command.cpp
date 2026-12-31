#include <chrono>
#include <thread>

#include "cli/commands.hpp"
#include "cli/common.hpp"
#include "core/messages.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace {

class AttachCommand final : public ICommand {
public:
    std::string name() const override { return "attach"; }
    int execute(const std::vector<std::string>& raw) override {
        const Arguments args = parseArguments(raw, merge(kMonitorOptions, {"pid", "name", "wait"}), kMonitorFlags);
        const Terminal terminal(args.has("ascii"));
        const ResultOutput output(args, terminal);
        const auto probe = makeProcessProbe();
        StopSignal::install();
        const Pid pid = locate(args, *probe);
        const std::string label = args.value("name").value_or("pid " + std::to_string(pid));

        AttachedTarget target(*probe, pid, label);
        MonitorResult result;
        {
            const auto view = makeView(args, terminal, wantsDashboard(args, terminal));
            result = MonitorSession(*probe, monitorOptions(args), StopSignal::requested).run(target, *view);
        }
        return output.finish(result, {}, {}, 0, false);
    }

private:
    static Pid locate(const Arguments& args, const IProcessProbe& probe) {
        if (const auto pid = args.number("pid")) {
            const auto value = static_cast<Pid>(*pid);
            if (!probe.read(value))
                throw std::runtime_error(t("cannot read process {} (missing or no permission)", {std::to_string(value)}));
            return value;
        }
        const auto name = args.value("name");
        if (!name) throw UsageError(t("--pid <n> or --name <name> is required"));
        // The service may start later.
        const double wait = args.number("wait").value_or(0);
        for (double waited = 0;; waited += 0.2) {
            for (const Pid pid : probe.findByName(*name))
                if (probe.read(pid)) return pid;
            if (waited >= wait || StopSignal::requested()) throw std::runtime_error(t("process not found: {}", {*name}));
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }
};

}  // namespace

std::unique_ptr<ICommand> makeAttachCommand() { return std::make_unique<AttachCommand>(); }

}  // namespace memscope
