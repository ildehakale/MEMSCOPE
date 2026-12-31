#include "ui/monitor_views.hpp"

#include <algorithm>
#include <cmath>

#include "core/messages.hpp"
#include "core/units.hpp"

namespace memscope {
namespace {

std::string bytes(std::uint64_t value) { return formatBytes(static_cast<double>(value)); }

std::string rate(double bytesPerSecond) {
    return (bytesPerSecond >= 0 ? "+" : "") + formatBytes(bytesPerSecond) + "/s";
}

// Rate of change over the last seconds.
double recentRate(const History& history) {
    const auto& samples = history.recent();
    if (samples.size() < 2) return 0;
    const auto& last = samples.back();
    auto first = samples.end() - 1;
    while (first != samples.begin() && last.seconds - first->seconds < 3) --first;
    const double span = last.seconds - first->seconds;
    return span > 0 ? (static_cast<double>(last.rss) - static_cast<double>(first->rss)) / span : 0;
}

}  // namespace

std::string limitBar(const Terminal& terminal, std::uint64_t value, std::uint64_t limit, int width) {
    const double ratio = static_cast<double>(value) / static_cast<double>(std::max<std::uint64_t>(limit, 1));
    const int filled = static_cast<int>(std::lround(std::min(ratio, 1.0) * width));
    const Color color = ratio > 1 ? Color::Red : ratio > 0.8 ? Color::Yellow : Color::Green;
    const bool ascii = terminal.ascii();
    return terminal.paint(color, repeat(ascii ? "=" : "━", filled)) +
           terminal.paint(Color::Dim, repeat(ascii ? "." : "╌", width - filled)) + " " +
           t("{}%", {std::to_string(static_cast<int>(std::lround(ratio * 100)))});
}

LiveDashboard::LiveDashboard(const Terminal& terminal) : terminal_(terminal), screen_(terminal), chart_(terminal) {}

void LiveDashboard::onSample(const MonitorState& state) {
    if (shownRss_ == 0) shownRss_ = static_cast<double>(state.last.rss);
}

std::vector<std::string> LiveDashboard::header(const MonitorState& state, int width) const {
    static const char* const kSpinner[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    static const char* const kAsciiSpinner[] = {"|", "/", "-", "\\"};
    const int tick = static_cast<int>(state.now * 10);
    const std::string spinner = terminal_.ascii() ? kAsciiSpinner[tick % 4] : kSpinner[tick % 10];

    std::vector<std::string> lines;
    lines.push_back(" " + terminal_.paint(Color::Cyan, spinner) + " " + terminal_.paint(Color::Bold, "memscope") + "  " +
                    state.label + terminal_.paint(Color::Dim, "  pid " + std::to_string(state.pid) + " · " +
                                                                  t("{} processes", {std::to_string(state.last.processes)}) + " · " +
                                                                  formatDuration(state.now)));
    lines.push_back("");
    lines.push_back("   " + t("Physical") + " " + terminal_.paint(Color::Bold, pad(formatBytes(shownRss_), 10)) + "  " + t("Peak") + " " +
                    terminal_.paint(Color::Bold, pad(bytes(state.peak), 10)) + "  " + t("Virtual") + " " +
                    terminal_.paint(Color::Bold, pad(bytes(state.last.virtualSize), 10)) + "  " + t("Change") + " " +
                    rate(recentRate(state.history)));
    if (state.limit)
        lines.push_back("   " + pad(t("Limit"), displayWidth(t("Physical"))) + " " + pad(bytes(*state.limit), 12) +
                        limitBar(terminal_, state.last.rss, *state.limit, std::clamp(width - 40, 10, 40)));
    lines.push_back("");
    return lines;
}

std::string LiveDashboard::status(const MonitorState& state) const {
    if (state.overLimit()) return terminal_.paint(Color::Red, "■ " + t("LIMIT EXCEEDED")) + "  " + t("peak") + " " + bytes(state.peak);
    switch (state.trend.kind) {
        case TrendKind::Growing:
            return terminal_.paint(Color::Yellow, "▲ " + t("POSSIBLE LEAK")) + "  " + t("the floor keeps rising") + ", " +
                   rate(state.trend.bytesPerSecond);
        case TrendKind::Stable: return terminal_.paint(Color::Green, "● " + t("STABLE")) + "  " + t("the memory floor is flat");
        default: return terminal_.paint(Color::Dim, "○ " + t("measuring, collecting data for the trend"));
    }
}

void LiveDashboard::onFrame(const MonitorState& state) {
    if (state.history.recent().empty()) return;
    const TerminalSize size = terminal_.size();
    const double dt = std::clamp(state.now - lastFrame_, 0.0, 0.5);
    lastFrame_ = state.now;

    // Exponential smoothing: the head and scale glide.
    shownRss_ += (static_cast<double>(state.last.rss) - shownRss_) * (1 - std::exp(-dt * 12));
    double highest = 0;
    for (const auto& sample : state.history.recent()) highest = std::max(highest, static_cast<double>(sample.rss));
    double scale = highest * 1.15;
    // Show the limit in the chart when it is close.
    if (state.limit && static_cast<double>(*state.limit) < highest * 4)
        scale = std::max(scale, static_cast<double>(*state.limit) * 1.1);
    scale = niceCeiling(scale);
    shownScale_ = shownScale_ == 0 ? scale : shownScale_ + (scale - shownScale_) * (1 - std::exp(-dt * 6));

    std::vector<std::string> lines = header(state, size.columns);
    ChartSpec spec;
    const double window = std::clamp(state.now * 1.1, 5.0, state.history.recentWindow());
    spec.xMax = std::max(state.now * 1.02, window) + 1e-3;
    spec.xMin = std::max(0.0, spec.xMax - window);
    if (spec.xMin > 0) spec.xMax = state.now + window * 0.02, spec.xMin = spec.xMax - window;
    spec.yMax = shownScale_;
    if (state.limit) spec.limit = static_cast<double>(*state.limit);
    spec.width = size.columns - 2;
    spec.height = std::clamp(size.rows - static_cast<int>(lines.size()) - 5, 4, 30);
    for (const auto& sample : state.history.recent())
        if (sample.seconds < state.last.seconds) spec.points.push_back({sample.seconds, static_cast<double>(sample.rss)});
    spec.points.push_back({state.now, shownRss_});
    spec.showHead = true;
    spec.pulse = static_cast<int>(state.now * 3) % 2 == 0;
    for (auto& line : chart_.render(spec)) lines.push_back(std::move(line));

    lines.push_back(terminal_.paint(Color::Dim, "           " + t("last {} · Ctrl+C to finish", {formatDuration(window)})));
    lines.push_back("");
    lines.push_back("   " + status(state));

    std::string frame = size.columns != lastSize_.columns || size.rows != lastSize_.rows ? "\x1b[2J\x1b[H" : "\x1b[H";
    lastSize_ = size;
    const auto visible = std::min<std::size_t>(lines.size(), static_cast<std::size_t>(std::max(size.rows, 1)));
    for (std::size_t i = 0; i < visible; ++i)
        frame += fit(lines[i], size.columns - 1) + "\x1b[K" + (i + 1 < visible ? "\n" : "");
    terminal_.write(frame + "\x1b[J");
}

void PlainLogView::onSample(const MonitorState& state) {
    if (state.now < next_) return;
    next_ = state.now + every_;
    std::string line = "[" + formatDuration(state.now) + "] rss=" + bytes(state.last.rss) + " " + t("peak") + "=" + bytes(state.peak) +
                       " " + t("virtual") + "=" + bytes(state.last.virtualSize) + " " + t("processes") + "=" + std::to_string(state.last.processes);
    if (state.limit)
        line += " " + t("limit") + "=" + t("{}%", {std::to_string(state.last.rss * 100 / std::max<std::uint64_t>(*state.limit, 1))});
    if (state.overLimit()) line += " " + t("LIMIT-EXCEEDED");
    if (state.trend.kind == TrendKind::Growing) line += " " + t("POSSIBLE-LEAK") + "(" + rate(state.trend.bytesPerSecond) + ")";
    terminal_.write(line + "\n");
}

}  // namespace memscope
