#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "ui/terminal.hpp"

namespace memscope {

struct ChartPoint {
    double x = 0;
    double y = 0;
};

struct ChartSpec {
    std::vector<ChartPoint> points;
    double xMin = 0;
    double xMax = 1;
    double yMax = 1;
    std::optional<double> limit;
    bool showHead = false;  // dot at the end of the line
    bool pulse = false;     // blinking head
    int width = 80;
    int height = 12;
};

// Line chart made of Braille dots (2x4 per cell).
class LineChart {
public:
    explicit LineChart(const Terminal& terminal) : terminal_(terminal) {}
    std::vector<std::string> render(const ChartSpec& spec) const;

private:
    const Terminal& terminal_;
};

// Rounds the scale up to a readable value.
double niceCeiling(double bytes);

}  // namespace memscope
