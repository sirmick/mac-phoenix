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
// Commando's multi-file, existing-file and new-file dialogs. All paths
// come from the same private file map that open and exec consult.
struct Picker
{
    enum Mode { multiple, existing, save } mode = multiple;
    uint32_t dialog = 0;
    std::string leaf;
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
        for (const auto &name : tree.children(tree.resolve(dir)))
            entries.push_back(tree.isDir(tree.resolve(directory + name)) ? name + "/" : name);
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

    static Executor::Handle field(Executor::DialogPtr dp, int n)
    {
        using namespace Executor;
        GUEST<Handle> h{};
        GUEST<INTEGER> kind{};
        C_GetDialogItem(dp, n, &kind, &h, nullptr);
        return h.get();
    }

    bool setup(Executor::DialogPtr dp, const FileTree &tree,
               Executor::ConstStringPtr prompt = nullptr, Executor::ConstStringPtr name = nullptr)
    {
        using namespace Executor;
        for (int n : {1, 2, 5, 6})
            if (!control(dp, n)) return false;
        if (mode == save)
        {
            if (!field(dp, 3) || !field(dp, 7)) return false;
            C_SetDialogItemText(field(dp, 3), prompt);
            C_SetDialogItemText(field(dp, 7), name);
            leaf.assign(reinterpret_cast<const char *>(name + 1), name[0]);
            C_SelectDialogItemText(dp, 7, 0, 32767);
        }
        else
        {
            for (int n : {3, 11, 12})
                if (!control(dp, n)) return false;
            for (int n : {2, 11, 12}) C_HideControl(control(dp, n));
            if (mode == multiple)
            {
                for (int n : {15, 16, 18})
                    if (!control(dp, n)) return false;
                C_HideControl(control(dp, 1));
            }
        }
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

    static void rows(int top, int count, const std::vector<std::string> &names, int index, int right = 246)
    {
        using namespace Executor;
        Rect r{};
        C_SetRect(&r, 12, top, right, top + count * 16 + 2);
        C_EraseRect(&r);
        C_FrameRect(&r);
        int first = index / count * count;
        for (int i = 0; i < count && first + i < int(names.size()); ++i)
        {
            int y = top + 1 + i * 16;
            auto name = names[first + i];
            size_t limit = (right - 24) / 6;
            if (name.size() > limit) name = "..." + name.substr(name.size() - limit + 3);
            text(18, y + 12, name);
            if (first + i == index)
            {
                C_SetRect(&r, 13, y, right - 1, y + 16);
                C_InvertRect(&r);
            }
        }
    }

    bool canSave() const
    {
        // New File never silently replaces a file. Existing File provides
        // the guest's explicit truncate/append choice.
        return !leaf.empty() && leaf.size() <= 63 && leaf != "." && leaf != ".." &&
               leaf.find('/') == std::string::npos && leaf.find('\0') == std::string::npos &&
               directory.size() + leaf.size() <= 255 &&
               std::find(entries.begin(), entries.end(), leaf) == entries.end() &&
               std::find(entries.begin(), entries.end(), leaf + "/") == entries.end();
    }

    void draw(Executor::DialogPtr dp)
    {
        using namespace Executor;
        C_TextFont(4);
        C_TextSize(9);
        Rect r{};
        if (mode == save)
        {
            C_SetRect(&r, 10, 4, 296, 28);
            C_EraseRect(&r);
            text(12, 18, directory.size() > 44 ? "..." + directory.substr(directory.size() - 41) : directory);
            rows(29, 6, entries, cursor, 197);
            C_HiliteControl(control(dp, 5), directory == "/" ? 255 : 0);
            C_HiliteControl(control(dp, 1), canSave() ? 0 : 255);
            C_SetRect(&r, 199, 28, 303, 53);
            C_EraseRect(&r);
            if (!leaf.empty() && !canSave()) text(201, 42, "Use a new name");
            return;
        }
        C_SetRect(&r, 10, 4, 346, 36);
        C_EraseRect(&r);
        text(12, 17, directory.size() > 47 ? "..." + directory.substr(directory.size() - 44) : directory);
        text(12, 32, "Files    " + std::to_string(entries.empty() ? 0 : cursor + 1) + " of " + std::to_string(entries.size()));
        rows(39, 9, entries, cursor);
        C_HiliteControl(control(dp, 5), directory == "/" ? 255 : 0);
        if (mode == existing)
        {
            bool ok = !entries.empty() && (entries[cursor].back() == '/' ||
                (entries[cursor].size() <= 63 && directory.size() + entries[cursor].size() <= 255));
            C_HiliteControl(control(dp, 1), ok ? 0 : 255);
            return;
        }
        text(12, 216, "Selected files");
        rows(231, 4, selected, removeAt);
        label(dp, 18, !entries.empty() && entries[cursor].back() == '/' ? "Open" : "Add");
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
            if (ch == 13 || ch == 3) action = mode == multiple ? 18 : 1;
            else if (mode == save && ch != 30 && ch != 31)
            {
                GUEST<DialogPtr> dialog{};
                GUEST<INTEGER> hit{};
                C_DialogSelect(&e, &dialog, &hit);
                Str255 s{};
                C_GetDialogItemText(field(dp, 7), s);
                leaf.assign(reinterpret_cast<char *>(s + 1), s[0]);
            }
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
                int top = mode == save ? 30 : 40, count = mode == save ? 6 : 9;
                if (p.h >= 13 && p.h < (mode == save ? 196 : 245) && p.v >= top && p.v < top + 16 * count)
                {
                    int row = cursor / count * count + (p.v - top) / 16;
                    if (row < int(entries.size()))
                    {
                        cursor = row;
                        if (mode == save && entries[row].back() == '/') action = 18;
                    }
                    prefix.clear();
                }
                else if (mode == multiple && p.h >= 13 && p.h < 245 && p.v >= 232 && p.v < 296)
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
        if (action == (mode == save ? 2 : 3)) return cancel;
        if (action == 1 && mode == save && canSave()) return accept;
        if (action == 1 && mode == existing && (*control(dp, 1))->contrlHilite != 255) action = 18;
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
        if (action == 18 && !entries.empty() && (mode != multiple || (*control(dp, 18))->contrlHilite != 255))
        {
            auto path = directory + entries[cursor];
            if (path.back() == '/') { directory = path; list(tree); }
            else if (mode == existing && entries[cursor].size() <= 63)
            {
                leaf = entries[cursor];
                return accept;
            }
            else if (mode == multiple && tree.hasFile(path))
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
