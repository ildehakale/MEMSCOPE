#include "ui/line_chart.hpp"

#include <algorithm>
#include <cmath>

#include "core/units.hpp"

namespace memscope {
namespace {

class Canvas {
public:
    Canvas(int columns, int rows, bool ascii)
        : columns_(columns), rows_(rows), ascii_(ascii),
          masks_(static_cast<std::size_t>(columns * rows)), colors_(masks_.size(), Color::None) {}

    int dotsX() const { return columns_ * (ascii_ ? 1 : 2); }
    int dotsY() const { return rows_ * (ascii_ ? 1 : 4); }

    void dot(int x, int y, Color color) {
        if (x < 0 || y < 0 || x >= dotsX() || y >= dotsY()) return;
        static constexpr int kBits[4][2] = {{0x01, 0x08}, {0x02, 0x10}, {0x04, 0x20}, {0x40, 0x80}};
        const int cx = ascii_ ? x : x / 2, cy = ascii_ ? y : y / 4;
        const auto index = static_cast<std::size_t>(cy * columns_ + cx);
        masks_[index] |= ascii_ ? 1 : kBits[y % 4][x % 2];
        colors_[index] = std::max(colors_[index], color);
    }

    // Bresenham
    void line(int x0, int y0, int x1, int y1, Color color) {
        const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
        const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
        for (int error = dx + dy;;) {
            dot(x0, y0, color);
            if (x0 == x1 && y0 == y1) return;
            const int twice = 2 * error;
            if (twice >= dy) error += dy, x0 += sx;
            if (twice <= dx) error += dx, y0 += sy;
        }
    }

    // The caller decides what an empty cell looks like.
    template <class Empty>
    std::string row(int y, const Terminal& terminal, Empty empty) const {
        std::string out;
        for (int x = 0; x < columns_; ++x) {
            const auto index = static_cast<std::size_t>(y * columns_ + x);
            out += masks_[index] ? terminal.paint(colors_[index], glyph(masks_[index])) : empty(x);
        }
        return out;
    }

private:
    std::string glyph(int mask) const {
        if (ascii_) return "*";
        const int code = 0x2800 + mask;
        return {static_cast<char>(0xE0 | (code >> 12)), static_cast<char>(0x80 | ((code >> 6) & 0x3F)),
                static_cast<char>(0x80 | (code & 0x3F))};
    }

    int columns_, rows_;
    bool ascii_;
    std::vector<int> masks_;
    std::vector<Color> colors_;
};

Color levelColor(double value, const std::optional<double>& limit) {
    if (!limit) return Color::Cyan;
    if (value > *limit) return Color::Red;
    return value > *limit * 0.8 ? Color::Yellow : Color::Green;
}

}  // namespace

double niceCeiling(double bytes) {
    double unit = 1;
    while (bytes / unit >= 1024) unit *= 1024;
    const double value = std::max(bytes / unit, 1e-9);
    for (const double step : {1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 96.0, 128.0, 192.0, 256.0, 384.0, 512.0, 768.0})
        if (value <= step) return step * unit;
    return 1024 * unit;
}

std::vector<std::string> LineChart::render(const ChartSpec& spec) const {
    constexpr int kAxis = 10;
    const bool ascii = terminal_.ascii();
    const int columns = std::max(spec.width - kAxis - 2, 10);
    const int rows = std::max(spec.height, 3);
    Canvas canvas(columns, rows, ascii);
    const double yMax = std::max(spec.yMax, 1.0), span = std::max(spec.xMax - spec.xMin, 1e-9);

    auto toX = [&](double x) {
        return static_cast<int>(std::lround((x - spec.xMin) / span * (canvas.dotsX() - 1)));
    };
    auto toY = [&](double y) {
        return static_cast<int>(std::lround((1 - std::clamp(y / yMax, 0.0, 1.0)) * (canvas.dotsY() - 1)));
    };

    for (std::size_t i = 1; i < spec.points.size(); ++i) {
        const ChartPoint& a = spec.points[i - 1];
        const ChartPoint& b = spec.points[i];
        if (toX(b.x) < 0) continue;
        // Clip segments that start left of the window.
        ChartPoint from = a;
        if (a.x < spec.xMin && b.x > a.x) {
            from.y = a.y + (b.y - a.y) * (spec.xMin - a.x) / (b.x - a.x);
            from.x = spec.xMin;
        }
        canvas.line(toX(from.x), toY(from.y), toX(b.x), toY(b.y), levelColor(std::max(from.y, b.y), spec.limit));
    }

    const int perRow = ascii ? 1 : 4;
    const int limitRow = spec.limit && *spec.limit <= yMax ? toY(*spec.limit) / perRow : -1;
    int headX = -1, headY = -1;
    if (spec.showHead && !spec.points.empty()) {
        headX = std::clamp(toX(spec.points.back().x) / (ascii ? 1 : 2), 0, columns - 1);
        headY = toY(spec.points.back().y) / perRow;
    }

    std::vector<std::string> out;
    for (int y = 0; y < rows; ++y) {
        const bool isLimit = y == limitRow;
        const bool labelled = y == 0 || y == rows - 1 || (rows > 6 && y == rows / 2);
        const double value = yMax * (rows - 1 - y) / (rows - 1);
        std::string label;
        if (isLimit) label = terminal_.paint(Color::Red, padLeft(formatBytes(*spec.limit), kAxis));
        else label = terminal_.paint(Color::Dim, padLeft(labelled ? formatBytes(value) : "", kAxis));

        const std::string tick = ascii ? (labelled ? "+" : "|") : (labelled || isLimit ? "┤" : "│");
        std::string line = canvas.row(y, terminal_, [&](int x) -> std::string {
            if (!isLimit || x % 2) return " ";
            return terminal_.paint(Color::Red, ascii ? "-" : "╌");
        });
        if (y == headY) {
            const std::string head = terminal_.paint(spec.pulse ? Color::Bold : levelColor(spec.points.back().y, spec.limit),
                                                     ascii ? "O" : "●");
            line = fit(line, headX) + head;  // always empty past the head
        }
        out.push_back(label + " " + terminal_.paint(Color::Dim, tick) + line);
    }
    return out;
}

}  // namespace memscope
