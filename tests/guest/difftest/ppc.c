/* ppc: the PPC Toolbox (Inside Macintosh: Interapplication Communication,
   chapter 11), differential (tools/difftest/run.py ppc --target
   executor-9.0.4): opening ports, an asynchronous PPCInform left pending,
   listing ports, starting a session to a port that isn't there and to one
   that is, the session calls with no session, closing. Every 9.0.4
   session's Finder opens a port at startup and informs on it. */
#include "probe.h"
#include <PPCToolbox.h>

static void port_rec(PPCPortRec *r, const char *name, OSType creator, OSType type)
{
    memset(r, 0, sizeof *r);
    r->nameScript = 0;
    r->name[0] = strlen(name);
    memcpy(r->name + 1, name, r->name[0]);
    r->portKindsSelector = ppcByCreatorAndType;
    r->u.port.creator = creator;
    r->u.port.type = type;
}

static OSErr open_port(const char *key, PPCPortRec *name, PPCServiceType service,
                       Boolean visible, PPCPortRefNum *ref)
{
    PPCOpenPBRec pb;
    OSErr err;
    char k[64];
    memset(&pb, 0, sizeof pb);
    pb.serviceType = service;
    pb.portName = name;
    pb.networkVisible = visible;
    pb.nbpRegistered = 0x5A;
    pb.portRefNum = -1;
    err = PPCOpenSync(&pb);
    sprintf(k, "%s.err", key);
    out(k, "%d", err);
    sprintf(k, "%s.ioresult", key);
    out(k, "%d", pb.ioResult);
    if(!err)
    {
        sprintf(k, "%s.ref_positive", key);
        out(k, "%d", pb.portRefNum > 0);
        sprintf(k, "%s.nbpregistered", key);
        out(k, "%d", pb.nbpRegistered);
    }
    *ref = pb.portRefNum;
    return err;
}

static void session_call(const char *key, OSErr err, OSErr ioresult)
{
    char k[64];
    sprintf(k, "%s.err", key);
    out(k, "%d", err);
    sprintf(k, "%s.ioresult", key);
    out(k, "%d", ioresult);
}

int main(void)
{
    PPCPortRec name, other, none;
    PPCPortRefNum ref = 0, ref2 = 0, junk;
    PPCInformPBRec inform;
    PortInfoRec info[4];
    char buf[16];

    probe_open("ppc");
    port_rec(&name, "DiffTest PPC", 'DfPp', 'test');
    port_rec(&other, "DiffTest PPC 2", 'DfPp', 'tst2');
    port_rec(&none, "No Such Port", 'DfPp', 'none');

    if(SECTION("ports"))
    {
        out("init", "%d", PPCInit());
        open_port("open", &name, ppcServiceRealTime, false, &ref);
        open_port("open.again", &name, ppcServiceRealTime, false, &junk);
        open_port("open.service0", &other, 0, false, &junk);
        open_port("open.visible", &other, ppcServiceRealTime, true, &ref2);

        /* an inform left pending */
        memset(&inform, 0, sizeof inform);
        inform.portRefNum = ref;
        inform.autoAccept = false;
        session_call("inform", PPCInformAsync(&inform), inform.ioResult);

        {
            IPCListPortsPBRec pb;
            OSErr err;
            memset(&pb, 0, sizeof pb);
            memset(info, SENTINEL, sizeof info);
            pb.startIndex = 0;
            pb.requestCount = 4;
            pb.portName = &name;
            pb.locationName = NULL;
            pb.bufferPtr = info;
            err = IPCListPortsSync(&pb);
            out("list.err", "%d", err);
            out("list.count", "%d", pb.actualCount);
            if(!err && pb.actualCount)
            {
                out_str("list.0.name", info[0].name.name);
                out("list.0.auth", "%d", info[0].authRequired);
            }
            pb.portName = &none;
            pb.actualCount = 99;
            err = IPCListPortsSync(&pb);
            out("list.none.err", "%d", err);
            out("list.none.count", "%d", pb.actualCount);
        }

        {
            PPCStartPBRec pb;
            memset(&pb, 0, sizeof pb);
            pb.portRefNum = ref2;
            pb.serviceType = ppcServiceRealTime;
            pb.portName = &none;
            pb.locationName = NULL;
            session_call("start.nosuchport", PPCStartSync(&pb), pb.ioResult);
            pb.portRefNum = 777;
            pb.portName = &name;
            session_call("start.badref", PPCStartSync(&pb), pb.ioResult);
        }

        {
            PPCEndPBRec end;
            PPCAcceptPBRec acc;
            PPCReadPBRec rd;
            PPCWritePBRec wr;
            memset(&end, 0, sizeof end);
            end.sessRefNum = 12345;
            session_call("end.bad", PPCEndSync(&end), end.ioResult);
            memset(&acc, 0, sizeof acc);
            acc.sessRefNum = 12345;
            session_call("accept.bad", PPCAcceptSync(&acc), acc.ioResult);
            memset(&rd, 0, sizeof rd);
            rd.sessRefNum = 12345;
            rd.bufferLength = sizeof buf;
            rd.bufferPtr = buf;
            rd.actualLength = 99;
            session_call("read.bad", PPCReadSync(&rd), rd.ioResult);
            out("read.bad.actual", "%ld", (long)rd.actualLength);
            memset(&wr, 0, sizeof wr);
            wr.sessRefNum = 12345;
            wr.bufferLength = 4;
            wr.bufferPtr = buf;
            wr.actualLength = 99;
            session_call("write.bad", PPCWriteSync(&wr), wr.ioResult);
            out("write.bad.actual", "%ld", (long)wr.actualLength);
        }

        {
            PPCClosePBRec pb;
            memset(&pb, 0, sizeof pb);
            pb.portRefNum = ref;
            session_call("close", PPCCloseSync(&pb), pb.ioResult);
            out("inform.after_close", "%d", inform.ioResult);
            session_call("close.again", PPCCloseSync(&pb), pb.ioResult);
            memset(&inform, 0, sizeof inform);
            inform.portRefNum = ref;
            session_call("inform.closed", PPCInformAsync(&inform), inform.ioResult);
            pb.portRefNum = ref2;
            if(ref2 > 0)
                session_call("close.2", PPCCloseSync(&pb), pb.ioResult);
        }
    }
    probe_close();
    return 0;
}
