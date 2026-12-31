#pragma once
#include "monitor/session.hpp"
#include "ui/line_chart.hpp"
#include "ui/terminal.hpp"

namespace memscope {

// Full-screen dashboard with a scrolling line chart.
class LiveDashboard final : public IMonitorView {
public:
    explicit LiveDashboard(const Terminal& terminal);
    void onSample(const MonitorState& state) override;
    void onFrame(const MonitorState& state) override;
    double frameInterval() const override { return 0.033; }

private:
    std::vector<std::string> header(const MonitorState& state, int width) const;
    std::string status(const MonitorState& state) const;

    const Terminal& terminal_;
    AlternateScreen screen_;
    LineChart chart_;
    double shownRss_ = 0;    // smoothed head
    double shownScale_ = 0;  // smoothed scale
    double lastFrame_ = 0;
    TerminalSize lastSize_;
};

// Line-by-line output for Docker logs and CI.
class PlainLogView final : public IMonitorView {
public:
    PlainLogView(const Terminal& terminal, double every) : terminal_(terminal), every_(every) {}
    void onSample(const MonitorState& state) override;

private:
    const Terminal& terminal_;
    double every_;
    double next_ = 0;
};

// When only the result is wanted.
class SilentView final : public IMonitorView {};

std::string limitBar(const Terminal& terminal, std::uint64_t value, std::uint64_t limit, int width);

}  // namespace memscope
