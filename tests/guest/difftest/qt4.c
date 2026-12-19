/* qt4: the QuickTime 4 Movie Toolbox calls QuickTime Player 4 makes on
   9.0.4 that Executor lacked, differential (tools/difftest/run.py qt4
   --target executor-9.0.4): GetQuickTimePreference, GetMovieNaturalBoundsRect,
   QTMovieNeedsTimeTable, GetMaxLoadedTimeInMovie, SetMovieProgressProc,
   the ICM's AlignScreenRect and private selector $273, on tests/lib/qtmovie.py's
   movies (Host:, qt4.host.sh). Called through Mixed Mode on the traps, as
   PowerPC glue does (qtpriv.c's way), so both machines run the same
   68k-trap path. */
#include "probe.h"
#include <Files.h>
#include <Gestalt.h>
#include <MixedMode.h>

/* kD0DispatchedPascalStackBased; a 2-byte selector (_QuickTime), a
   4-byte one (_ImageCompression's, with its argument size above) */
#define D0SEL2 ((ProcInfoType)8 | (2 << 6))
#define D0SEL4 ((ProcInfoType)8 | (3 << 6))
#define RESULT(n) ((ProcInfoType)(n) << 4)
#define ARG(i, n) ((ProcInfoType)(n) << (8 + 2 * (i)))

static UniversalProcPtr qt, icm;

static long movie_call0(short sel, ProcInfoType info)
{
    return CallUniversalProc(qt, D0SEL2 | info, sel);
}


/* a container built by hand: the root, then 'abcd' 5 (leaf "hello"),
   'abcd' 7 (a parent of 'leaf' 1: 01 02 03 04), 'wxyz' 2 (an empty leaf) */
static void put32(unsigned char *p, unsigned long v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static unsigned char *atom(unsigned char *p, unsigned long size, OSType type, long id, short kids)
{
    memset(p, 0, 20);
    put32(p, size);
    put32(p + 4, type);
    put32(p + 8, id);
    p[14] = kids >> 8; p[15] = kids;
    return p + 20;
}

static Handle hand_container(void)
{
    Handle h = NewHandleClear(12 + 109);
    unsigned char *p;
    HLock(h);
    p = (unsigned char *)*h + 12;
    p = atom(p, 109, 'sean', 1, 3);
    p = atom(p, 25, 'abcd', 5, 0);
    memcpy(p, "hello", 5);
    p += 5;
    p = atom(p, 44, 'abcd', 7, 1);
    p = atom(p, 24, 'leaf', 1, 0);
    p[0] = 1; p[1] = 2; p[2] = 3; p[3] = 4;
    p += 4;
    atom(p, 20, 'wxyz', 2, 0);
    return h;
}

static void atoms(void)
{
    Handle c = hand_container();
    long a, b, id, size, copied;
    short idx;
    Ptr data;
    char buf[16];
    OSErr err;

#define COUNT(t) (short)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3) | ARG(2, 3), 0x20F, c, 0L, (OSType)(t))
#define NEXT(t) (OSType)CallUniversalProc(qt, D0SEL2 | RESULT(3) | ARG(0, 3) | ARG(1, 3) | ARG(2, 3), 0x20E, c, 0L, (OSType)(t))
#define BYINDEX(par, t, i, idp) CallUniversalProc(qt, D0SEL2 | RESULT(3) | ARG(0, 3) | ARG(1, 3) | ARG(2, 3) | ARG(3, 2) | ARG(4, 3), 0x210, c, (long)(par), (OSType)(t), (short)(i), idp)
#define BYID(par, t, i, ixp) CallUniversalProc(qt, D0SEL2 | RESULT(3) | ARG(0, 3) | ARG(1, 3) | ARG(2, 3) | ARG(3, 3) | ARG(4, 3), 0x21D, c, (long)(par), (OSType)(t), (long)(i), ixp)
#define DATAPTR(at, sp, dp) (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3) | ARG(2, 3) | ARG(3, 3), 0x216, c, (long)(at), sp, dp)
#define COPY(at, ok, sz, buf, cp) (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3) | ARG(2, 1) | ARG(3, 3) | ARG(4, 3) | ARG(5, 3), 0x213, c, (long)(at), (char)(ok), (long)(sz), buf, cp)
#define MERR() (OSErr)movie_call0(3, RESULT(2))

    out("atoms.count.all", "%d", COUNT(0));
    out("atoms.count.abcd", "%d", COUNT('abcd'));
    out("atoms.count.wxyz", "%d", COUNT('wxyz'));
    out("atoms.count.none", "%d", COUNT('none'));
    {
        OSType t = NEXT(0);
        out("atoms.next.0", "%08lx", (unsigned long)t);
        out("atoms.next.abcd", "%08lx", (unsigned long)NEXT('abcd'));
        out("atoms.next.wxyz", "%08lx", (unsigned long)NEXT('wxyz'));
    }
    id = -1;
    a = BYINDEX(0, 'abcd', 2, &id);
    out("atoms.byindex.2", "%ld id %ld err %d", a, id, MERR());
    id = -1;
    b = BYINDEX(0, 'abcd', 3, &id);
    out("atoms.byindex.3", "%ld id %ld err %d", b, id, MERR());
    idx = -1;
    b = BYID(0, 'abcd', 5, &idx);
    out("atoms.byid.5", "%ld index %d err %d", b, idx, MERR());
    idx = -1;
    out("atoms.byid.9", "%ld index %d err %d", BYID(0, 'abcd', 9, &idx), idx, MERR());
    idx = -1;
    out("atoms.byid.wxyz2", "%ld index %d err %d", BYID(0, 'wxyz', 2, &idx), idx, MERR());

    size = -1;
    data = NULL;
    err = DATAPTR(b, &size, &data);
    out("atoms.dataptr.5", "err %d size %ld", err, size);
    if(!err && data)
        out_hex("atoms.dataptr.5.data", data, size);
    size = -1;
    out("atoms.dataptr.7", "err %d size %ld", DATAPTR(a, &size, &data), size);
    size = -1;
    out("atoms.dataptr.bad", "err %d", DATAPTR(3, &size, &data));

    copied = -1;
    memset(buf, SENTINEL, sizeof buf);
    out("atoms.copy.exact", "err %d copied %ld", COPY(b, 0, 5, buf, &copied), copied);
    copied = -1;
    out("atoms.copy.lessok", "err %d copied %ld", COPY(b, 1, 10, buf, &copied), copied);
    copied = -1;
    out("atoms.copy.big.notok", "err %d copied %ld", COPY(b, 0, 10, buf, &copied), copied);
    copied = -1;
    out("atoms.copy.small", "err %d copied %ld", COPY(b, 1, 3, buf, &copied), copied);

    id = -1;
    a = BYINDEX(a, 'leaf', 1, &id);
    out("atoms.leaf", "%ld id %ld err %d", a, id, MERR());
    size = -1;
    if(a && !DATAPTR(a, &size, &data))
        out_hex("atoms.leaf.data", data, size);

    /* the pref container: empty */
    {
        Handle h = NULL;
        CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3), 0x2D4, 'regi', &h);
        if(h)
        {
            Handle saved = c;
            c = h;
            idx = -1;
            out("atoms.pref.byid", "%ld index %d err %d", BYID(0, 'ccl ', 1, &idx), idx, MERR());
            out("atoms.pref.count", "%d", COUNT(0));
            c = saved;
            out("atoms.pref.dispose", "%d", (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3), 0x20D, h));
        }
    }
    {
        Handle h = NULL;
        out("atoms.new", "%d", (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3), 0x20C, &h));
        if(h)
            out_hex("atoms.new.data", *h, GetHandleSize(h));
    }
    DisposeHandle(c);
}

static void prefs(const char *key, OSType type)
{
    Handle h = (Handle)0x55555555;
    OSErr err;
    char k[64];
    err = (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3), 0x2D4, type, &h);
    sprintf(k, "%s.err", key);
    out(k, "%d", err);
    sprintf(k, "%s.handle", key);
    if(err)
        out(k, "%s", h == (Handle)0x55555555 ? "untouched" : h ? "set" : "nil");
    else if(h)
    {
        out(k, "size %ld", GetHandleSize(h));
        sprintf(k, "%s.data", key);
        out_hex(k, *h, GetHandleSize(h) < 64 ? GetHandleSize(h) : 64);
        DisposeHandle(h);
    }
    else
        out(k, "nil");
}

static void movie(const char *key, const char *file)
{
    FSSpec spec;
    FInfo fi;
    short ref = 0, resId = 0;
    Movie m = NULL;
    OSErr err;
    char k[64], path[64];

    path[0] = sprintf(path + 1, "Host:%s", file);
    if(FSMakeFSSpec(0, 0, (StringPtr)path, &spec))
    {
        sprintf(k, "%s.found", key);
        out(k, "0");
        return;
    }
    if(!FSpGetFInfo(&spec, &fi) && fi.fdType != 'MooV')
    {
        fi.fdType = 'MooV';
        FSpSetFInfo(&spec, &fi);
    }
    /* OpenMovieFile $192 (FSSpec *, short *, SInt8); NewMovieFromFile $F0
       (Movie *, short, short *, StringPtr, short, Boolean *) */
    err = (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3) | ARG(2, 1),
                                   0x192, &spec, &ref, (char)fsRdPerm);
    sprintf(k, "%s.open", key);
    out(k, "%d", err);
    if(err)
        return;
    err = (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 2) | ARG(2, 3) | ARG(3, 3)
                                       | ARG(4, 2) | ARG(5, 3),
                                   0xF0, &m, ref, &resId, NULL, (short)1 /* newMovieActive */, NULL);
    sprintf(k, "%s.new", key);
    out(k, "%d", err);
    if(err || !m)
        return;

    if(SECTION(key))
    {
        Rect r;
        Boolean b;
        long t;

        /* GetMovieNaturalBoundsRect $22C (Movie, Rect *), no result */
        memset(&r, SENTINEL, sizeof r);
        CallUniversalProc(qt, D0SEL2 | ARG(0, 3) | ARG(1, 3), 0x22C, m, &r);
        sprintf(k, "%s.natural", key);
        out_rect(k, &r);
        sprintf(k, "%s.natural.moviesError", key);
        out(k, "%d", (OSErr)movie_call0(3, RESULT(2)));
        /* GetMovieBox $F9 (Movie, Rect *) to compare */
        CallUniversalProc(qt, D0SEL2 | ARG(0, 3) | ARG(1, 3), 0xF9, m, &r);
        sprintf(k, "%s.box", key);
        out_rect(k, &r);

        /* QTMovieNeedsTimeTable $2C3 (Movie, Boolean *): OSErr */
        b = 0x5A;
        sprintf(k, "%s.needstimetable.err", key);
        out(k, "%d", (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3), 0x2C3, m, &b));
        sprintf(k, "%s.needstimetable", key);
        out(k, "%d", b);

        /* GetMaxLoadedTimeInMovie $2C0 (Movie, TimeValue *): OSErr */
        t = 0x5A5A5A5A;
        sprintf(k, "%s.maxloaded.err", key);
        out(k, "%d", (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3) | ARG(1, 3), 0x2C0, m, &t));
        sprintf(k, "%s.maxloaded", key);
        out(k, "%ld", t);

        /* SetMovieProgressProc $19A (Movie, MovieProgressUPP, long): no
           result; -1 asks for QuickTime's own progress dialog */
        CallUniversalProc(qt, D0SEL2 | ARG(0, 3) | ARG(1, 3) | ARG(2, 3), 0x19A, m, (long)-1, 0L);
        sprintf(k, "%s.progress.default", key);
        out(k, "%d", (OSErr)movie_call0(3, RESULT(2)));
        CallUniversalProc(qt, D0SEL2 | ARG(0, 3) | ARG(1, 3) | ARG(2, 3), 0x19A, m, 0L, 0L);
        sprintf(k, "%s.progress.none", key);
        out(k, "%d", (OSErr)movie_call0(3, RESULT(2)));
    }
    /* DisposeMovie $23 (Movie); CloseMovieFile $D5 (short) */
    CallUniversalProc(qt, D0SEL2 | ARG(0, 3), 0x23, m);
    CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 2), 0xD5, ref);
}

int main(void)
{
    long v = 0;

    probe_open("qt4");
    if(Gestalt('qtim', &v) != noErr)
    {
        out("qtim", "none");
        probe_close();
        return 0;
    }
    out("qtim.major", "%ld", (v >> 24) & 0xFF);
    qt = (UniversalProcPtr)GetToolTrapAddress(0xAAAA);
    icm = (UniversalProcPtr)GetToolTrapAddress(0xAAA3);
    out("enter", "%d", (OSErr)movie_call0(1, RESULT(2)));

    if(SECTION("prefs"))
    {
        prefs("pref.regi", 'regi');
        prefs("pref.ccl", 'ccl ');
        prefs("pref.none", 'xyzw');
    }
    if(SECTION("atoms"))
        atoms();
    if(SECTION("private"))
    {
        /* $273 (a pointer it fills): OSErr (QuickTime 2.5's tune player's
           caller gives up when it fails) */
        long x = 0x5A5A5A5A;
        out("p273.err", "%d", (OSErr)CallUniversalProc(qt, D0SEL2 | RESULT(2) | ARG(0, 3), 0x273, &x));
        out("p273.value", "%ld", x);
    }
    if(SECTION("align"))
    {
        /* AlignScreenRect (Rect *, ICMAlignmentProcRecordPtr): $0008004C */
        Rect r;
        out("align.depth", "%d", (*(*GetMainDevice())->gdPMap)->pixelSize);
        SetRect(&r, 13, 17, 173, 137);
        CallUniversalProc(icm, D0SEL4 | ARG(0, 3) | ARG(1, 3), 0x0008004CL, &r, NULL);
        out_rect("align.13.17", &r);
        SetRect(&r, 0, 0, 160, 120);
        CallUniversalProc(icm, D0SEL4 | ARG(0, 3) | ARG(1, 3), 0x0008004CL, &r, NULL);
        out_rect("align.0.0", &r);
    }
    movie("raw32", "raw32.mov");
    movie("av", "av.mov");
    movie("tone16", "tone16.mov");
    probe_close();
    return 0;
}
