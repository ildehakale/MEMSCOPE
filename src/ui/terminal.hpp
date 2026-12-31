#pragma once
#include <string>

namespace memscope {

struct TerminalSize {
    int columns = 80;
    int rows = 24;
};

enum class Color { None, Dim, Bold, Green, Yellow, Red, Cyan, Magenta };

// Handles output capabilities and coloring.
class Terminal {
public:
    explicit Terminal(bool ascii = false);

    bool interactive() const { return interactive_; }
    bool ascii() const { return ascii_; }
    TerminalSize size() const;
    std::string paint(Color color, const std::string& text) const;
    void write(const std::string& text) const;

private:
    bool interactive_ = false;
    bool colors_ = false;
    bool ascii_ = false;
};

// Separate screen for the dashboard; restored on exit.
class AlternateScreen {
public:
    explicit AlternateScreen(const Terminal& terminal);
    ~AlternateScreen();
    AlternateScreen(const AlternateScreen&) = delete;
    AlternateScreen& operator=(const AlternateScreen&) = delete;

private:
    const Terminal& terminal_;
};

// Width helpers aware of UTF-8 and ANSI codes.
int displayWidth(const std::string& text);
std::string fit(const std::string& text, int width);       // cut
std::string pad(const std::string& text, int width);       // cut + pad right
std::string padLeft(const std::string& text, int width);
std::string repeat(const std::string& text, int count);

}  // namespace memscope
