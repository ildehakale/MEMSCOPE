#include "report/sarif.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>

#include "report/json_writer.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

const char* levelOf(Severity severity) {
    return severity == Severity::High ? "error" : severity == Severity::Warning ? "warning" : "note";
}

// Survives line moves, so GitHub keeps tracking the same alert.
std::string fingerprint(const Finding& finding, int occurrence) {
    std::uint64_t hash = 14695981039346656037ULL;  // FNV-1a
    for (const char c : finding.rule + '\n' + finding.file + '\n' + finding.subject + '\n' + std::to_string(occurrence))
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    char text[20];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash));
    return text;
}

// Percent-encodes everything that is not plain in a URI path.
std::string toUri(const std::string& path) {
    std::string out;
    for (const char c : path) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x80 && (std::isalnum(byte) || std::string("-._~/").find(c) != std::string::npos)) {
            out += c;
            continue;
        }
        char text[4];
        std::snprintf(text, sizeof text, "%%%02X", byte);
        out += text;
    }
    return out;
}

}  // namespace

std::string toSarif(const ScanReport& report, const std::string& base) {
    // Scanning a single file: findings are relative to its folder.
    const fs::path root = fs::is_directory(report.root) ? fs::path(report.root) : fs::path(report.root).parent_path();
    std::map<std::string, const Finding*> rules;
    for (const auto& finding : report.findings) rules.emplace(finding.rule, &finding);

    JsonWriter json;
    json.open('{');
    json.key("$schema").text("https://json.schemastore.org/sarif-2.1.0.json");
    json.key("version").text("2.1.0");
    json.key("runs").open('[').open('{');
    json.key("tool").open('{').key("driver").open('{');
    json.key("name").text("memscope");
    json.key("semanticVersion").text(MEMSCOPE_VERSION);
    json.key("rules").open('[');
    for (const auto& [id, example] : rules) {
        json.open('{');
        json.key("id").text(id);
        json.key("shortDescription").open('{').key("text").text(id);
        json.close('}');
        json.key("help").open('{').key("text").text(example->advice);
        json.close('}');
        json.key("defaultConfiguration").open('{').key("level").text(levelOf(example->severity));
        json.close('}').close('}');
    }
    json.close(']').close('}').close('}');
    json.key("results").open('[');
    std::map<std::string, int> seen;
    for (const auto& finding : report.findings) {
        const int occurrence = seen[finding.rule + '\n' + finding.file + '\n' + finding.subject]++;
        json.open('{');
        json.key("ruleId").text(finding.rule);
        json.key("level").text(levelOf(finding.severity));
        json.key("message").open('{').key("text").text(finding.message + ". " + finding.advice);
        json.close('}');
        json.key("locations").open('[').open('{').key("physicalLocation").open('{');
        json.key("artifactLocation").open('{').key("uri").text(
            toUri((root / finding.file).lexically_relative(base).generic_string()));
        json.close('}');
        json.key("region").open('{').key("startLine").number(finding.line);
        json.close('}').close('}').close('}').close(']');
        json.key("partialFingerprints").open('{').key("memscope/v1").text(fingerprint(finding, occurrence));
        json.close('}').close('}');
    }
    json.close(']').close('}').close(']').close('}');
    return json.str();
}

}  // namespace memscope
