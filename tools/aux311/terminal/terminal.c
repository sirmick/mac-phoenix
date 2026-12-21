/* Terminal for Executor. The guest handles the window and line editing.
   The prompt, parsing, pipes and commands belong to A/UX /bin/sh. */
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Devices.h>
#include <Menus.h>
#include <Events.h>
#include <Controls.h>
#include <Dialogs.h>
#include <TextEdit.h>
#include <Resources.h>
#include <Gestalt.h>
#include <Scrap.h>
#include <AppleEvents.h>
#include <string.h>
#include <stdio.h>
#include "../../../executor/core/aux68k/terminal.h"

/* Classic ControlDefinitions.h constants (its Carbon includes break Retro68). */
enum {
    scrollBarProc = 16,
    kControlUpButtonPart = 20,
    kControlDownButtonPart = 21,
    kControlPageUpPart = 22
};
enum { cols = 80, rows = 24, saved = 512, margin = 7, maxInput = 512, historySize = 16 };
static WindowPtr window;
static ControlHandle scroll;
static Rect content;
static short cw, ch, baseline;
static int dirty, quit, live, active = 1, caret = 1;
static long entry;
static char lines[saved][cols + 1], input[maxInput + 1], history[historySize][maxInput + 1];
static int row, col, length, cursor, back, previous, historyCount;

static long call(long op, void *p, long len, void *name) {
    register long d0 __asm__("d0") = op;
    register long d1 __asm__("d1") = len;
    register void *a0 __asm__("a0") = p;
    register void *a1 __asm__("a1") = name;
    __asm__ volatile("jsr (%4)" : "+d"(d0), "+d"(d1), "+a"(a0), "+a"(a1) : "a"(entry) : "cc", "memory");
    return d0;
}

static void newline(void) {
    if (++row == saved) {
        memmove(lines, lines + 1, (saved - 1) * sizeof(lines[0]));
        --row;
    }
    if (back) ++back;
    col = 0;
    lines[row][0] = 0;
}

static void emit(char c) {
    if (c == '\n')
        newline();
    else if (c == '\r')
        col = 0;
    else if (c == '\b') {
        if (col) --col;
    } else if (c == '\t') {
        int n = 8 - col % 8;
        while (n--)
            emit(' ');
    } else if ((unsigned char)c >= 32) {
        if (col == cols) newline();
        lines[row][col++] = c;
        lines[row][col] = 0;
    }
    dirty = 1;
}

static void print(const char *s) {
    while (*s)
        emit(*s++);
}

static int maximum(void) {
    int bottom = row + (col + length) / cols;
    return bottom >= rows ? bottom - rows + 1 : 0;
}

static void draw(void) {
    int max = maximum();
    if (back > max) back = max;
    int top = max - back;
    SetPort(window);
    EraseRect(&content);
    TextFont(kFontIDMonaco);
    TextSize(9);
    for (int i = top; i <= row && i < top + rows; ++i) {
        MoveTo(margin, baseline + (i - top) * ch);
        DrawText(lines[i], 0, strlen(lines[i]));
    }
    for (int i = 0; i < length;) {
        int x = (col + i) % cols, y = row - top + (col + i) / cols;
        int n = cols - x < length - i ? cols - x : length - i;
        if (y >= 0 && y < rows) {
            MoveTo(margin + x * cw, baseline + y * ch);
            DrawText(input, i, n);
        }
        i += n;
    }
    int y = row - top + (col + cursor) / cols;
    if (live && active && caret && y >= 0 && y < rows) {
        Rect rect;
        int x = margin + ((col + cursor) % cols) * cw;
        SetRect(&rect, x, margin + y * ch, x + cw, margin + (y + 1) * ch);
        InvertRect(&rect);
    }
    SetControlMaximum(scroll, max);
    SetControlValue(scroll, top);
    DrawControls(window);
    dirty = 0;
}

static void clear(void) {
    row = col = back = 0;
    lines[0][0] = 0;
    dirty = 1;
}

static void shell(void) {
    length = cursor = previous = back = 0;
    live = !call(termStart, 0, 0, 0);
    if (!live) print("Cannot start /bin/sh. Build Terminal with your A/UX tools.");
}

static void start(void) {
    int n = Count1Resources('UXbn'), commando = 0;
    live = length = cursor = previous = 0;
    clear();
    call(termOpen, 0, 0, 0);
    for (int i = 1; i <= n; i++) {
        Handle h = Get1IndResource('UXbn', i);
        if (!h) {
            print("Cannot read application resources.");
            return;
        }
        short id;
        ResType type;
        Str255 name;
        GetResInfo(h, &id, &type, name);
        if (name[0] == 13 && !memcmp(name + 1, "/mac/bin/cmdo", 13)) commando = 1;
        HLock(h);
        long result = call(termLoad, *h, GetHandleSize(h), name);
        HUnlock(h);
        ReleaseResource(h);
        if (result) {
            print("Cannot load UNIX tools.");
            return;
        }
    }
    print("Executor   A/UX 3.1.1   /bin/sh\n");
    if (commando) print("Try cmdo ls or cmdo grep. Type cat /commands for the list.\n");
    shell();
}

static void pollShell(void) {
    static char buf[2048];
    long n = call(termRead, buf, sizeof buf, 0);
    if (n < 0) {
        live = 0;
        print("\nTerminal disconnected.");
        return;
    }
    for (long i = 0; i < n; i++)
        emit(buf[i]);
    if (n == 0) {
        long status = call(termStatus, 0, 0, 0);
        if (status >= 0) {
            live = 0;
            sprintf(buf, "\nShell exited (%ld). Command-N restarts the shell.", status);
            print(buf);
        }
    }
}

static void key(int c) {
    if (!live) return;
    back = 0;
    caret = dirty = 1;
    if (c == 13 || c == 3) {
        input[length] = 0;
        if (length) {
            memmove(history + 1, history, (historySize - 1) * sizeof(history[0]));
            strcpy(history[0], input);
            if (historyCount < historySize) ++historyCount;
        }
        print(input);
        newline();
        input[length] = '\n';
        if (call(termInput, input, length + 1, 0)) print("Input unavailable.\n");
        length = cursor = previous = 0;
    } else if (c == 8 || c == 127) {
        if (cursor) {
            memmove(input + cursor - 1, input + cursor, length - cursor);
            --cursor;
            --length;
        }
    } else if (c == 28) {
        if (cursor) --cursor;
    } else if (c == 29) {
        if (cursor < length) ++cursor;
    } else if (c == 30 || c == 31) {
        if (c == 30 && previous < historyCount) ++previous;
        if (c == 31 && previous) --previous;
        strcpy(input, previous ? history[previous - 1] : "");
        cursor = length = strlen(input);
    } else if (c == 4 && !length)
        call(termInput, input, 0, 0);
    else if (c == 1)
        cursor = 0;
    else if (c == 5)
        cursor = length;
    else if (c == 21)
        length = cursor = 0;
    else if (c >= 32 && length < maxInput) {
        memmove(input + cursor + 1, input + cursor, length - cursor);
        input[cursor++] = c;
        ++length;
    }
}

static void menu(long choice) {
    int id = choice >> 16, item = choice & 0xffff;
    if (id == 128 && item) {
        Str255 name;
        GetMenuItemText(GetMenuHandle(128), item, name);
        OpenDeskAcc(name);
        SetPort(window);
    }
    if (id == 1 && item == 1 && entry) {
        print("\nRestarting /bin/sh\n");
        shell();
    }
    if (id == 1 && item == 2) quit = 1;
    if (id == 2 && item == 1) {
        static char text[rows * (cols + 1)];
        int pos = 0, top = maximum() - back;
        for (int i = top; i <= row && i < top + rows; i++) {
            int n = strlen(lines[i]);
            memcpy(text + pos, lines[i], n);
            pos += n;
            text[pos++] = '\r';
        }
        ZeroScrap();
        PutScrap(pos, 'TEXT', text);
    }
    if (id == 2 && item == 2) {
        Handle h = NewHandle(0);
        if (h) {
            long offset, n = GetScrap(h, 'TEXT', &offset);
            HLock(h);
            for (long i = 0; i < n && (*h)[i] != '\r' && (*h)[i] != '\n'; ++i)
                if ((unsigned char)(*h)[i] >= 32) key((unsigned char)(*h)[i]);
            HUnlock(h);
            DisposeHandle(h);
        }
    }
    if (id == 2 && item == 3) clear();
    HiliteMenu(0);
}

static pascal OSErr closeEvent(const AppleEvent *event, AppleEvent *reply, long ref) {
    quit = 1;
    return noErr;
}

static void mouse(EventRecord *e) {
    WindowPtr w;
    int part = FindWindow(e->where, &w);
    if (part == inMenuBar)
        menu(MenuSelect(e->where));
    else if (part == inSysWindow)
        SystemClick(e, w);
    else if (w == window && part == inDrag)
        DragWindow(w, e->where, &qd.screenBits.bounds);
    else if (w == window && part == inGoAway && TrackGoAway(w, e->where))
        quit = 1;
    else if (w == window && part == inContent) {
        if (FrontWindow() != w) {
            SelectWindow(w);
            return;
        }
        Point pt = e->where;
        SetPort(window);
        GlobalToLocal(&pt);
        ControlHandle control;
        short hit = FindControl(pt, w, &control);
        if (!hit || control != scroll || !TrackControl(scroll, pt, NULL)) return;
        switch (hit) {
            case kControlIndicatorPart: back = maximum() - GetControlValue(scroll); break;
            case kControlUpButtonPart: ++back; break;
            case kControlDownButtonPart: --back; break;
            case kControlPageUpPart: back += rows - 1; break;
            default: back -= rows - 1; break;
        }
        if (back < 0) back = 0;
        dirty = 1;
    }
}

int main(void) {
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();
    MenuHandle apple = NewMenu(128, "\p\024");
    AppendResMenu(apple, 'DRVR');
    InsertMenu(apple, 0);
    MenuHandle file = NewMenu(1, "\pFile");
    AppendMenu(file, "\pRestart Shell/N;Quit/Q");
    InsertMenu(file, 0);
    MenuHandle edit = NewMenu(2, "\pEdit");
    AppendMenu(edit, "\pCopy Screen/C;Paste/V;Clear Screen/K");
    InsertMenu(edit, 0);
    DrawMenuBar();
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication, NewAEEventHandlerUPP(closeEvent), 0, false);
    Rect r;
    SetRect(&r, 30, 60, 530, 370);
    window = NewWindow(NULL, &r, "\pA/UX Terminal", false, noGrowDocProc, (WindowPtr)-1, true, 0);
    if (!window) return 1;
    SetPort(window);
    TextFont(kFontIDMonaco);
    TextSize(9);
    FontInfo fi;
    GetFontInfo(&fi);
    cw = CharWidth('M');
    ch = fi.ascent + fi.descent + fi.leading;
    baseline = margin + fi.ascent;
    SetRect(&content, 0, 0, 2 * margin + cols * cw, 2 * margin + rows * ch);
    SizeWindow(window, content.right + 15, content.bottom, false);
    SetRect(&r, content.right, -1, content.right + 16, content.bottom + 1);
    scroll = NewControl(window, &r, "\p", true, 0, 0, 0, scrollBarProc, 0);
    if (!scroll) return 1;
    ShowWindow(window);
    if (Gestalt(terminalSelector, &entry) || !entry) {
        entry = 0;
        print("This Terminal needs Executor with A/UX support.");
    } else
        start();
    unsigned long blink = TickCount();
    while (!quit) {
        EventRecord e;
        if (WaitNextEvent(everyEvent, &e, active ? 2 : 8, NULL)) {
            switch (e.what) {
                case mouseDown: mouse(&e); break;
                case keyDown:
                case autoKey:
                    if (entry && (((e.modifiers & controlKey) && (e.message & keyCodeMask) == 0x0800) ||
                                  ((e.modifiers & cmdKey) && (e.message & charCodeMask) == '.'))) {
                        if (live) menu(0x10001);
                    } else if (e.modifiers & cmdKey)
                        menu(MenuKey(e.message & charCodeMask));
                    else
                        key(e.message & charCodeMask);
                    break;
                case activateEvt:
                    active = !!(e.modifiers & activeFlag);
                    dirty = 1;
                    break;
                case kHighLevelEvent: AEProcessAppleEvent(&e); break;
                case updateEvt:
                    if ((WindowPtr)e.message != window) break;
                    BeginUpdate(window);
                    draw();
                    EndUpdate(window);
                    break;
            }
        }
        if (live) pollShell();
        if (active && TickCount() - blink >= 30) {
            blink = TickCount();
            caret = !caret;
            dirty = 1;
        }
        if (dirty) draw();
    }
    if (entry) call(termClose, 0, 0, 0);
    DisposeWindow(window);
    return 0;
}
