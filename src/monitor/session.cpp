#include "monitor/session.hpp"

#include <algorithm>
#include <chrono>
#include <set>
#include <thread>

namespace memscope {
namespace {

using Clock = std::chrono::steady_clock;

double secondsSince(Clock::time_point start) { return std::chrono::duration<double>(Clock::now() - start).count(); }
void sleepFor(double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }

}  // namespace

MonitorSession::MonitorSession(const IProcessProbe& probe, MonitorOptions options, std::function<bool()> stopRequested)
    : probe_(probe), options_(options), stopRequested_(std::move(stopRequested)) {}

// Total memory including child processes.
std::optional<MemorySample> MonitorSession::sampleTree(Pid root, std::uint64_t& rootPeak) const {
    const auto main = probe_.read(root);
    if (!main) return std::nullopt;
    rootPeak = main->peakRss;

    MemorySample sample;
    sample.rss = main->rss;
    sample.virtualSize = main->virtualSize;
    sample.processes = 1;
    std::set<Pid> seen{root};
    std::vector<Pid> pending{root};
    while (!pending.empty()) {
        const Pid parent = pending.back();
        pending.pop_back();
        for (const Pid child : probe_.children(parent)) {
            if (!seen.insert(child).second) continue;
            pending.push_back(child);
            const auto memory = probe_.read(child);
            if (!memory) continue;
            sample.rss += memory->rss;
            sample.virtualSize += memory->virtualSize;
            ++sample.processes;
        }
    }
    return sample;
}

std::optional<ExitInfo> MonitorSession::shutdown(ITarget& target) const {
    if (!target.owned()) return std::nullopt;
    target.stop();
    const auto start = Clock::now();
    while (secondsSince(start) < 5) {
        if (auto exit = target.poll()) return exit;
        sleepFor(0.02);
    }
    target.forceStop();
    for (;;) {
        if (auto exit = target.poll()) return exit;
        sleepFor(0.01);
    }
}

MonitorResult MonitorSession::run(ITarget& target, IMonitorView& view) const {
    MonitorResult result;
    MonitorState& state = result.state;
    state.label = target.label();
    state.pid = target.pid();
    state.limit = options_.limit;

    const TrendAnalyzer analyzer;
    const auto start = Clock::now();
    double nextSample = 0, nextTrend = 0;
    bool stop = false;

    while (!stop) {
        state.now = secondsSince(start);
        const bool starting = state.now < 1;  // do not miss the peak of short programs
        if (starting && target.owned())
            if (const auto memory = probe_.read(target.pid())) state.peak = std::max(state.peak, memory->peakRss);
        if (state.now >= nextSample) {
            nextSample = state.now + options_.interval;
            std::uint64_t rootPeak = 0;
            if (auto sample = sampleTree(target.pid(), rootPeak)) {
                sample->seconds = state.now;
                state.last = *sample;
                state.peak = std::max(state.peak, sample->rss);
                // An attached service's past peak is not part of this session.
                if (target.owned()) state.peak = std::max(state.peak, rootPeak);
                state.history.add(*sample);
                if (state.now >= nextTrend) {
                    state.trend = analyzer.analyze(state.history.overall());
                    nextTrend = state.now + 1;
                }
                view.onSample(state);
            }
        }
        if ((result.exit = target.poll())) break;
        view.onFrame(state);
        stop = stopRequested_() || (options_.duration && state.now >= *options_.duration) ||
               (options_.killOnLimit && state.overLimit());
        if (!stop) sleepFor(starting ? 0.002 : std::min(view.frameInterval(), options_.interval));
    }
    if (stop) {
        result.exit = shutdown(target);
        result.stoppedByUs = true;
    }
    if (result.exit) state.peak = std::max(state.peak, result.exit->peakRss);
    state.now = secondsSince(start);
    state.trend = analyzer.analyze(state.history.overall());
    return result;
}

}  // namespace memscope
