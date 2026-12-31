#include <filesystem>
#include <fstream>

#include "analysis/analyzer.hpp"
#include "cli/arguments.hpp"
#include "cli/config_file.hpp"
#include "core/messages.hpp"
#include "report/baseline.hpp"
#include "report/heap_growth.hpp"
#include "report/json.hpp"
#include "report/profile_export.hpp"
#include "report/sarif.hpp"
#include "test.hpp"

using namespace memscope;

namespace {

bool parses(const std::string& text) {
    try {
        JsonValue::parse(text);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

ScanReport scan(const std::string& code) { return StaticAnalyzer(defaultRules()).analyze("root", {{"a.cpp", code}}); }

std::size_t findings(const std::string& code) { return scan(code).findings.size(); }

AgentReport snapshot(std::uint64_t bytes, const std::string& offset = "10") {
    AgentReport report;
    report.pid = 1;
    AllocationSite site;
    site.liveBytes = bytes;
    site.liveCount = bytes / 10;
    site.frames = {{"app", offset, "leak", "a.cpp:3"}, {"app", "20", "main", "a.cpp:9"}};
    report.sites = {site};
    return report;
}

}  // namespace

TEST(json_round_trip) {
    const JsonValue value = JsonValue::parse(R"({"a":[1,-2.5e3,{"b":"x\n\"\u0041ş"}],"ok":true,"none":null})");
    CHECK_EQ(value["a"].items().size(), 3u);
    CHECK_EQ(value["a"].items()[1].number(), -2500.0);
    CHECK_EQ(value["a"].items()[2]["b"].text(), "x\n\"Aş");
    CHECK_EQ(value["ok"].number(), 1.0);
    CHECK_EQ(value["missing"]["deeper"].text(), "");
}

TEST(json_rejects_garbage) {
    for (const char* text : {"", "{", "[1,", "{\"a\"}", "\"open", "tru", "[1] x", "\"\\", "\"\\u12", "{1:2}"}) CHECK(!parses(text));
    CHECK(!parses(std::string(100000, '[')));  // must not overflow the stack
}

TEST(baseline_tolerance) {
    const auto before = JsonValue::parse(R"({"kind":"scan","total":{"total_bytes":100000}})");
    const auto slightly = JsonValue::parse(R"({"kind":"scan","total":{"total_bytes":109000}})");
    const auto more = JsonValue::parse(R"({"kind":"scan","total":{"total_bytes":120000}})");
    CHECK(!BaselineComparator(10).compare(before, slightly).regressed());
    CHECK(BaselineComparator(10).compare(before, more).regressed());
    CHECK(BaselineComparator(0).compare(before, slightly).regressed());
    CHECK(!BaselineComparator(10).compare(more, before).regressed());
}

TEST(baseline_counts_identical_findings) {
    const std::string one = "void f(){ int* p = new int; }", two = one + " void g(){ int* p = new int; }";
    const auto before = JsonValue::parse(toJson(scan(one))), after = JsonValue::parse(toJson(scan(two)));
    CHECK_EQ(BaselineComparator(10).compare(before, after).added.size(), 1u);
    CHECK_EQ(BaselineComparator(10).compare(after, before).removed.size(), 1u);
}

TEST(baseline_rejects_other_kinds) {
    bool failed = false;
    try {
        BaselineComparator(10).compare(JsonValue::parse(R"({"kind":"run"})"), JsonValue::parse(R"({"kind":"scan"})"));
    } catch (const std::exception&) {
        failed = true;
    }
    CHECK(failed);
}

TEST(ignore_comments) {
    CHECK_EQ(findings("void f(){ int* p = new int; }"), 1u);
    CHECK_EQ(findings("void f(){ int* p = new int; } // memscope-ignore"), 0u);
    CHECK_EQ(findings("void f(){\n/* memscope-ignore: local-leak */\nint* p = new int; }"), 0u);
    CHECK_EQ(findings("void f(){ int* p = new int; } // memscope-ignore: large-stack"), 1u);
    CHECK_EQ(findings("// memscope-ignore\n\nvoid f(){ int* p = new int; }"), 1u);
    CHECK_EQ(findings("// memscope-ignore-file\n\n\nvoid f(){ int* p = new int; }"), 0u);
}

TEST(resource_leak_rule) {
    CHECK_EQ(findings("void f(){ FILE* f = fopen(\"a\",\"r\"); fgetc(f); }"), 1u);
    CHECK_EQ(findings("void f(){ FILE* f = std::fopen(\"a\",\"r\"); std::fclose(f); }"), 0u);
    CHECK_EQ(findings("FILE* f(){ FILE* f = fopen(\"a\",\"r\"); return f; }"), 0u);
    CHECK_EQ(findings("void f(){ FILE* f = fopen(\"a\",\"r\"); keep(f); }"), 0u);
    CHECK_EQ(findings("void f(){ std::unique_ptr<FILE, C> f(fopen(\"a\",\"r\")); }"), 0u);
}

TEST(exact_layouts_win) {
    StaticAnalyzer analyzer(defaultRules());
    analyzer.useLayouts({{"A", TypeLayout{48, 8, 40, false, false}}});
    const ScanReport report = analyzer.analyze("root", {{"a.cpp", "struct A { Unknown x; }; A global;"}});
    CHECK_EQ(report.total.staticBytes, 48u);
    CHECK(report.exactSizes);
}

TEST(sarif_has_required_fields) {
    const auto sarif = JsonValue::parse(toSarif(scan("void f(){ int* p = new int; int* p2 = new int; }"), "root"));
    const JsonValue& run = sarif["runs"].items()[0];
    CHECK_EQ(run["tool"]["driver"]["rules"].items().size(), 1u);
    CHECK_EQ(run["results"].items().size(), 2u);
    const auto& results = run["results"].items();
    CHECK(results[0]["partialFingerprints"]["memscope/v1"].text() != results[1]["partialFingerprints"]["memscope/v1"].text());
    CHECK(!results[0]["message"]["text"].text().empty());
}

TEST(snapshots_show_growth_only) {
    CHECK_EQ(compareSnapshots({snapshot(100)}, {snapshot(100)}).size(), 0u);
    CHECK_EQ(compareSnapshots({snapshot(100)}, {snapshot(40)}).size(), 0u);
    const auto growth = compareSnapshots({snapshot(100)}, {snapshot(350)});
    CHECK_EQ(growth.size(), 1u);
    CHECK_EQ(growth[0].site.liveBytes, 250u);
    CHECK_EQ(growth[0].site.liveCount, 25u);
    CHECK_EQ(compareSnapshots({snapshot(100)}, {snapshot(70, "99")})[0].site.liveBytes, 70u);
}

TEST(folded_stacks_start_at_main) {
    AgentReport report = snapshot(64);
    report.executable = "/bin/app";
    CHECK_EQ(toFoldedStacks({report}, "live"), "app;main;leak 64\n");
    CHECK_EQ(toFoldedStacks({report}, "lost"), "");
}

TEST(html_escapes_data) {
    MonitorResult result;
    result.state.label = "</script><b>";
    const std::string page = toHtml(result, {}, Verdict{});
    CHECK_EQ(page.find("</script><b>"), std::string::npos);
}

TEST(messages_fall_back_to_english) {
    setLanguage(Language::Turkish);
    CHECK_EQ(t("{} blocks", {"3"}), "3 blok");
    CHECK_EQ(t("not in the catalog {}", {"x"}), "not in the catalog x");
    // Every translation keeps the same number of placeholders.
    for (const auto& [english, turkish] : turkishCatalog()) {
        auto slots = [](const std::string& text) {
            int count = 0;
            for (std::size_t at = 0; (at = text.find("{}", at)) != std::string::npos; at += 2) ++count;
            return count;
        };
        CHECK_EQ(slots(turkish), slots(english));
    }
    setLanguage(Language::English);
}

TEST(config_defaults_do_not_override) {
    Arguments args({"--limit", "5MB", "--ignore", "a"}, {"limit", "ignore", "top"}, {"strict"});
    args.addDefaults({{"limit", "1MB"}, {"ignore", "b"}, {"top", "3"}, {"strict", "true"}, {"other", "x"}},
                     {"limit", "ignore", "top"}, {"strict"});
    CHECK_EQ(*args.value("limit"), "5MB");
    CHECK_EQ(args.all("ignore").size(), 2u);
    CHECK_EQ(*args.value("top"), "3");
    CHECK(args.has("strict"));
    CHECK(!args.has("other"));
}
