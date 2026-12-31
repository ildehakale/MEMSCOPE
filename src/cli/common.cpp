#include "cli/common.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "cli/config_file.hpp"
#include "core/messages.hpp"
#include "platform/system.hpp"
#include "report/json.hpp"
#include "report/profile_export.hpp"
#include "ui/presenters.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

// A config file may come with foreign code, so it cannot name files to write.
const Names kConfigOptions = {"limit",    "interval", "duration", "top",  "log-every", "ignore", "sample",
                              "tolerance", "depth",   "exclude",  "lang", "disable",   "std",    "metric"};
const Names kConfigFlags = {"headless", "ascii", "strict", "guard", "details", "kill-on-limit", "no-agent"};

void applyLanguage(const std::string& name) {
    if (name != "en" && name != "tr") throw UsageError(t("--lang must be en or tr: {}", {name}));
    setLanguage(name == "tr" ? Language::Turkish : Language::English);
}

std::string readFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error(t("cannot read {}", {path}));
    return {std::istreambuf_iterator<char>(file), {}};
}

}  // namespace

const Names kMonitorOptions = {"limit",  "interval", "duration", "json",   "top",    "log-every", "ignore",
                               "baseline", "tolerance", "html",  "folded", "metric"};
const Names kMonitorFlags = {"headless", "ascii", "details"};

Names merge(Names a, const Names& b) {
    a.insert(b.begin(), b.end());
    return a;
}

Arguments parseArguments(const std::vector<std::string>& raw, const Names& options, const Names& flags,
                         const fs::path& start) {
    Arguments args(raw, merge(options, {"config", "lang"}), merge(flags, {"no-config"}));
    if (const auto lang = args.value("lang")) applyLanguage(*lang);
    const auto given = args.value("config");
    const fs::path path = given ? fs::path(*given) : args.has("no-config") ? fs::path() : findConfigFile(start);
    if (path.empty()) return args;

    const auto defaults = readConfigFile(path);
    for (const auto& [name, value] : defaults) {
        if (kConfigOptions.count(name) || kConfigFlags.count(name)) continue;
        throw UsageError(t("{}: unknown option '{}'", {path.string(), name}));
    }
    args.addDefaults(defaults, merge(options, {"lang"}), flags);
    if (const auto lang = args.value("lang")) applyLanguage(*lang);
    return args;
}

std::size_t topRows(const Arguments& args) { return static_cast<std::size_t>(std::max(args.number("top").value_or(10), 1.0)); }

bool jsonOnly(const Arguments& args) { return args.value("json") == "-"; }

bool wantsDashboard(const Arguments& args, const Terminal& terminal) {
    return terminal.interactive() && !args.has("headless") && !jsonOnly(args);
}

std::string joined(const std::vector<std::string>& command) {
    std::string out;
    for (const auto& arg : command) out += (out.empty() ? "" : " ") + arg;
    return out;
}

MonitorOptions monitorOptions(const Arguments& args) {
    MonitorOptions options;
    options.interval = std::max(args.number("interval").value_or(100), 5.0) / 1000;
    options.limit = args.bytes("limit");
    options.duration = args.number("duration");
    return options;
}

std::unique_ptr<IMonitorView> makeView(const Arguments& args, const Terminal& terminal, bool dashboard) {
    if (jsonOnly(args)) return std::make_unique<SilentView>();
    if (dashboard) return std::make_unique<LiveDashboard>(terminal);
    return std::make_unique<PlainLogView>(terminal, args.number("log-every").value_or(1));
}

std::vector<AgentReport> prepare(std::vector<AgentReport> reports, const Arguments& args) {
    makeSymbolizer()->resolve(reports);
    applyIgnores(reports, args.all("ignore"));
    return reports;
}

std::vector<AgentReport> loadReports(const fs::path& directory, const Arguments& args) {
    return prepare(readAgentReports(directory), args);
}

std::optional<fs::path> findAgent() {
#if defined(_WIN32)
    const char* const file = "memscope_agent.lib";
#elif defined(__APPLE__)
    const char* const file = "libmemscope_agent.dylib";
#else
    const char* const file = "libmemscope_agent.so";
#endif
    std::vector<fs::path> candidates;
    if (const char* custom = std::getenv("MEMSCOPE_AGENT")) candidates.emplace_back(custom);
    const fs::path here = executablePath().parent_path();
    candidates.push_back(here / file);
    candidates.push_back(here / ".." / "lib" / file);
#ifdef _WIN32
    candidates.push_back(here / "libmemscope_agent.a");
    candidates.push_back(here / ".." / "lib" / "libmemscope_agent.a");
#endif
    for (const auto& path : candidates) {
        std::error_code ec;
        if (fs::exists(path, ec)) return fs::canonical(path, ec);
    }
    return std::nullopt;
}

BaselineCheck::BaselineCheck(const Arguments& args) : tolerance_(10) {
    if (auto tolerance = args.value("tolerance")) {
        if (!tolerance->empty() && tolerance->back() == '%') tolerance->pop_back();
        char* end = nullptr;
        tolerance_ = std::strtod(tolerance->c_str(), &end);
        if (tolerance->empty() || *end || !(tolerance_ >= 0))
            throw UsageError(t("--tolerance must be a percentage: {}", {*args.value("tolerance")}));
    }
    const auto path = args.value("baseline");
    if (!path) return;
    try {
        before_ = JsonValue::parse(readFile(*path));
    } catch (const std::exception& error) {
        throw std::runtime_error(*path + ": " + error.what());
    }
}

std::optional<Comparison> BaselineCheck::compare(const std::string& json) const {
    if (!before_) return std::nullopt;
    return BaselineComparator(tolerance_).compare(*before_, JsonValue::parse(json));
}

ResultOutput::ResultOutput(const Arguments& args, const Terminal& terminal)
    : args_(args), terminal_(terminal), baseline_(args), metric_(args.value("metric").value_or("total")) {
    if (!isMetric(metric_)) throw UsageError(t("--metric must be live, lost, peak, total or temporary: {}", {metric_}));
}

int ResultOutput::finish(MonitorResult result, const std::vector<AgentReport>& reports,
                         const std::vector<AgentReport>& growth, double growthSeconds, bool agentExpected) const {
    // The agent knows peaks that fall between samples.
    for (const auto& report : reports)
        if (static_cast<Pid>(report.pid) == result.state.pid) result.state.peak = std::max(result.state.peak, report.peakRss);
    const Verdict verdict = judge(result, reports);
    const std::string json = toJson(result, reports, verdict);
    const auto comparison = baseline_.compare(json);
    if (!jsonOnly(args_)) {
        const ResultPresenter presenter(terminal_, topRows(args_), args_.has("details"));
        presenter.summary(result);
        presenter.heap(reports);
        presenter.growth(growth, growthSeconds);
        if (comparison) presenter.comparison(*comparison);
        presenter.verdict(result, reports, verdict, agentExpected);
    }
    write(result, reports, verdict, json);
    return exitCode(verdict, comparison);
}

int ResultOutput::finish(const std::vector<AgentReport>& reports) const {
    const Verdict verdict = judge({}, reports);
    const std::string json = toJson(MonitorResult{}, reports, verdict);
    const auto comparison = baseline_.compare(json);
    if (!jsonOnly(args_)) {
        const ResultPresenter presenter(terminal_, topRows(args_), args_.has("details"));
        presenter.heap(reports);
        if (comparison) presenter.comparison(*comparison);
    }
    write({}, reports, verdict, json);
    return exitCode(verdict, comparison);
}

void ResultOutput::write(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict,
                         const std::string& json) const {
    if (const auto path = args_.value("json")) writeText(*path, json);
    if (const auto path = args_.value("folded")) writeText(*path, toFoldedStacks(reports, metric_));
    if (const auto path = args_.value("html")) writeText(*path, toHtml(result, reports, verdict));
}

}  // namespace memscope
