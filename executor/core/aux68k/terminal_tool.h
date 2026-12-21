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

    // mac2cs uses VT100 cursor addressing. A single escape sequence
    // may be split across PTY reads.
    enum class Parse { text, escape, csi } state = Parse::text;
    int first = 0, param = 0;
    bool second = false, privateMode = false, keypad = false;

    bool control(char ch)
    {
        if (state == Parse::escape)
        {
            state = Parse::text;
            if (ch == '=' || ch == '>') { keypad = ch == '='; return true; }
            if (ch != '[') return false;
            state = Parse::csi;
            first = param = 0;
            second = privateMode = false;
            return true;
        }
        if (ch == '?' && !second && !param) { privateMode = true; return true; }
        if (ch >= '0' && ch <= '9')
        {
            param = std::min(9999, param * 10 + ch - '0');
            return true;
        }
        if (ch == ';' && !second)
        {
            second = true;
            first = param;
            param = 0;
            return true;
        }
        state = Parse::text;
        if (privateMode) return !second && param == 1 && (ch == 'h' || ch == 'l');
        if (ch == 'H')
        {
            row = std::clamp((second ? first : param) - 1, 0, rows - 1);
            col = std::clamp(second ? param - 1 : 0, 0, cols - 1);
            return true;
        }
        if (second) return false;
        int n = std::max(1, param);
        switch (ch)
        {
            case 'A': row = std::max(0, row - n); break;
            case 'B': row = std::min(rows - 1, row + n); break;
            case 'C': col = std::min(cols - 1, col + n); break;
            case 'D': col = std::max(0, col - n); break;
            case 'J':
                if (param == 2) { for (auto &line : lines) line.clear(); break; }
                if (param) return false;
                for (int i = row + 1; i < rows; ++i) lines[i].clear();
                [[fallthrough]];
            case 'K':
                if (param) return false;
                if (int(lines[row].size()) > col) lines[row].resize(col);
                break;
            default: return false;
        }
        return true;
    }

    bool stream(std::string_view data, bool wrap)
    {
        if (!rows || !cols) return false;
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
            if (ch == 27) { state = Parse::escape; continue; }
            if (state != Parse::text)
            {
                if (!control(ch)) return false;
                continue;
            }
            if (ch == '\r') col = 0;
            else if (ch == '\n') down();
            else if (ch == '\b') col = std::max(0, col - 1);
            else if (ch == '\t') col = std::min(cols - 1, (col + 8) & ~7);
            else
            {
                if (uint8_t(ch) < 32) return false;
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
