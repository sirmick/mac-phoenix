#pragma once
#include "machine.h"
#include <ControlMgr.h>
#include <DialogMgr.h>
#include <WindowMgr.h>
#include <quickdraw/cquick.h>
#include <rsys/process.h>
#include <algorithm>
#include <cstring>
#include <set>

namespace aux68k
{
// The two lists and navigation for Commando's DITL 4000. All paths
// come from the same private file map that open and exec consult.
struct Picker
{
    uint32_t dialog = 0;
    std::string directory = "/", prefix;
    std::vector<std::string> entries, selected;
    int cursor = 0, removeAt = 0, pressed = 0;
    bool allocating = false;
    std::vector<uint32_t> pointers;
    enum Result { wait, cancel, accept };

    void list(const FileTree &tree)
    {
        entries.clear();
        auto dir = directory == "/" ? directory : directory.substr(0, directory.size() - 1);
        for (const auto &name : tree.children(dir))
            entries.push_back(tree.isDir(directory + name) ? name + "/" : name);
        prefix.clear();
        cursor = 0;
    }

    static Executor::ControlHandle control(Executor::DialogPtr dp, int n)
    {
        using namespace Executor;
        GUEST<Handle> item{};
        GUEST<INTEGER> kind{};
        C_GetDialogItem(dp, n, &kind, &item, nullptr);
        return (kind & ctrlItem) ? reinterpret_cast<ControlHandle>(item.get()) : nullptr;
    }

    static void label(Executor::DialogPtr dp, int n, std::string title)
    {
        using namespace Executor;
        Str255 s{};
        s[0] = title.size();
        memcpy(s + 1, title.data(), s[0]);
        C_SetControlTitle(control(dp, n), s);
    }

    bool setup(Executor::DialogPtr dp, const FileTree &tree)
    {
        using namespace Executor;
        for (int n : {1, 2, 3, 5, 6, 11, 12, 15, 16, 18})
            if (!control(dp, n)) return false;
        for (int n : {1, 2, 11, 12}) C_HideControl(control(dp, n));
        label(dp, 5, "Up");
        label(dp, 6, "Root");
        list(tree);
        C_ShowWindow(dp);
        return true;
    }

    static void text(int x, int y, std::string s)
    {
        Executor::C_MoveTo(x, y);
        Executor::C_DrawText(s.data(), 0, s.size());
    }

    static void rows(int top, int count, const std::vector<std::string> &names, int index)
    {
        using namespace Executor;
        Rect r{};
        C_SetRect(&r, 12, top, 246, top + count * 16 + 2);
        C_EraseRect(&r);
        C_FrameRect(&r);
        int first = index / count * count;
        for (int i = 0; i < count && first + i < int(names.size()); ++i)
        {
            int y = top + 1 + i * 16;
            auto name = names[first + i];
            if (name.size() > 36) name = "..." + name.substr(name.size() - 33);
            text(18, y + 12, name);
            if (first + i == index)
            {
                C_SetRect(&r, 13, y, 245, y + 16);
                C_InvertRect(&r);
            }
        }
    }

    void draw(Executor::DialogPtr dp)
    {
        using namespace Executor;
        C_TextFont(4);
        C_TextSize(9);
        Rect r{};
        C_SetRect(&r, 10, 4, 346, 36);
        C_EraseRect(&r);
        text(12, 17, directory.size() > 47 ? "..." + directory.substr(directory.size() - 44) : directory);
        text(12, 32, "Files    " + std::to_string(entries.empty() ? 0 : cursor + 1) + " of " + std::to_string(entries.size()));
        rows(39, 9, entries, cursor);
        text(12, 216, "Selected files");
        rows(231, 4, selected, removeAt);
        label(dp, 18, !entries.empty() && entries[cursor].back() == '/' ? "Open" : "Add");
        C_HiliteControl(control(dp, 5), directory == "/" ? 255 : 0);
        C_HiliteControl(control(dp, 15), selected.empty() ? 255 : 0);
        bool add = !entries.empty() && (entries[cursor].back() == '/' ||
            (entries[cursor].size() <= 63 && directory.size() + entries[cursor].size() <= 255 &&
             std::find(selected.begin(), selected.end(), directory + entries[cursor]) == selected.end()));
        C_HiliteControl(control(dp, 18), add ? 0 : 255);
        C_HiliteControl(control(dp, 16), selected.empty() ? 255 : 0);
    }

    Result poll(Executor::DialogPtr dp, const FileTree &tree)
    {
        using namespace Executor;
        ThePortGuard guard(dp);
        EventRecord e{};
        if (!ROMlib_coff_event(everyEvent, &e)) return wait;
        if (e.what == updateEvt)
        {
            if (guest_cast<WindowPtr>(e.message) != dp) return wait;
            C_BeginUpdate(dp);
            C_UpdateDialog(dp, dp->visRgn);
            draw(dp);
            C_EndUpdate(dp);
            return wait;
        }
        int action = 0;
        if (e.what == keyDown || e.what == autoKey)
        {
            auto ch = e.message & 255;
            if (ch == 27 || (ch == '.' && (e.modifiers & cmdKey))) return cancel;
            if (ch == 13 || ch == 3) action = 18;
            else if (ch == 8) action = 5;
            else if (ch == 30 || ch == 31)
            {
                if (!entries.empty()) cursor = std::clamp(cursor + (ch == 30 ? -1 : 1), 0, int(entries.size()) - 1);
                prefix.clear();
            }
            else if (ch >= 32 && ch < 127)
            {
                auto query = prefix + char(ch);
                auto it = std::find_if(entries.begin(), entries.end(), [&](const auto &s) {
                    return s.compare(0, query.size(), query) == 0;
                });
                if (it != entries.end()) { cursor = it - entries.begin(); prefix = query; }
                else prefix.clear();
            }
        }
        else if (e.what == mouseDown || e.what == mouseUp)
        {
            GUEST<Point> point = e.where;
            C_GlobalToLocal(&point);
            auto p = point.get();
            auto n = C_FindDialogItem(dp, p) + 1;
            if (e.what == mouseDown)
            {
                if (p.h >= 13 && p.h < 245 && p.v >= 40 && p.v < 184)
                {
                    int row = cursor / 9 * 9 + (p.v - 40) / 16;
                    if (row < int(entries.size())) cursor = row;
                    prefix.clear();
                }
                else if (p.h >= 13 && p.h < 245 && p.v >= 232 && p.v < 296)
                {
                    int row = removeAt / 4 * 4 + (p.v - 232) / 16;
                    if (row < int(selected.size())) removeAt = row;
                }
                else if (auto c = n ? control(dp, n) : nullptr; c && (*c)->contrlHilite != 255)
                {
                    pressed = n;
                    C_HiliteControl(c, 10);
                }
            }
            else if (pressed)
            {
                C_HiliteControl(control(dp, pressed), 0);
                if (n == pressed) action = n;
                pressed = 0;
            }
        }
        else return wait;
        if (action == 3) return cancel;
        if (action == 16 && !selected.empty()) return accept;
        if (action == 5 || action == 6)
        {
            directory = action == 6 || directory == "/" ? "/" :
                directory.substr(0, directory.rfind('/', directory.size() - 2) + 1);
            list(tree);
        }
        if (action == 15 && !selected.empty())
        {
            selected.erase(selected.begin() + removeAt);
            removeAt = std::max(0, removeAt - 1);
        }
        if (action == 18 && !entries.empty() && (*control(dp, 18))->contrlHilite != 255)
        {
            auto path = directory + entries[cursor];
            if (path.back() == '/') { directory = path; list(tree); }
            else if (tree.fs.count(path))
            {
                selected.push_back(path);
                removeAt = selected.size() - 1;
            }
        }
        draw(dp);
        return wait;
    }
};
}
