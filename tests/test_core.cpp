#include "cli/arguments.hpp"
#include "core/history.hpp"
#include "core/trend.hpp"
#include "core/units.hpp"
#include "report/verdict.hpp"
#include "test.hpp"

using namespace memscope;

namespace {

constexpr std::uint64_t kMb = 1024 * 1024;

template <class Fn>
Trend trendOf(Fn rssAt, int samples = 200) {
    std::vector<MemorySample> data;
    for (int i = 0; i < samples; ++i) {
        MemorySample s;
        s.seconds = i * 0.1;
        s.rss = s.rssFloor = rssAt(i);
        data.push_back(s);
    }
    return TrendAnalyzer().analyze(data);
}

}  // namespace

TEST(units_parse_and_format) {
    CHECK_EQ(parseBytes("64MB").value_or(0), 64 * kMb);
    CHECK_EQ(parseBytes("1.5k").value_or(0), 1536u);
    CHECK_EQ(parseBytes("4096").value_or(0), 4096u);
    CHECK(!parseBytes("abc"));
    CHECK(!parseBytes("-5MB"));
    CHECK(!parseBytes("0"));
    CHECK(!parseBytes("10 elma"));
    CHECK_EQ(formatBytes(1536), "1.5 KB");
    CHECK_EQ(formatBytes(-2048), "-2.0 KB");
}

TEST(trend_detects_steady_growth) {
    const Trend t = trendOf([](int i) { return 10 * kMb + static_cast<std::uint64_t>(i) * 100 * 1024; });
    CHECK(t.kind == TrendKind::Growing);
    CHECK(t.bytesPerSecond > 0.8 * kMb && t.bytesPerSecond < 1.2 * kMb);
}

TEST(trend_sees_leak_under_noise) {
    CHECK(trendOf([](int i) { return (10 + i % 7) * kMb + static_cast<std::uint64_t>(i) * 100 * 1024; }).kind ==
          TrendKind::Growing);
}

TEST(trend_ignores_noise_warmup_and_plateau) {
    CHECK(trendOf([](int i) { return (10 + i % 7) * kMb; }).kind == TrendKind::Stable);
    CHECK(trendOf([](int i) { return i < 40 ? static_cast<std::uint64_t>(i) * kMb : 40 * kMb; }).kind == TrendKind::Stable);
    CHECK(trendOf([](int i) { return std::min(i, 120) * kMb; }).kind == TrendKind::Stable);
    CHECK(trendOf([](int) { return kMb; }, 10).kind == TrendKind::Insufficient);
}

TEST(history_is_bounded_and_keeps_extremes) {
    History history(64, 5);
    for (int i = 0; i < 100000; ++i) {
        MemorySample s;
        s.seconds = i * 0.1;
        s.rss = i == 500 ? 999 : 100;
        history.add(s);
    }
    CHECK(history.overall().size() <= 64);
    CHECK(history.recent().size() <= 60);
    std::uint64_t peak = 0, floor = ~0ull;
    for (const auto& s : history.overall()) peak = std::max(peak, s.rss), floor = std::min(floor, s.rssFloor);
    CHECK_EQ(peak, 999u);
    CHECK_EQ(floor, 100u);
}

TEST(arguments_parse) {
    const Arguments args({"--limit=1MB", "--json", "-", "yol", "--", "app", "--limit"}, {"limit", "json"}, {"ascii"});
    CHECK_EQ(args.bytes("limit").value_or(0), kMb);
    CHECK_EQ(args.value("json").value_or(""), "-");
    CHECK_EQ(args.positional().size(), 1u);
    CHECK_EQ(args.command().size(), 2u);
    bool thrown = false;
    try {
        Arguments({"--limti", "1MB"}, {"limit"}, {});
    } catch (const UsageError&) {
        thrown = true;
    }
    CHECK(thrown);
}

TEST(verdict_prefers_exact_data) {
    MonitorResult result;
    result.state.trend.kind = TrendKind::Stable;
    AgentReport report;
    report.lostBytes = 10;
    CHECK_EQ(judge(result, {report}).exitCode(), kOk);  // an interim report is not proof
    report.final = true;
    CHECK_EQ(judge(result, {report}).exitCode(), kLeakFound);
    result.state.limit = 5;
    result.state.peak = 6;
    CHECK_EQ(judge(result, {report}).exitCode(), kLimitExceeded);
}
