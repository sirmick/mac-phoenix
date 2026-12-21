#pragma once
#include <QuickDraw.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace aux68k
{
// Text cells for the plain startup stream used by CommandShell. All
// addresses here are guest identifiers. There is no host PTY or driver.
struct TerminalTool
{
    uint32_t owner, config, oldConfig;
    bool invisible, active = false;
    Executor::Rect view{};
    int rows = 0, cols = 0, row = 0, col = 0;
    std::vector<std::string> lines;

    TerminalTool(uint32_t window, uint32_t current, uint32_t old, bool hidden)
        : owner(window), config(current), oldConfig(old), invisible(hidden) {}

    void resize(Executor::Rect bounds, int width)
    {
        // Nine-point VT100: 6 by 11 cells, three pixels of slop per edge.
        rows = std::clamp((int(bounds.bottom) - bounds.top - 6) / 11, 1, 100);
        cols = std::clamp(width, 1, 160);
        view = bounds;
        view.right = int(view.left) + cols * 6 + 6;
        view.bottom = int(view.top) + rows * 11 + 6;
        lines.resize(rows);
        for (auto &line : lines)
            if (int(line.size()) > cols) line.resize(cols);
        row = std::min(row, rows - 1);
        col = std::min(col, cols - 1);
    }

    bool stream(std::string_view data, bool wrap)
    {
        // Reject unsupported control sequences before modifying any cell.
        for (unsigned char ch : data)
            if (ch < 32 && (ch < 8 || ch > 10) && ch != 13) return false;
        auto down = [&] {
            if (++row == rows)
            {
                lines.erase(lines.begin());
                lines.emplace_back();
                --row;
            }
        };
        for (char ch : data)
        {
            if (ch == '\r') col = 0;
            else if (ch == '\n') down();
            else if (ch == '\b') col = std::max(0, col - 1);
            else if (ch == '\t') col = std::min(cols - 1, (col + 8) & ~7);
            else
            {
                if (col >= cols && wrap) { col = 0; down(); }
                auto &line = lines[row];
                col = std::min(cols - 1, col);
                if (int(line.size()) <= col) line.resize(col + 1, ' ');
                line[col++] = ch;
            }
        }
        return true;
    }
};
} // namespace aux68k
