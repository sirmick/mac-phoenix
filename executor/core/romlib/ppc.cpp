/* Copyright 2026 MacPhoenix contributors. MIT license (LICENSE-CONTRIBUTIONS). */

/* MacPhoenix: the PPC Toolbox (Inside Macintosh: Interapplication
   Communication, chapter 11), local only. Programs open ports (9.0.4's
   Finder opens one at startup and leaves a PPCInform pending on it, for
   remote Apple events); no other Mac reaches this one, so no session ever
   starts: an asynchronous PPCInform stays pending until its port closes,
   and the session calls have no session to act on. Answers measured on
   the G3's 9.0.4 (tests/guest/difftest/ppc.c). */

#include <base/common.h>
#include <PPC.h>
#include <MemoryMgr.h>
#include <base/traps.h>
#include <base/functions.impl.h>
#include <rsys/ppc.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace Executor;

namespace
{
struct Port
{
    PPCPortRec name;
    uint32_t open_pb;                /* the PPCOpen block: whose port it is */
    std::vector<uint32_t> informs;   /* pending PPCInform blocks */
};
std::map<int16_t, Port> ports;
int16_t next_ref = 1;

OSErr finish(PPCParamBlockPtr pb, OSErr err, bool async)
{
    pb->openParam.ioResult = err;
    if(async && pb->openParam.ioCompletion)
    {
        /* as MacTCP's: the block in A0 and on the stack */
        uint32_t saved_a7 = EM_A7;
        EM_A7 -= 4;
        WRITEUL(EM_A7, US_TO_SYN68K(pb));
        EM_A0 = US_TO_SYN68K(pb);
        EM_D0 = (uint16_t)err;
        execute68K(US_TO_SYN68K((ProcPtr)pb->openParam.ioCompletion));
        EM_A7 = saved_a7;
    }
    return err;
}

/* a port's name and type as compared: the script, the name, the kind and
   the type's bytes */
std::string key_of(const PPCPortRec &r)
{
    std::string k((const char *)r.name + 1, r.name[0]);
    k += '\0';
    if(r.portKindsSelector == ppcByCreatorAndType)
        k += std::string((const char *)&r.u.port, 8);
    else
        k += std::string((const char *)r.u.portTypeStr + 1, r.u.portTypeStr[0]);
    return k;
}

/* IPCListPorts' match: '=' for the name or the type matches any */
bool matches(const PPCPortRec &want, const PPCPortRec &have)
{
    bool any_name = want.name[0] == 1 && want.name[1] == '=';
    if(!any_name && std::string((const char *)want.name + 1, want.name[0])
                        != std::string((const char *)have.name + 1, have.name[0]))
        return false;
    if(want.portKindsSelector == ppcByString)
    {
        if(want.u.portTypeStr[0] == 1 && want.u.portTypeStr[1] == '=')
            return true;
        return have.portKindsSelector == ppcByString
               && !memcmp(want.u.portTypeStr, have.u.portTypeStr, want.u.portTypeStr[0] + 1);
    }
    return have.portKindsSelector == ppcByCreatorAndType
           && !memcmp(&want.u.port, &have.u.port, 8);
}

bool local_location(LocationNamePtr loc)
{
    return !loc || loc->locationKindSelector == ppcNoLocation;
}
}

// Local PPC has no network login. On a 7.6.1 Quadra, selector 13
// returns -923 and leaves both the name and user reference untouched.
OSErr Executor::PPCGetDefaultUser(Ptr)
{
    return notLoggedInErr;
}

OSErr Executor::PPCInit()
{
    return noErr;
}

OSErr Executor::PPCOpen(PPCOpenPBPtr pb, Boolean async)
{
    PPCParamBlockPtr p = (PPCParamBlockPtr)pb;
    if(!pb->portName)
        return finish(p, badPortNameErr, async);
    if(pb->serviceType != ppcServiceRealTime)
        return finish(p, badServiceMethodErr, async);
    std::string k = key_of(*pb->portName);
    for(auto &e : ports)
        if(key_of(e.second.name) == k)
            return finish(p, portNameExistsErr, async);
    int16_t ref = next_ref++;
    Port &port = ports[ref];
    port.name = *pb->portName;
    port.open_pb = US_TO_SYN68K(pb);
    pb->portRefNum = ref;
    pb->nbpRegistered = false;
    return finish(p, noErr, async);
}

OSErr Executor::PPCInform(PPCInformPBPtr pb, Boolean async)
{
    PPCParamBlockPtr p = (PPCParamBlockPtr)pb;
    auto it = ports.find(pb->portRefNum);
    if(it == ports.end())
        return finish(p, noPortErr, async);
    if(!async)
    {
        /* nobody will ever start a session: a synchronous inform would
           wait forever */
        traps::log_unimplemented("PPCInformSync (no session ever comes): answered noInformErr");
        return finish(p, noInformErr, false);
    }
    pb->ioResult = 1;
    it->second.informs.push_back(US_TO_SYN68K(pb));
    return noErr;
}

OSErr Executor::PPCStart(PPCStartPBPtr pb, Boolean async)
{
    PPCParamBlockPtr p = (PPCParamBlockPtr)pb;
    if(ports.find(pb->portRefNum) == ports.end())
        return finish(p, noPortErr, async);
    if(!pb->portName)
        return finish(p, badPortNameErr, async);
    if(!local_location(pb->locationName))
        return finish(p, noResponseErr, async);
    std::string k = key_of(*pb->portName);
    for(auto &e : ports)
        if(key_of(e.second.name) == k)
        {
            /* a session between two of this Mac's own ports */
            traps::log_unimplemented("PPCStart to a local port: answered noInformErr");
            return finish(p, noInformErr, async);
        }
    return finish(p, destPortErr, async);
}

OSErr Executor::PPCAccept(PPCAcceptPBPtr pb, Boolean async)
{
    return finish((PPCParamBlockPtr)pb, noSessionErr, async);
}

OSErr Executor::PPCReject(PPCRejectPBPtr pb, Boolean async)
{
    return finish((PPCParamBlockPtr)pb, noSessionErr, async);
}

OSErr Executor::PPCWrite(PPCWritePBPtr pb, Boolean async)
{
    pb->actualLength = 0;
    return finish((PPCParamBlockPtr)pb, noSessionErr, async);
}

OSErr Executor::PPCRead(PPCReadPBPtr pb, Boolean async)
{
    pb->actualLength = 0;
    return finish((PPCParamBlockPtr)pb, noSessionErr, async);
}

OSErr Executor::PPCEnd(PPCEndPBPtr pb, Boolean async)
{
    return finish((PPCParamBlockPtr)pb, noSessionErr, async);
}

OSErr Executor::PPCClose(PPCClosePBPtr pb, Boolean async)
{
    auto it = ports.find(pb->portRefNum);
    if(it == ports.end())
        return finish((PPCParamBlockPtr)pb, noPortErr, async);
    std::vector<uint32_t> informs = std::move(it->second.informs);
    ports.erase(it);
    for(uint32_t a : informs)
        finish((PPCParamBlockPtr)SYN68K_TO_US(a), portClosedErr, true);
    return finish((PPCParamBlockPtr)pb, noErr, async);
}

OSErr Executor::IPCListPorts(IPCListPortsPBPtr pb, Boolean async)
{
    PPCParamBlockPtr p = (PPCParamBlockPtr)pb;
    pb->actualCount = 0;
    if(!pb->portName)
        return finish(p, badPortNameErr, async);
    if(!local_location(pb->locationName))
        return finish(p, noResponseErr, async);
    int index = 0, n = 0;
    for(auto &e : ports)
    {
        if(!matches(*pb->portName, e.second.name))
            continue;
        if(index++ < pb->startIndex)
            continue;
        if(n >= pb->requestCount)
            break;
        PortInfoRec &info = pb->bufferPtr[n++];
        info.filler1 = 0;
        info.authRequired = false;
        info.name = e.second.name;
    }
    pb->actualCount = n;
    return finish(p, noErr, async);
}

OSErr Executor::IPCKillListPorts(IPCListPortsPBPtr pb)
{
    (void)pb;
    return noErr;
}

/* A process's partition [lo, hi) went: the ports it opened close, and
   the informs it left pending (in its memory) are forgotten. */
void Executor::ROMlib_ppc_process_exit(uint32_t lo, uint32_t hi)
{
    for(auto it = ports.begin(); it != ports.end();)
    {
        auto &informs = it->second.informs;
        for(size_t i = 0; i < informs.size();)
            if(informs[i] >= lo && informs[i] < hi)
                informs.erase(informs.begin() + i);
            else
                i++;
        if(it->second.open_pb >= lo && it->second.open_pb < hi)
        {
            std::vector<uint32_t> rest = std::move(informs);
            it = ports.erase(it);
            for(uint32_t a : rest)
                finish((PPCParamBlockPtr)SYN68K_TO_US(a), portClosedErr, true);
        }
        else
            ++it;
    }
}
