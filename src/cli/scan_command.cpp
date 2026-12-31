#include <algorithm>
#include <utility>

#include "analysis/clang_layouts.hpp"
#include "cli/commands.hpp"
#include "cli/common.hpp"
#include "core/messages.hpp"
#include "report/json.hpp"
#include "report/sarif.hpp"
#include "ui/presenters.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

class ScanCommand final : public ICommand {
public:
    std::string name() const override { return "scan"; }
    int execute(const std::vector<std::string>& raw) override {
        const Names options = {"limit",   "json",     "top",       "depth", "exclude",
                               "disable", "baseline", "tolerance", "sarif", "compile-commands"};
        const Names flags = {"ascii", "strict", "clang"};
        const std::string path = target(Arguments(raw, merge(options, {"config", "lang"}), merge(flags, {"no-config"})));
        const Arguments args = parseArguments(raw, options, flags, path == "-" ? "." : path);
        const bool fromStdin = path == "-";
        if (fromStdin && (args.has("clang") || args.has("sarif")))
            throw UsageError(t("--clang and --sarif need a file or folder"));
        const BaselineCheck baseline(args);

        std::unique_ptr<ISourceReader> reader;
        if (fromStdin) reader = std::make_unique<StdinSourceReader>();
        else reader = std::make_unique<PathSourceReader>(path, args.all("exclude"));
        const auto sources = reader->read();
        if (sources.empty()) throw std::runtime_error(t("no C/C++ source files in {}", {path}));

        const std::string root = fromStdin ? "<stdin>" : fs::absolute(path).lexically_normal().string();
        StaticAnalyzer analyzer(defaultRules(), static_cast<int>(args.number("depth").value_or(2)));
        analyzer.disableRules(ruleNames(args));
        if (args.has("clang")) analyzer.useLayouts(layouts(args, root, sources));
        const ScanReport report = analyzer.analyze(root, sources);

        const std::string json = toJson(report);
        const auto comparison = baseline.compare(json);
        const auto limit = args.bytes("limit");
        if (!jsonOnly(args)) {
            const Terminal terminal(args.has("ascii"));
            ScanPresenter(terminal, topRows(args)).show(report, limit);
            if (comparison) ResultPresenter(terminal, topRows(args), false).comparison(*comparison);
        }
        if (const auto out = args.value("json")) writeText(*out, json);
        if (const auto out = args.value("sarif")) writeText(*out, toSarif(report, repositoryRoot(root)));

        if (limit && report.total.total() > *limit) return kLimitExceeded;
        if (comparison) return comparison->regressed() ? kRegression : kOk;
        const Severity threshold = args.has("strict") ? Severity::Warning : Severity::High;
        const bool failed = std::any_of(report.findings.begin(), report.findings.end(),
                                        [&](const Finding& f) { return f.severity >= threshold; });
        return failed ? kLeakFound : kOk;
    }

private:
    static std::string target(const Arguments& args) {
        if (args.positional().size() > 1) throw UsageError(t("scan takes a single path"));
        return args.positional().empty() ? "." : args.positional()[0];
    }

    // Accepts both repeated options and "a, b" lists.
    static Names ruleNames(const Arguments& args) {
        Names names;
        for (const auto& list : args.all("disable")) {
            std::string name;
            for (const char c : list + ",") {
                if (c != ',' && c != ' ') name += c;
                else if (!name.empty()) names.insert(std::exchange(name, {}));
            }
        }
        return names;
    }

    static TypeLayouts layouts(const Arguments& args, const std::string& root, const std::vector<SourceText>& sources) {
        std::string directory = args.value("compile-commands").value_or("");
        if (directory.empty())
            for (const fs::path& candidate : {fs::path(root), fs::path(root) / "build", fs::path("."), fs::path("build")})
                if (directory.empty() && fs::exists(candidate / "compile_commands.json")) directory = candidate.string();
        std::vector<std::string> files;
        for (const auto& source : sources) files.push_back(source.path);
        return readClangLayouts(root, files, directory);
    }

    // SARIF paths are relative to the repository, if there is one.
    static std::string repositoryRoot(const std::string& root) {
        const fs::path start = fs::is_directory(root) ? fs::path(root) : fs::path(root).parent_path();
        for (fs::path at = start; at.has_relative_path(); at = at.parent_path())
            if (fs::exists(at / ".git")) return at.string();
        return start.string();
    }
};

}  // namespace

std::unique_ptr<ICommand> makeScanCommand() { return std::make_unique<ScanCommand>(); }

}  // namespace memscope
