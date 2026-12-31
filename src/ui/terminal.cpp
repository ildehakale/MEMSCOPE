#include "ui/terminal.hpp"

#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace memscope {

Terminal::Terminal(bool ascii) : ascii_(ascii) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    const HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    interactive_ = _isatty(_fileno(stdout)) && GetConsoleMode(console, &mode) &&
                   SetConsoleMode(console, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    const char* term = std::getenv("TERM");
    interactive_ = ::isatty(STDOUT_FILENO) && term && std::string(term) != "dumb";
#endif
    colors_ = interactive_ && !std::getenv("NO_COLOR");
}

TerminalSize Terminal::size() const {
    TerminalSize size;
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        size.columns = info.srWindow.Right - info.srWindow.Left + 1;
        size.rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    }
#else
    winsize window{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &window) == 0 && window.ws_col > 0) {
        size.columns = window.ws_col;
        size.rows = window.ws_row;
    }
#endif
    return size;
}

std::string Terminal::paint(Color color, const std::string& text) const {
    static const char* const kCodes[] = {"", "2", "1", "32", "33", "31", "36", "35"};
    if (!colors_ || color == Color::None || text.empty()) return text;
    return std::string("\x1b[") + kCodes[static_cast<int>(color)] + "m" + text + "\x1b[0m";
}

void Terminal::write(const std::string& text) const {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

AlternateScreen::AlternateScreen(const Terminal& terminal) : terminal_(terminal) {
    terminal_.write("\x1b[?1049h\x1b[?25l\x1b[2J");
}
AlternateScreen::~AlternateScreen() { terminal_.write("\x1b[?25h\x1b[?1049l"); }

namespace {

// Advances past the next visible character or ANSI code.
std::size_t step(const std::string& text, std::size_t at, bool& visible) {
    visible = text[at] != '\x1b';
    if (!visible) {
        while (at < text.size() && text[at] != 'm') ++at;
        return at < text.size() ? at + 1 : at;
    }
    ++at;
    while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) ++at;
    return at;
}

}  // namespace

int displayWidth(const std::string& text) {
    int width = 0;
    for (std::size_t at = 0; at < text.size();) {
        bool visible = false;
        at = step(text, at, visible);
        width += visible;
    }
    return width;
}

std::string fit(const std::string& text, int width) {
    std::string out;
    int used = 0;
    for (std::size_t at = 0; at < text.size();) {
        bool visible = false;
        const std::size_t next = step(text, at, visible);
        // Color codes are kept even when text is cut.
        if (!visible || used < width) out.append(text, at, next - at);
        used += visible;
        at = next;
    }
    return out;
}

std::string repeat(const std::string& text, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) out += text;
    return out;
}

std::string pad(const std::string& text, int width) {
    return fit(text, width) + repeat(" ", width - displayWidth(text));
}

std::string padLeft(const std::string& text, int width) {
    return repeat(" ", width - displayWidth(text)) + fit(text, width);
}

}  // namespace memscope
