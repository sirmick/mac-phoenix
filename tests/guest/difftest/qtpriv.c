/* qtpriv: three private _QuickTime ($AAAA) selectors that 9.0.4's QuickTime
   4 applications call and no header names, differential (tools/difftest/run.py
   qtpriv --target executor-9.0.4). Their shapes are from their 68k call
   sites: $2E2 (PictureViewer and QuickTime Player, right after
   CheckQuickTimeRegistration; the QuickTime Web Helper) takes nothing and
   answers a Boolean; $18 (QuickTime Settings) takes a resource file's refNum
   and an FSSpec it fills, which the panel then opens with FSpOpenResFile;
   $D1 (the panel, next) fills a word. Called here through Mixed Mode on the
   trap, as PowerPC glue does: unknown selectors stopped Executor's session. */
#include "probe.h"
#include <Files.h>
#include <Gestalt.h>
#include <MixedMode.h>
#include <Resources.h>
#include <Components.h>

/* kD0DispatchedPascalStackBased, a 2-byte selector in D0 */
#define D0SEL ((ProcInfoType)8 | (2 << 6))
#define RESULT(n) ((ProcInfoType)(n) << 4)
#define ARG(i, n) ((ProcInfoType)(n) << (8 + 2 * (i)))

static UniversalProcPtr qt;

static void spec_out(const char *key, OSErr err, const FSSpec *s, short rn)
{
    char k[64];
    FCBPBRec pb;
    Str63 name;
    sprintf(k, "%s.err", key);
    out(k, "%d", err);
    if(err)
        return;
    sprintf(k, "%s.name", key);
    out_str(k, s->name);
    /* where the FCB says the file is (vRefNum and parID differ between
       machines; whether they agree doesn't) */
    memset(&pb, 0, sizeof pb);
    pb.ioNamePtr = name;
    pb.ioRefNum = rn;
    if(PBGetFCBInfoSync(&pb) == noErr)
    {
        sprintf(k, "%s.same_as_fcb", key);
        out(k, "%d", s->vRefNum == pb.ioFCBVRefNum && s->parID == pb.ioFCBParID);
    }
}

static void sel18(const char *key, short rn)
{
    FSSpec s;
    OSErr err;
    memset(&s, SENTINEL, sizeof s);
    err = (OSErr)CallUniversalProc(qt, D0SEL | RESULT(2) | ARG(0, 2) | ARG(1, 3), 0x18, rn, &s);
    spec_out(key, err, &s, rn);
}

static void selD1(const char *key)
{
    short w;
    OSErr err;
    char k[64];
    memset(&w, SENTINEL, sizeof w);
    err = (OSErr)CallUniversalProc(qt, D0SEL | RESULT(2) | ARG(0, 3), 0xD1, &w);
    sprintf(k, "%s.err", key);
    out(k, "%d", err);
    sprintf(k, "%s.value", key);
    out(k, "%d", w);
    /* what it might count: the components registered, the list's seed */
    {
        ComponentDescription any;
        memset(&any, 0, sizeof any);
        sprintf(k, "%s.is_count", key);
        out(k, "%d", w == (short)CountComponents(&any));
        sprintf(k, "%s.is_seed", key);
        out(k, "%d", w == (short)GetComponentListModSeed());
    }
    /* or a file: the current resource file, an open file's refNum */
    {
        FCBPBRec pb;
        Str63 name;
        sprintf(k, "%s.is_curresfile", key);
        out(k, "%d", w == CurResFile());
        memset(&pb, 0, sizeof pb);
        name[0] = 0;
        pb.ioNamePtr = name;
        pb.ioRefNum = w;
        sprintf(k, "%s.fcb", key);
        if(PBGetFCBInfoSync(&pb) == noErr)
            out_str(k, name);
        else
            out(k, "none");
    }
}

static void sel2E2(const char *key)
{
    out(key, "%d", (int)(unsigned char)CallUniversalProc(qt, D0SEL | RESULT(1), 0x2E2));
}

static void all(const char *when)
{
    char k[64];
    sprintf(k, "%s.2e2", when);
    sel2E2(k);
    sprintf(k, "%s.18.app", when);
    sel18(k, CurResFile());
    sprintf(k, "%s.18.system", when);
    sel18(k, 0);
    sprintf(k, "%s.18.bad", when);
    sel18(k, -333);
    sprintf(k, "%s.d1", when);
    selD1(k);
}

int main(void)
{
    long v = 0;

    probe_open("qtpriv");
    if(Gestalt('qtim', &v) != noErr)
    {
        out("qtim", "none");
        probe_close();
        return 0;
    }
    out("qtim.major", "%ld", (v >> 24) & 0xFF);
    qt = (UniversalProcPtr)GetToolTrapAddress(0xAAAA);
    if(SECTION("before"))
        all("before");
    if(SECTION("entered"))
    {
        /* EnterMovies, selector 1 */
        out("enter", "%d", (OSErr)CallUniversalProc(qt, D0SEL | RESULT(2), 0x1));
        all("entered");
    }
    probe_close();
    return 0;
}
