#include "report/json.hpp"
#include "core/messages.hpp"
#include "report/json_writer.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace memscope {

void JsonWriter::separate() {
    if (!first_) out_ << ',';
    first_ = false;
}

JsonWriter& JsonWriter::open(char bracket) {
    separate();
    out_ << bracket;
    first_ = true;
    return *this;
}

JsonWriter& JsonWriter::close(char bracket) {
    out_ << bracket;
    first_ = false;
    return *this;
}

JsonWriter& JsonWriter::key(const char* name) {
    separate();
    out_ << '"' << name << "\":";
    first_ = true;
    return *this;
}

void JsonWriter::text(const std::string& value) {
    separate();
    out_ << '"';
    for (const char c : value) {
        if (c == '"' || c == '\\') {
            out_ << '\\' << c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof buffer, "\\u%04x", static_cast<unsigned>(c));
            out_ << buffer;
        } else {
            out_ << c;
        }
    }
    out_ << '"';
}

namespace {

void write(JsonWriter& json, const ComponentUsage& c) {
    json.open('{');
    json.key("name").text(c.name);
    json.key("files").number(c.files);
    json.key("lines").number(c.lines);
    json.key("static_bytes").number(c.staticBytes);
    json.key("stack_bytes").number(c.stackBytes);
    json.key("heap_bytes").number(c.heapBytes);
    json.key("total_bytes").number(c.total());
    json.key("findings").number(c.findings);
    json.key("unresolved").number(c.unresolved);
    json.close('}');
}

const char* name(Severity severity) {
    return severity == Severity::High ? "high" : severity == Severity::Warning ? "warning" : "info";
}

const char* name(LeakStatus status) {
    switch (status) {
        case LeakStatus::None: return "none";
        case LeakStatus::Suspected: return "suspected";
        case LeakStatus::Confirmed: return "confirmed";
        default: return "unknown";
    }
}

}  // namespace

std::string toJson(const ScanReport& report) {
    JsonWriter json;
    json.open('{');
    json.key("kind").text("scan");
    json.key("root").text(report.root);
    json.key("suppressed").number(report.suppressed);
    json.key("total");
    write(json, report.total);
    json.key("components").open('[');
    for (const auto& component : report.components) write(json, component);
    json.close(']');
    json.key("types").open('[');
    for (const auto& type : report.types) {
        json.open('{');
        json.key("name").text(type.name);
        json.key("file").text(type.file);
        json.key("line").number(type.line);
        json.key("size").number(type.size);
        json.key("padding_waste").number(type.waste());
        json.close('}');
    }
    json.close(']');
    json.key("findings").open('[');
    for (const auto& finding : report.findings) {
        json.open('{');
        json.key("severity").text(name(finding.severity));
        json.key("rule").text(finding.rule);
        json.key("file").text(finding.file);
        json.key("line").number(finding.line);
        json.key("subject").text(finding.subject);
        json.key("message").text(finding.message);
        json.key("advice").text(finding.advice);
        json.close('}');
    }
    json.close(']');
    json.close('}');
    return json.str();
}

std::string toJson(const MonitorResult& result, const std::vector<AgentReport>& reports, const Verdict& verdict) {
    const MonitorState& state = result.state;
    JsonWriter json;
    json.open('{');
    json.key("kind").text("run");
    json.key("target").text(state.label);
    json.key("duration_seconds").number(state.now);
    json.key("peak_rss_bytes").number(state.peak);
    json.key("last_rss_bytes").number(state.last.rss);
    json.key("last_virtual_bytes").number(state.last.virtualSize);
    if (state.limit) json.key("limit_bytes").number(*state.limit);
    json.key("limit_exceeded").boolean(verdict.limitExceeded);
    json.key("leak").text(name(verdict.leak));
    json.key("lost_bytes").number(verdict.lostBytes);
    json.key("lost_blocks").number(verdict.lostCount);
    json.key("growth_bytes_per_second").number(state.trend.bytesPerSecond);
    if (result.exit) json.key("target_exit_code").number(result.exit->code);
    json.key("heap_errors").number(verdict.heapErrors);
    json.key("exit_code").number(verdict.exitCode());
    json.key("processes").open('[');
    for (const auto& report : reports) {
        json.open('{');
        json.key("executable").text(report.executable);
        json.key("pid").number(report.pid);
        json.key("final").boolean(report.final);
        json.key("heap_live_bytes").number(report.liveBytes);
        json.key("heap_peak_bytes").number(report.peakBytes);
        json.key("lost_bytes").number(report.lostBytes);
        json.key("allocations").number(report.allocations);
        json.key("frees").number(report.frees);
        json.key("temporary_allocations").number(report.temporary);
        json.key("sample_interval_bytes").number(report.sampleInterval);
        json.key("errors").open('[');
        for (const auto& error : report.errors) {
            json.open('{');
            json.key("kind").text(error.kind);
            json.key("allocated_by").text(error.allocatedBy);
            json.key("released_by").text(error.releasedBy);
            json.key("size").number(error.size);
            json.key("count").number(error.count);
            json.key("allocated_at").text(describe(userFrame(error.allocation)));
            if (!error.release.empty()) json.key("released_at").text(describe(userFrame(error.release)));
            json.close('}');
        }
        json.close(']');
        json.key("origins").open('[');
        for (const auto& origin : summarizeOrigins(report)) {
            json.open('{');
            json.key("function").text(origin.function);
            json.key("location").text(origin.location);
            json.key("live_bytes").number(origin.liveBytes);
            json.key("live_blocks").number(origin.liveCount);
            json.key("lost_bytes").number(origin.lostBytes);
            json.key("lost_blocks").number(origin.lostCount);
            json.key("peak_bytes").number(origin.peakBytes);
            json.key("total_bytes").number(origin.totalBytes);
            json.key("total_blocks").number(origin.totalCount);
            json.key("temporary_blocks").number(origin.temporaryCount);
            json.close('}');
        }
        json.close(']');
        json.close('}');
    }
    json.close(']');
    json.close('}');
    return json.str();
}

void writeText(const std::string& path, const std::string& text) {
    if (path == "-") {
        std::cout << text;
        return;
    }
    std::ofstream file(path, std::ios::binary);
    if (!(file << text)) throw std::runtime_error(t("cannot write {}", {path}));
}

}  // namespace memscope
