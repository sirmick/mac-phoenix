/* A small 68k desk for the MacPhoenix demo. All drawing is guest QuickDraw. */
#include <Multiverse.h>
#include <string.h>

QDGlobals qd;
static WindowPtr win;
static Rect bounds = {0, 0, 316, 480};
static Rect paper = {52, 23, 252, 456};
static TEHandle note;
static short page, selected;
static char message[64];
static const unsigned char *noteFile = (const unsigned char *)"\pMacPhoenix:Documents:My Note";

enum
{
    HOME,
    NOTES,
    ABOUT
};
typedef struct
{
    const char *name, *hint, *path;
} Entry;
static const Entry items[] = {
    {"Note Pad", "Write a note", NULL},
    {"NIH Image", "File > Open Orbit.tif", "MacPhoenix:Applications:Image:NIH Image 1.62"},
    {"Files", "Browse the disk", "MacPhoenix:System Folder:Files"},
    {"GnuChessMac", "Play chess", "MacPhoenix:Games:Chess:GnuChessMac 4.0 \304:GnuChessMac 4.0"},
    {"MacGnuGo", "File > New", "MacPhoenix:Games:Go:GnuGo MacPack:MacGnuGo"},
    {"About", "Credits and tips", NULL}};
static void ink(short r, short g, short b)
{
    RGBColor c = {r * 257u, g * 257u, b * 257u};
    RGBForeColor(&c);
}
static void black(void) { ForeColor(blackColor); }
static void box(short x, short y, short w, short h)
{
    Rect r = {y, x, y + h, x + w};
    PaintRect(&r);
}
static void text(short x, short y, const char *s, short font, short size, int center)
{
    short n = strlen(s);
    TextFont(font);
    TextSize(size);
    if (center)
        x -= TextWidth((Ptr)s, 0, n) / 2;
    MoveTo(x, y);
    DrawText((Ptr)s, 0, n);
}
static const unsigned char color[6][3] = {{255, 225, 102}, {90, 185, 178},  {124, 192, 246},
                                          {225, 118, 68},  {142, 182, 111}, {169, 143, 212}};
static void icon(short n, short x, short y)
{
    /* Silhouettes drawn on a 16 by 16 grid. */
    static const unsigned short icons[6][16] = {{0x0000, 0x2aa8, 0x7ffc, 0x6aac, 0x4004, 0x4004, 0x5ff4,
                                                 0x4004, 0x5ff4, 0x4004, 0x5f04, 0x401c, 0x4018, 0x4010,
                                                 0x7fe0, 0},
                                                {0, 0, 0x7ffe, 0x4002, 0x4032, 0x4632, 0x4f02, 0x5f8a, 0x7fde,
                                                 0x7ffe, 0x7ffe, 0x4002, 0x4002, 0x7ffe, 0, 0},
                                                {0, 0, 0x3e00, 0x6300, 0x41fc, 0x4004, 0x7fff, 0x4003, 0x4003,
                                                 0x4003, 0x4003, 0x4003, 0x4003, 0x7fff, 0, 0},
                                                {0, 0x0440, 0x0fc0, 0x1fe0, 0x37f0, 0x7ff0, 0x7ff8, 0x71f8,
                                                 0x03f8, 0x07f8, 0x0ff8, 0x1ff8, 0, 0x3ffc, 0x7ffe, 0},
                                                {0, 0x1110, 0x1f10, 0x3f90, 0x7fc0, 0x7fc0, 0x7fce, 0x3f91,
                                                 0x1f21, 0x003f, 0x1121, 0x1111, 0x7fce, 0x1110, 0x1110, 0},
                                                {0, 0x07e0, 0x1818, 0x23c4, 0x43c2, 0x4002, 0x83c1, 0x81c1,
                                                 0x81c1, 0x81c1, 0x41c2, 0x43e2, 0x2004, 0x1818, 0x07e0, 0}};
    ink(color[n][0], color[n][1], color[n][2]);
    box(x - 2, y - 2, 36, 36);
    black();
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 16; col++)
            if (icons[n][row] & (0x8000 >> col))
                box(x + 2 * col, y + 2 * row, 2, 2);
}
static Rect tile(short n)
{
    short x = 14 + 153 * (n % 3), y = 69 + 102 * (n / 3);
    Rect r = {y, x, y + 92, x + 144};
    return r;
}
static void draw(void)
{
    SetPort(win);
    EraseRect(&bounds);
    black();
    if (page == HOME)
    {
        ink(26, 39, 76);
        box(0, 0, 480, 58);
        ink(255, 255, 255);
        text(18, 35, "MacPhoenix", 3, 24, 0);
        /* A six-color wing in the title strip. */
        for (int i = 0; i < 6; i++)
        {
            ink(color[i][0], color[i][1], color[i][2]);
            box(178 + 7 * i, 19 + (i < 3 ? i : 5 - i) * 3, 5, 19 - (i < 3 ? i : 5 - i) * 3);
        }
        ink(255, 255, 255);
        text(300, 32, "68K   /   DEMO DISK", 0, 12, 0);
        for (int i = 0; i < 6; i++)
        {
            Rect r = tile(i);
            short cx = r.left + 72;
            black();
            box(r.left + 2, r.bottom, 144, 2);
            box(r.right, r.top + 2, 2, 90);
            FrameRect(&r);
            if (i == selected)
            {
                InsetRect(&r, 2, 2);
                ink(202, 222, 255);
                PaintRect(&r);
                InsetRect(&r, -2, -2);
            }
            icon(i, cx - 16, r.top + 10);
            text(cx, r.top + 62, items[i].name, 0, 12, 1);
            text(cx, r.top + 79, items[i].hint, 3, 10, 1);
        }
        text(240, 295, *message ? message : "Click an icon to open it.  Quit the application to return here.",
             3, 12, 1);
    }
    else
    {
        text(20, 30, page == NOTES ? "My Note" : "About this disk", 3, 18, 0);
        if (page == NOTES)
        {
            Rect frame = paper;
            InsetRect(&frame, -6, -6);
            FrameRect(&frame);
            TextFont(3);
            TextSize(12);
            TEUpdate(&paper, note);
        }
        else
        {
            const char *lines[] = {"A 68K Macintosh desktop running on Executor's own System.",
                                   "Try the HiDPI switch to see QuickDraw text at twice the resolution.",
                                   "NIH Image 1.62 by Wayne Rasband, NIH. Public domain.",
                                   "Choose File > Open and select Orbit.tif.",
                                   "GnuChessMac 4.0 and MacGnuGo 0.5 are GNU GPL programs.",
                                   "See Games for licenses and instructions, Sources for code.",
                                   "In chess, choose Players > Human vs Mac to play the computer.",
                                   "Files opens Executor's original Browser. Use File > Quit to return.",
                                   "Choose File > New in MacGnuGo to set up a game."};
            for (int i = 0; i < 9; i++)
                text(20, 63 + 22 * i, lines[i], 3, 12, 0);
        }
        Rect back = {276, 356, 304, 462};
        FrameRoundRect(&back, 10, 10);
        text(409, 294, "Back", 0, 12, 1);
        if (page == NOTES)
        {
            Rect save = {276, 18, 304, 106};
            FrameRoundRect(&save, 10, 10);
            text(62, 294, "Save", 0, 12, 1);
            text(117, 294, *message ? message : "Saved on return to the desk", 3, 10, 0);
        }
    }
    black();
}
static int save(void)
{
    short ref;
    long n = (*note)->teLength;
    OSErr err = HOpen(0, 0, noteFile, fsRdWrPerm, &ref);
    if (!err)
    {
        HLock((Handle)(*note)->hText);
        err = FSWrite(ref, &n, *(*note)->hText);
        HUnlock((Handle)(*note)->hText);
        if (!err)
            err = SetEOF(ref, n);
        if (FSClose(ref))
            err = -1;
    }
    strcpy(message, err ? "Could not save My Note" : "Saved in Documents");
    draw();
    return !err;
}
static void openItem(short i)
{
    *message = 0;
    if (page == NOTES)
    {
        if (!save())
            return;
        TEDeactivate(note);
        TEDispose(note);
    }
    if (page != HOME)
        page = HOME;
    else if (i == 0)
    {
        short ref;
        long size = 0;
        static char data[8192];
        OSErr err = HOpen(0, 0, noteFile, fsRdPerm, &ref);
        if (!err)
        {
            err = GetEOF(ref, &size);
            if (!err && size > sizeof(data))
                err = -1;
            if (!err && size)
                err = FSRead(ref, &size, data);
            FSClose(ref);
        }
        if (err)
        {
            strcpy(message, "Cannot read My Note (8K maximum).");
            draw();
            return;
        }
        TextFont(3);
        TextSize(12);
        note = TENew(&paper, &paper);
        if (!note)
        {
            SysBeep(1);
            return;
        }
        TEAutoView(true, note);
        TESetText(data, size, note);
        TESetSelect(size, size, note);
        TEActivate(note);
        page = NOTES;
    }
    else if (i == 5)
        page = ABOUT;
    else
    {
        Str255 name;
        FSSpec spec;
        LaunchParamBlockRec l = {0};
        name[0] = strlen(items[i].path);
        memcpy(name + 1, items[i].path, name[0]);
        l.launchBlockID = extendedBlock;
        l.launchEPBLength = extendedBlockLen;
        l.launchControlFlags = launchContinue | launchNoFileFlags;
        l.launchAppSpec = &spec;
        if (FSMakeFSSpec(0, 0, name, &spec) || LaunchApplication(&l))
        {
            strcpy(message, "Could not open the application.");
            SysBeep(1);
        }
        else
            return;
    }
    draw();
}
int main(void)
{
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();
    MenuHandle menu = NewMenu(128, "\pDesk");
    AppendMenu(menu, "\pNote Pad;NIH Image;Files;GnuChessMac;MacGnuGo;About");
    InsertMenu(menu, 0);
    DrawMenuBar();
    Rect r = bounds;
    OffsetRect(&r, (qd.screenBits.bounds.right - 480) / 2, (qd.screenBits.bounds.bottom - 316) / 2 + 12);
    win = NewCWindow(NULL, &r, "\pMacPhoenix", true, noGrowDocProc, (WindowPtr)-1, false, 0);
    if (!win)
        return 1;
    SetPort(win);
    for (;;)
    {
        EventRecord e;
        WindowPtr w;
        if (page == NOTES)
            TEIdle(note);
        if (!WaitNextEvent(everyEvent, &e, 10, NULL))
            continue;
        if (e.what == updateEvt)
        {
            BeginUpdate(win);
            draw();
            EndUpdate(win);
        }
        else if (e.what == mouseDown)
        {
            short part = FindWindow(e.where, &w);
            if (part == inMenuBar)
            {
                short choice = MenuSelect(e.where);
                HiliteMenu(0);
                if (choice)
                {
                    if (page != HOME)
                        openItem(0);
                    if (page == HOME)
                        openItem(choice - 1);
                }
            }
            else if (part == inDrag && w == win)
                DragWindow(win, e.where, &qd.screenBits.bounds);
            else if (part == inContent && w == win)
            {
                Point pos = e.where;
                SetPort(win);
                GlobalToLocal(&pos);
                if (page == HOME)
                {
                    for (short i = 0; i < 6; i++)
                    {
                        Rect t = tile(i);
                        if (PtInRect(pos, &t))
                        {
                            selected = i;
                            while (StillDown())
                            {
                            }
                            GetMouse(&pos);
                            if (PtInRect(pos, &t))
                                openItem(i);
                            break;
                        }
                    }
                }
                else if (pos.v >= 276 && pos.v <= 304 && pos.h >= 356)
                    openItem(0);
                else if (page == NOTES)
                {
                    if (PtInRect(pos, &paper))
                        TEClick(pos, false, note);
                    else if (pos.v >= 276 && pos.h <= 106)
                        save();
                }
            }
        }
        else if (e.what == keyDown || e.what == autoKey)
        {
            char c = e.message & 255;
            if (page == HOME)
            {
                if (c == 13)
                    openItem(selected);
                else if (c >= 28 && c <= 31)
                {
                    selected = (selected + (c == 28 ? 5 : c == 29 ? 1 : 3)) % 6;
                    draw();
                }
            }
            else if (c == 27)
                openItem(0);
            else if (page == NOTES && (e.modifiers & cmdKey))
            {
                if (c == 's')
                    save();
                if (c == 'a')
                    TESetSelect(0, 32767, note);
            }
            else if (page == NOTES && ((*note)->teLength < 8192 || c < 32))
            {
                *message = 0;
                TEKey(c, note);
            }
        }
    }
}
