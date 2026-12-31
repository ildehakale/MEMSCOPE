#include "report/profile_export.hpp"

#include <algorithm>
#include <filesystem>
#include <map>

#include "core/messages.hpp"
#include "report/html_template.hpp"
#include "report/json_writer.hpp"

namespace memscope {
namespace {

using Metric = std::uint64_t AllocationSite::*;

const std::map<std::string, Metric>& metrics() {
    static const std::map<std::string, Metric> table = {{"live", &AllocationSite::liveBytes},
                                                        {"lost", &AllocationSite::lostBytes},
                                                        {"peak", &AllocationSite::peakBytes},
                                                        {"total", &AllocationSite::totalBytes},
                                                        {"temporary", &AllocationSite::temporaryCount}};
    return table;
}

// Outermost call first, as flame graphs expect.
std::vector<std::string> framesOf(const AllocationSite& site) {
    std::vector<std::string> names;
    for (const auto& frame : site.frames) {
        const std::string module = std::filesystem::path(frame.module).filename().string();
        if (module.find("memscope_agent") != std::string::npos) continue;
        std::string name = frame.function.empty() ? module + "+0x" + frame.offset : frame.function;
        std::replace(name.begin(), name.end(), ';', ':');
        names.push_back(std::move(name));
    }
    std::reverse(names.begin(), names.end());
    return names;
}

void replaceAll(std::string& text, const std::string& from, const std::string& to) {
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size())
        text.replace(at, from.size(), to);
}

void writeLabels(JsonWriter& json) {
    // Key used by the page -> text in the chosen language.
    static const std::pair<const char*, const char*> kLabels[] = {
        {"peak", "Peak memory"}, {"heapPeak", "Heap peak"}, {"leaked", "Leaked"}, {"allocations", "Allocations"},
        {"errors", "Heap errors"}, {"timeline", "Physical memory over time"}, {"limit", "limit"},
        {"flame", "Where memory is allocated"}, {"mPeak", "Live at peak"}, {"mLost", "Leaked"},
        {"mLive", "Still live"}, {"mTotal", "Total allocated"}, {"mTemporary", "Temporary allocations"},
        {"sites", "Allocation sites"}, {"function", "Function"}, {"location", "Location"}, {"blocks", "Blocks"},
        {"table", "Show data table"}, {"time", "Time (s)"}, {"memory", "Memory"},
        {"reset", "Reset zoom"}, {"empty", "No data for this metric."}, {"allocated", "allocated at"},
        {"released", "released at"}, {"hint", "Click a frame to zoom in."}};
    json.key("labels").open('{');
    for (const auto& [key, english] : kLabels) json.key(key).text(t(english));
    json.close('}');
}

}  // namespace

bool isMetric(const std::string& name) { return metrics().count(name) != 0; }

std::string toFoldedStacks(const std::vector<AgentReport>& reports, const std::string& metric) {
    const Metric field = metrics().at(metric);
    std::map<std::string, std::uint64_t> stacks;
    for (const auto& report : reports)
        for (const auto& site : report.sites) {
            if (site.*field == 0) continue;
            std::string line = std::filesystem::path(report.executable).filename().string();
            for (const auto& name : framesOf(site)) line += ';' + name;
            stacks[line] += site.*field;
        }
    std::string out;
    for (const auto& [stack, value] : stacks) out += stack + ' ' + std::to_string(value) + '\n';
    return out;
}

std::string toHtml(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict) {
    const MonitorState& state = result.state;
    JsonWriter json;
    json.open('{');
    writeLabels(json);
    json.key("title").text(state.label);
    json.key("peak").number(state.peak);
    json.key("limit").number(state.limit.value_or(0));
    json.key("limitExceeded").boolean(verdict.limitExceeded);
    json.key("lostBytes").number(verdict.lostBytes);
    json.key("exactLeaks").boolean(std::any_of(reports.begin(), reports.end(),
                                               [](const auto& r) { return r.final && !r.sampleInterval; }));
    json.key("lostBlocks").number(verdict.lostCount);
    json.key("samples").open('[');
    // A browser needs no more points than pixels.
    const auto& samples = state.history.overall();
    const std::size_t step = samples.size() / 1000 + 1;
    for (std::size_t i = 0; i < samples.size(); i += step) {
        const auto end = std::min(samples.size(), i + step);
        std::uint64_t highest = 0;
        for (std::size_t k = i; k < end; ++k) highest = std::max(highest, samples[k].rss);
        json.open('[').number(samples[i].seconds);
        json.number(highest);
        json.close(']');
    }
    json.close(']');

    std::uint64_t heapPeak = 0, allocations = 0;
    json.key("errors").open('[');
    for (const auto& report : reports) {
        heapPeak += report.peakBytes;
        allocations += report.allocations;
        for (const auto& error : report.errors) {
            json.open('{');
            json.key("kind").text(error.kind == "mismatch" ? error.allocatedBy + " / " + releaseName(error) : error.kind);
            json.key("allocated").text(describe(userFrame(error.allocation)));
            json.key("released").text(error.release.empty() ? "" : describe(userFrame(error.release)));
            json.close('}');
        }
    }
    json.close(']');
    json.key("heapPeak").number(heapPeak);
    json.key("allocations").number(allocations);

    json.key("sites").open('[');
    for (const auto& report : reports)
        for (const auto& site : report.sites) {
            const StackFrame* frame = userFrame(site.frames);
            json.open('{');
            json.key("stack").open('[');
            json.text(std::filesystem::path(report.executable).filename().string());
            for (const auto& name : framesOf(site)) json.text(name);
            json.close(']');
            json.key("function").text(frame ? frame->function : "");
            json.key("location").text(frame ? frame->location : "");
            json.key("live").number(site.liveBytes);
            json.key("lost").number(site.lostBytes);
            json.key("peak").number(site.peakBytes);
            json.key("total").number(site.totalBytes);
            json.key("temporary").number(site.temporaryCount);
            json.key("blocks").number(site.totalCount);
            json.close('}');
        }
    json.close(']');
    json.close('}');

    std::string data = json.str();
    replaceAll(data, "<", "\\u003c");  // cannot close the script element
    std::string page = kHtmlTemplate;
    replaceAll(page, "@@LANG@@", language() == Language::Turkish ? "tr" : "en");
    const std::size_t slot = page.find("@@DATA@@");
    return page.replace(slot, 8, data);
}

}  // namespace memscope
