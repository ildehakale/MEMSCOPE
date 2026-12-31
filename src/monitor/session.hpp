#pragma once
#include <functional>
#include <optional>
#include <string>

#include "core/history.hpp"
#include "core/trend.hpp"
#include "monitor/target.hpp"

namespace memscope {

struct MonitorOptions {
    double interval = 0.1;
    std::optional<std::uint64_t> limit;
    std::optional<double> duration;
    bool killOnLimit = false;
};

struct MonitorState {
    std::string label;
    Pid pid = 0;
    double now = 0;
    MemorySample last;
    std::uint64_t peak = 0;
    std::optional<std::uint64_t> limit;
    Trend trend;
    History history;

    bool overLimit() const { return limit && peak > *limit; }
};

struct MonitorResult {
    MonitorState state;
    std::optional<ExitInfo> exit;  // empty: the process is still running
    bool stoppedByUs = false;
};

// Anything that shows samples: dashboard, plain log...
class IMonitorView {
public:
    virtual ~IMonitorView() = default;
    virtual void onSample(const MonitorState&) {}
    virtual void onFrame(const MonitorState&) {}
    virtual double frameInterval() const { return 0.02; }
};

// Forwards everything to another view and also calls a function per sample.
class SampleHook final : public IMonitorView {
public:
    SampleHook(IMonitorView& view, std::function<void(const MonitorState&)> hook) : view_(view), hook_(std::move(hook)) {}
    void onSample(const MonitorState& state) override {
        view_.onSample(state);
        hook_(state);
    }
    void onFrame(const MonitorState& state) override { view_.onFrame(state); }
    double frameInterval() const override { return view_.frameInterval(); }

private:
    IMonitorView& view_;
    std::function<void(const MonitorState&)> hook_;
};

class MonitorSession {
public:
    MonitorSession(const IProcessProbe& probe, MonitorOptions options, std::function<bool()> stopRequested);
    MonitorResult run(ITarget& target, IMonitorView& view) const;

private:
    std::optional<MemorySample> sampleTree(Pid root, std::uint64_t& rootPeak) const;
    std::optional<ExitInfo> shutdown(ITarget& target) const;

    const IProcessProbe& probe_;
    MonitorOptions options_;
    std::function<bool()> stopRequested_;
};

}  // namespace memscope
