#include "machine.h"
#include <cstdio>

namespace aux68k
{
using namespace cpu::m68k;

uint32_t Machine::currentPort() const
{
    auto a5 = mem.read32(0x904);
    if (!valid(a5, 4) || !valid(mem.read32(a5), 4)) return 0;
    auto port = mem.read32(mem.read32(a5));
    return valid(port, Runtime::portSize) ? port : 0;
}

bool Machine::openGuestPort(Runtime::NewPtr allocatePtr, Runtime::InitManager manager, bool trace)
{
    auto usp = core->reg(USP);
    auto a5 = mem.read32(0x904);
    if (!valid(usp, 4) || !valid(a5, 4)) return false;
    auto port = mem.read32(usp), slot = mem.read32(a5);
    uint8_t data[Runtime::qdSize]{};
    if (!valid(slot, 4) || !valid(port, Runtime::portSize) || !manager(0xa86f, data)) return false;
    auto regions = data + Runtime::portSize;
    auto vis = copyHandle(allocatePtr, regions, 10);
    auto clip = vis ? copyHandle(allocatePtr, regions + 10, 10) : 0;
    if (!clip)
    {
        if (vis) releaseHandle(vis);
        mem.write16(0x220, -108);
        return true;
    }
    for (unsigned i = 0; i < Runtime::portSize; ++i) mem.write8(port + i, data[i]);
    mem.write32(port + 24, vis);
    mem.write32(port + 28, clip);
    openPort = port;
    mem.write32(slot, port);
    mem.write16(0x220, 0);
    if (trace) fprintf(stderr, "  OpenPort port=%08x vis=%08x clip=%08x bounds=%08x clipTL=%08x\n",
                       port, vis, clip, mem.read32(handles.at(vis) + 6), mem.read32(handles.at(clip) + 2));
    return true;
}
} // namespace aux68k
