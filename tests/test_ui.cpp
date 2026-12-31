#include "core/units.hpp"
#include "test.hpp"
#include "ui/line_chart.hpp"

using namespace memscope;

TEST(text_width_handles_utf8_and_ansi) {
    const std::string text = "\x1b[31mşüphe\x1b[0m";
    CHECK_EQ(displayWidth(text), 5);
    CHECK_EQ(displayWidth(fit(text, 3)), 3);
    CHECK_EQ(displayWidth(pad(text, 9)), 9);
    CHECK_EQ(displayWidth(padLeft("ab", 6)), 6);
}

TEST(chart_has_exact_dimensions) {
    for (const bool ascii : {true, false}) {
        const Terminal terminal(ascii);
        ChartSpec spec;
        spec.points = {{-5, 10}, {0, 50}, {5, 250}, {10, 20}};
        spec.xMax = 10;
        spec.yMax = 200;
        spec.limit = 100;
        spec.showHead = true;
        spec.width = 60;
        spec.height = 9;
        const auto lines = LineChart(terminal).render(spec);
        CHECK_EQ(lines.size(), 9u);
        for (const auto& line : lines) CHECK(displayWidth(line) <= 60);
    }
}

TEST(scale_covers_value) {
    for (const double value : {1.0, 900.0, 1500.0, 5e6, 1.1e9}) {
        CHECK(niceCeiling(value) >= value);
        CHECK(niceCeiling(value) <= value * 2.01);
    }
}
