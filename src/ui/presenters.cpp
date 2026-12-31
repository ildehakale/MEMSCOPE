#include "ui/presenters.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>

#include "core/messages.hpp"
#include "core/units.hpp"
#include "ui/line_chart.hpp"
#include "ui/monitor_views.hpp"

namespace memscope {
namespace {

std::string bytes(std::uint64_t value) { return formatBytes(static_cast<double>(value)); }

std::string title(const Terminal& terminal, const std::string& text) {
    return "\n " + terminal.paint(Color::Bold, text) + "\n";
}

}  // namespace

void ScanPresenter::show(const ScanReport& report, std::optional<std::uint64_t> limit) const {
    const ComponentUsage& total = report.total;
    terminal_.write("\n " + terminal_.paint(Color::Cyan, "memscope scan") + "  " + report.root + "\n " +
                    terminal_.paint(Color::Dim, t("{} files · {} lines · {} types · {} functions",
                                                      {std::to_string(total.files), std::to_string(total.lines),
                                                       std::to_string(total.types), std::to_string(total.functions)})) +
                    "\n");
    components(report);
    types(report);
    findings(report);

    std::string summary = title(terminal_, t("Estimated total"));
    summary += "   " + terminal_.paint(Color::Bold, bytes(total.total())) + "  " +
               t("(static {} + stack {} + heap {})",
                 {bytes(total.staticBytes), bytes(total.stackBytes), bytes(total.heapBytes)}) + "\n";
    if (limit) {
        summary += "   " + t("Limit") + " " + bytes(*limit) + "  " + limitBar(terminal_, total.total(), *limit, 30) + "\n";
    }
    if (total.unresolved)
        summary += terminal_.paint(Color::Dim, "   " + t("{} items get their size at run time and are not included.",
                                                             {std::to_string(total.unresolved)})) +
                   "\n";
    if (report.suppressed)
        summary += terminal_.paint(Color::Dim, "   " + t("{} findings are suppressed.", {std::to_string(report.suppressed)})) + "\n";
    if (report.exactSizes) summary += terminal_.paint(Color::Dim, "   " + t("Type sizes come from libclang.")) + "\n";
    summary += terminal_.paint(Color::Dim, "   " + t("Heap: as if every allocation ran once. For exact numbers: memscope run")) +
               "\n\n";
    terminal_.write(summary);
}

void ScanPresenter::components(const ScanReport& report) const {
    if (report.components.empty()) return;
    const std::size_t count = std::min(rows_, report.components.size());
    const int width = std::clamp(terminal_.size().columns, 60, 140);
    const int nameWidth = std::clamp(width / 3, 18, 40), barWidth = std::max(width - nameWidth - 30, 10);
    const double largest = std::max<double>(static_cast<double>(report.components.front().total()), 1);

    auto frame = [&](double progress) {
        std::string out;
        for (std::size_t i = 0; i < count; ++i) {
            const ComponentUsage& c = report.components[i];
            // Rows grow one after another and ease out.
            const double local = std::clamp(progress * 1.6 - 0.6 * static_cast<double>(i) / static_cast<double>(count), 0.0, 1.0);
            const double eased = 1 - std::pow(1 - local, 3);
            // A square-root scale keeps small components visible.
            const double share = std::sqrt(static_cast<double>(c.total()) / largest);
            const int length = static_cast<int>(std::lround(share * eased * barWidth));
            const Color color = c.findings ? Color::Yellow : Color::Green;
            const std::string bar = length > 0 ? repeat(terminal_.ascii() ? "-" : "━", length - 1) +
                                                     (terminal_.ascii() ? ">" : "╸") : "";
            const std::string value = c.total() ? formatBytes(static_cast<double>(c.total()) * eased) : "-";
            out += "   " + pad(c.name, nameWidth) + " " + pad(terminal_.paint(color, bar), barWidth) + " " +
                   padLeft(value, 10);
            out += c.findings ? terminal_.paint(Color::Yellow, "  " + t("{} findings", {std::to_string(c.findings)})) : "";
            out += "\x1b[K\n";
        }
        return out;
    };

    terminal_.write(title(terminal_, t("Components (static + stack + heap)")));
    if (terminal_.interactive()) {
        constexpr int kFrames = 36;
        terminal_.write("\x1b[?25l");
        for (int i = 0; i < kFrames; ++i) {
            terminal_.write(frame(static_cast<double>(i) / kFrames) + "\x1b[" + std::to_string(count) + "A");
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        terminal_.write(frame(1) + "\x1b[?25h");
    } else {
        std::string text = frame(1);
        for (std::size_t at; (at = text.find("\x1b[K")) != std::string::npos;) text.erase(at, 3);
        terminal_.write(text);
    }
    if (report.components.size() > count)
        terminal_.write(terminal_.paint(Color::Dim, "   ... " + t("{} more (raise with --top)",
                                                                 {std::to_string(report.components.size() - count)})) + "\n");
}

void ScanPresenter::types(const ScanReport& report) const {
    std::vector<TypeUsage> wasteful;
    std::copy_if(report.types.begin(), report.types.end(), std::back_inserter(wasteful),
                 [](const TypeUsage& t) { return t.waste() > 0; });
    std::stable_sort(wasteful.begin(), wasteful.end(), [](const auto& a, const auto& b) { return a.waste() > b.waste(); });
    if (wasteful.empty()) return;
    std::string out = title(terminal_, t("Optimization: order fields from largest to smallest"));
    for (std::size_t i = 0; i < std::min(rows_, wasteful.size()); ++i) {
        const TypeUsage& type = wasteful[i];
        out += "   " + pad(type.name, 28) + " " + bytes(type.size) + " -> " + terminal_.paint(Color::Green, bytes(type.packedSize)) +
               terminal_.paint(Color::Dim, "  " + type.file + ":" + std::to_string(type.line)) + "\n";
    }
    terminal_.write(out);
}

void ScanPresenter::findings(const ScanReport& report) const {
    std::string out = title(terminal_, t("Findings"));
    if (report.findings.empty()) out += "   " + terminal_.paint(Color::Green, t("No suspicious pattern found.")) + "\n";
    for (std::size_t i = 0; i < std::min(rows_ * 2, report.findings.size()); ++i) {
        const Finding& f = report.findings[i];
        const std::string badge = f.severity == Severity::High      ? terminal_.paint(Color::Red, pad(t("HIGH"), 7))
                                  : f.severity == Severity::Warning ? terminal_.paint(Color::Yellow, pad(t("WARNING"), 7))
                                                                    : terminal_.paint(Color::Dim, pad(t("INFO"), 7));
        out += "   " + badge + "  " + f.file + ":" + std::to_string(f.line) + "  " + f.message + "\n            " +
               terminal_.paint(Color::Dim, t("advice") + ": " + f.advice + "  [" + f.rule + "]") + "\n";
    }
    if (report.findings.size() > rows_ * 2)
        out += terminal_.paint(Color::Dim, "   ... " + t("{} more (raise with --top)",
                                                        {std::to_string(report.findings.size() - rows_ * 2)})) + "\n";
    terminal_.write(out);
}

void ResultPresenter::summary(const MonitorResult& result) const {
    const MonitorState& state = result.state;
    std::string out = "\n " + terminal_.paint(Color::Cyan, t("memscope result")) + "  " + state.label +
                      terminal_.paint(Color::Dim, "  " + formatDuration(state.now)) + "\n\n";

    const auto& samples = state.history.overall();
    if (samples.size() >= 2) {
        ChartSpec spec;
        for (const auto& sample : samples) spec.points.push_back({sample.seconds, static_cast<double>(sample.rss)});
        spec.xMin = samples.front().seconds;
        spec.xMax = samples.back().seconds;
        double top = 0;
        for (const auto& point : spec.points) top = std::max(top, point.y);
        if (state.limit && static_cast<double>(*state.limit) < top * 4) top = std::max(top, static_cast<double>(*state.limit));
        spec.yMax = niceCeiling(top * 1.05);
        if (state.limit) spec.limit = static_cast<double>(*state.limit);
        spec.width = std::clamp(terminal_.size().columns - 2, 40, 100);
        spec.height = 8;
        for (const auto& line : LineChart(terminal_).render(spec)) out += line + "\n";
        out += "\n";
    }

    auto label = [](const char* text) { return "   " + pad(t(text), 16) + " "; };
    out += label("Peak memory") + (state.peak ? bytes(state.peak) : t("not measured (the process was too short)"));
    if (state.limit) out += "   " + t("limit") + " " + bytes(*state.limit) + "  " + limitBar(terminal_, state.peak, *state.limit, 24);
    out += "\n" + label("Virtual memory") + (samples.empty() ? std::string("-") : bytes(state.last.virtualSize)) + "\n";
    if (result.exit && result.exit->code != 0 && !result.stoppedByUs)
        out += label("Exit code") + std::to_string(result.exit->code) + "\n";
    terminal_.write(out);
}

void ResultPresenter::verdict(const MonitorResult& result, const std::vector<AgentReport>& reports,
                              const Verdict& verdict, bool agentExpected) const {
    const MonitorState& state = result.state;
    auto line = [&](Color color, const std::string& text) { return "   " + terminal_.paint(color, text); };
    auto note = [&](const std::string& text) { return line(Color::Dim, text) + "\n"; };
    const bool unfinished =
        !reports.empty() && std::none_of(reports.begin(), reports.end(), [](const auto& r) { return r.final; });
    const bool sampled = std::any_of(reports.begin(), reports.end(), [](const auto& r) { return r.sampleInterval > 0; });

    std::string out = title(terminal_, t("Verdict"));
    if (verdict.limitExceeded) out += line(Color::Red, "✘ " + t("Memory limit exceeded")) + "\n";
    else if (state.limit) out += line(Color::Green, "✔ " + t("Below the limit")) + "\n";
    if (verdict.heapErrors)
        out += line(Color::Red, "✘ " + t("{} heap errors", {std::to_string(verdict.heapErrors)})) + "\n";
    switch (verdict.leak) {
        case LeakStatus::Confirmed:
            out += line(Color::Red, "✘ " + t("Leak found: {}, {} blocks",
                                             {bytes(verdict.lostBytes), std::to_string(verdict.lostCount)})) + "\n";
            break;
        case LeakStatus::Suspected:
            out += line(Color::Yellow, "▲ " + t("Possible leak: memory keeps growing ({}/s)",
                                                {formatBytes(state.trend.bytesPerSecond)})) + "\n";
            break;
        case LeakStatus::None:
            out += line(Color::Green, "✔ " + t("No leak found")) +
                   (reports.empty() || unfinished || sampled ? terminal_.paint(Color::Dim, "  " + t("(judged by the trend only)")) : "") +
                   "\n";
            break;
        case LeakStatus::Unknown: out += line(Color::Yellow, "? " + t("Not enough data to judge leaks")) + "\n"; break;
    }
    if (verdict.targetFailed) out += line(Color::Yellow, "▲ " + t("The program exited with an error code")) + "\n";
    if (sampled) out += note(t("Sampling is on: numbers are estimates and exact leaks are not reported."));
    if (agentExpected && reports.empty())
        out += note(t("No agent report: the process was stopped within 1 s, is statically linked, or never loaded the agent."));
    if (unfinished)
        out += note(t("The process ended by a signal; the heap table is its last snapshot, not proof of a leak."));
    terminal_.write(out + "\n");
}

void ResultPresenter::heap(const std::vector<AgentReport>& reports) const {
    for (const auto& report : reports) {
        const std::string name = std::filesystem::path(report.executable).filename().string();
        terminal_.write(title(terminal_, "Heap: " + name + " (pid " + std::to_string(report.pid) + ")") + "   " +
                        t("peak {} · {} allocations ({} temporary) · {} frees",
                          {bytes(report.peakBytes), std::to_string(report.allocations), std::to_string(report.temporary),
                           std::to_string(report.frees)}) +
                        " · " + t(report.final ? "left at exit {}" : "live now {}", {bytes(report.liveBytes)}) + "\n");
        errors(report);
        origins(report);
        if (details_) details(report);
    }
}

void ResultPresenter::errors(const AgentReport& report) const {
    std::string out;
    for (const auto& error : report.errors) {
        std::string text;
        if (error.kind == "mismatch")
            text = t("allocated with {} but released with {}", {error.allocatedBy, releaseName(error)});
        else if (error.kind == "double-free") text = t("freed twice");
        else text = t("written past the end of a {} block", {bytes(error.size)});
        if (error.count > 1) text += " (" + t("{} times", {std::to_string(error.count)}) + ")";
        out += "   " + terminal_.paint(Color::Red, "✘ " + text) + "\n";
        out += "     " + pad(t("allocated at"), 14) + " " + describe(userFrame(error.allocation)) + "\n";
        if (!error.release.empty())
            out += "     " + pad(t("released at"), 14) + " " + describe(userFrame(error.release)) + "\n";
    }
    terminal_.write(out);
}

std::string ResultPresenter::row(Color color, const std::string& value, const std::string& count,
                                 const HeapOrigin& origin) const {
    return "   " + terminal_.paint(color, padLeft(value, 10)) + "  " + pad(count, 14) + " " + origin.function + "\n" +
           repeat(" ", 30) + terminal_.paint(Color::Dim, origin.location) + "\n";
}

void ResultPresenter::origins(const AgentReport& report) const {
    // For a finished process only real losses matter.
    std::string out;
    std::size_t shown = 0;
    for (const HeapOrigin& origin : summarizeOrigins(report)) {
        const std::uint64_t size = report.final ? origin.lostBytes : origin.liveBytes;
        const std::uint64_t count = report.final ? origin.lostCount : origin.liveCount;
        if (size == 0 || shown++ == rows_) break;
        out += row(report.final ? Color::Red : Color::Cyan, bytes(size), t("{} blocks", {std::to_string(count)}), origin);
    }
    terminal_.write(out);
}

void ResultPresenter::details(const AgentReport& report) const {
    auto list = [&](const char* heading, std::uint64_t HeapOrigin::*metric, bool isBytes, std::uint64_t HeapOrigin::*other) {
        auto origins = summarizeOrigins(report);
        std::sort(origins.begin(), origins.end(),
                  [&](const HeapOrigin& a, const HeapOrigin& b) { return a.*metric > b.*metric; });
        std::string out;
        for (std::size_t i = 0; i < std::min(rows_, origins.size()) && origins[i].*metric; ++i) {
            const HeapOrigin& origin = origins[i];
            const std::string value = isBytes ? bytes(origin.*metric) : std::to_string(origin.*metric);
            out += row(Color::Cyan, value, isBytes ? t("{} blocks", {std::to_string(origin.*other)}) : bytes(origin.*other), origin);
        }
        if (!out.empty()) terminal_.write(title(terminal_, t(heading)) + out);
    };
    list("Live at the heap peak", &HeapOrigin::peakBytes, true, &HeapOrigin::totalCount);
    list("Most allocations", &HeapOrigin::totalCount, false, &HeapOrigin::totalBytes);
    list("Temporary allocations (freed right away)", &HeapOrigin::temporaryCount, false, &HeapOrigin::totalBytes);
}

void ResultPresenter::growth(const std::vector<AgentReport>& growth, double seconds) const {
    if (growth.empty() || growth.front().sites.empty()) return;
    std::string out = title(terminal_, seconds > 0 ? t("Growing allocation sites (over {})", {formatDuration(seconds)})
                                                   : t("Growing allocation sites"));
    std::size_t shown = 0;
    for (const HeapOrigin& origin : summarizeOrigins(growth.front())) {
        if (origin.liveBytes == 0 || shown++ == rows_) break;
        out += row(Color::Yellow, "+" + bytes(origin.liveBytes), t("{} blocks", {std::to_string(origin.liveCount)}), origin);
    }
    terminal_.write(out);
}

void ResultPresenter::comparison(const Comparison& comparison) const {
    std::string out = title(terminal_, t("Compared with the baseline"));
    auto value = [](const Change& c, double v) { return c.isBytes ? formatBytes(v) : std::to_string(static_cast<long long>(v)); };
    for (const Change& c : comparison.changes) {
        const long percent = std::lround(c.percent());
        const Color color = c.regression ? Color::Red : c.after < c.before ? Color::Green : Color::Dim;
        out += "   " + pad(c.name, 26) + " " + padLeft(value(c, c.before), 10) + " -> " + padLeft(value(c, c.after), 10) + "  " +
               terminal_.paint(color, (percent > 0 ? "+" : "") + t("{}%", {std::to_string(percent)})) + "\n";
    }
    for (const auto& name : comparison.added) out += "   " + terminal_.paint(Color::Red, "+ " + t("new") + "   ") + name + "\n";
    for (const auto& name : comparison.removed)
        out += "   " + terminal_.paint(Color::Green, "- " + t("fixed") + " ") + name + "\n";
    out += comparison.regressed() ? "   " + terminal_.paint(Color::Red, "✘ " + t("Worse than the baseline"))
                                  : "   " + terminal_.paint(Color::Green, "✔ " + t("Not worse than the baseline"));
    terminal_.write(out + "\n\n");
}

}  // namespace memscope
