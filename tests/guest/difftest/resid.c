/* resid: ResolveIDConflicts (PrivateInterfaceLib; ResourceDispatch -3,
   Boolean (short refNum) by its glue in the G3 ROM), differential
   (tools/difftest/run.py resid --target executor-9.0.4). Every 9.0.4
   session's Finder calls it at startup. What it answers, and what it does
   to ResError, for the probe's own file, the System file, a fresh empty
   resource file, and refNums no file has. */
#include "probe.h"
#include <Files.h>
#include <Resources.h>

typedef pascal Boolean (*Resolve)(short);

static void ask(Resolve f, const char *key, short rn)
{
    char k[64];
    Boolean b;
    short before = CurResFile();
    b = f(rn);
    sprintf(k, "%s.result", key);
    out(k, "%d", (int)(unsigned char)b);
    sprintf(k, "%s.reserror", key);
    out(k, "%d", ResError());
    sprintf(k, "%s.curresfile_kept", key);
    out(k, "%d", CurResFile() == before);
}

int main(void)
{
    Resolve f;
    FSSpec spec;
    short rn;

    probe_open("resid");
    f = (Resolve)probe_bind("PrivateInterfaceLib", "ResolveIDConflicts");
    if(f && SECTION("ask"))
    {
        ask(f, "app", CurResFile());
        ask(f, "system", 0);
        ask(f, "minus1", -1);
        ask(f, "bad", -333);
        FSMakeFSSpec(0, 0, "\presid-empty", &spec);
        FSpDelete(&spec);
        FSpCreateResFile(&spec, 'DfRi', 'rsrc', 0);
        rn = FSpOpenResFile(&spec, fsRdWrPerm);
        if(rn != -1)
        {
            ask(f, "empty", rn);
            CloseResFile(rn);
        }
        FSpDelete(&spec);
    }
    probe_close();
    return 0;
}
