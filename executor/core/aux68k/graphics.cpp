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

bool Machine::graphicsTrap(uint16_t op, Runtime::NewPtr allocatePtr, Runtime::InitManager manager, bool trace)
{
    auto usp = core->reg(USP), sp = core->reg(A7);
    auto pc = mem.read32(sp + 2);
    switch (op)
    {
        case 0xa97d: // Trace the handoff before translating any dialog pointers.
        {
            if (!trace || !valid(usp, 34)) return false;
            auto items = mem.read32(usp), rect = mem.read32(usp + 22);
            if (!handles.count(items) || !valid(rect, 8)) return false;
            auto list = handles.at(items);
            if (!valid(list, 2)) return false;
            unsigned count = mem.read16(list) + 1u;
            uint32_t item = list + 2;
            for (unsigned i = 0; i < count; ++i)
            {
                if (!valid(item, 14)) return false;
                unsigned len = mem.read8(item + 13);
                if (!valid(item, 14 + len)) return false;
                item += 14 + ((len + 1) & ~1u);
            }
            fprintf(stderr, "  NewDialog items=%u bytes=%u bounds=%08x,%08x visible=%u\n",
                    count, item - list, mem.read32(rect), mem.read32(rect + 4), mem.read8(usp + 16));
            return false;
        }
        case 0xa9d2: // TENew
        {
            auto port = currentPort();
            if (!valid(usp, 12) || !port) return false;
            auto view = mem.read32(usp), dest = mem.read32(usp + 4);
            if (!valid(view, 8) || !valid(dest, 8)) return false;
            uint8_t data[Runtime::qdSize]{};
            for (unsigned i = 0; i < 4; ++i) data[i] = mem.read8(port + (i < 2 ? 68 : 72) + i);
            for (unsigned i = 0; i < 8; ++i)
            {
                data[4 + i] = mem.read8(dest + i);
                data[12 + i] = mem.read8(view + i);
            }
            if (!manager(op, data)) return false;
            auto te = copyHandle(allocatePtr, data, 104);
            auto text = te ? newHandle(1, allocatePtr) : 0;
            if (text)
            {
                mem.write32(handles.at(te) + 62, text);
                mem.write32(handles.at(te) + 82, port);
            }
            else if (te)
            {
                releaseHandle(te);
                te = 0;
            }
            mem.write32(usp + 8, te);
            core->set_reg(USP, usp + 8);
            if (trace) fprintf(stderr, "  TENew handle=%08x text=%08x port=%08x\n", te, text, port);
            break;
        }
        case 0xa86f: // OpenPort
        {
            auto a5 = mem.read32(0x904);
            if (!valid(usp, 4) || !valid(a5, 4)) return false;
            auto port = mem.read32(usp), slot = mem.read32(a5);
            uint8_t data[Runtime::qdSize]{};
            if (!valid(slot, 4) || !valid(port, Runtime::portSize) || !manager(op, data)) return false;
            auto regions = data + Runtime::portSize;
            auto vis = copyHandle(allocatePtr, regions, 10);
            auto clip = vis ? copyHandle(allocatePtr, regions + 10, 10) : 0;
            if (!clip)
            {
                if (vis) releaseHandle(vis);
                mem.write16(0x220, -108);
                core->set_reg(USP, usp + 4);
                break;
            }
            for (unsigned i = 0; i < Runtime::portSize; ++i) mem.write8(port + i, data[i]);
            mem.write32(port + 24, vis);
            mem.write32(port + 28, clip);
            mem.write32(slot, port);
            mem.write16(0x220, 0);
            if (trace) fprintf(stderr, "  OpenPort port=%08x vis=%08x clip=%08x bounds=%08x clipTL=%08x\n",
                               port, vis, clip, mem.read32(handles.at(vis) + 6), mem.read32(handles.at(clip) + 2));
            core->set_reg(USP, usp + 4);
            break;
        }
        case 0xa9b9: // GetCursor
        {
            if (!valid(usp, 6)) return false;
            uint8_t data[Runtime::qdSize]{mem.read8(usp), mem.read8(usp + 1)};
            auto cursor = manager(op, data) ? copyHandle(allocatePtr, data, 68) : 0;
            mem.write32(usp + 2, cursor);
            core->set_reg(USP, usp + 2);
            break;
        }
        case 0xa851: // SetCursor, keep the cursor in the private low page
        {
            if (!valid(usp, 4)) return false;
            auto cursor = mem.read32(usp);
            if (!valid(cursor, 68)) return false;
            for (unsigned i = 0; i < 68; ++i) mem.write8(0x844 + i, mem.read8(cursor + i));
            core->set_reg(USP, usp + 4);
            break;
        }
        default: return layoutTrap(op, manager, trace);
    }
    mem.write32(sp + 2, pc + 2);
    trap = -1;
    return true;
}

bool Machine::layoutTrap(uint16_t op, Runtime::InitManager manager, bool trace)
{
    auto usp = core->reg(USP), sp = core->reg(A7);
    auto pc = mem.read32(sp + 2);
    auto port = currentPort();
    if (!port) return false;
    unsigned pop;
    if (op == 0xa887 || op == 0xa88a) // TextFont / TextSize
    {
        if (!valid(usp, 2)) return false;
        mem.write16(port + (op == 0xa887 ? 68 : 74), mem.read16(usp));
        pop = 2;
    }
    else if (op == 0xa88b) // GetFontInfo
    {
        if (!valid(usp, 4) || !valid(mem.read32(usp), 8)) return false;
        auto info = mem.read32(usp);
        uint8_t data[Runtime::qdSize]{};
        for (unsigned i = 0; i < 4; ++i) data[i] = mem.read8(port + (i < 2 ? 68 : 72) + i);
        if (!manager(op, data)) return false;
        for (unsigned i = 0; i < 8; ++i) mem.write8(info + i, data[i]);
        pop = 4;
    }
    else if (op == 0xa88c || op == 0xa886) // StringWidth / TextWidth
    {
        pop = op == 0xa88c ? 4 : 8;
        if (!valid(usp, pop + 2)) return false;
        auto str = mem.read32(usp + pop - 4);
        unsigned length;
        if (op == 0xa88c)
        {
            if (!valid(str, 1)) return false;
            length = mem.read8(str++);
        }
        else
        {
            auto offset = mem.read16(usp + 2);
            if (offset > UINT32_MAX - str) return false;
            str += offset;
            length = mem.read16(usp);
        }
        uint8_t data[Runtime::qdSize]{};
        if (length > sizeof data - 5 || !valid(str, length)) return false;
        for (unsigned i = 0; i < 4; ++i) data[i] = mem.read8(port + (i < 2 ? 68 : 72) + i);
        data[4] = length;
        for (unsigned i = 0; i < length; ++i) data[i + 5] = mem.read8(str + i);
        if (!manager(0xa88c, data)) return false;
        mem.write16(usp + pop, (data[0] << 8) | data[1]);
        if (trace) fprintf(stderr, "  %s bytes=%u width=%u\n", op == 0xa88c ? "StringWidth" : "TextWidth",
                           length, mem.read16(usp + pop));
    }
    else if (op == 0xa8a7 || op == 0xa8a8 || op == 0xa8a9)
    {
        pop = op == 0xa8a7 ? 12 : 8;
        if (!valid(usp, pop)) return false;
        auto r = mem.read32(usp + pop - 4);
        if (!valid(r, 8)) return false;
        auto topLeft = mem.read32(usp + 4), bottomRight = mem.read32(usp);
        if (op == 0xa8a7) // SetRect
        {
            mem.write32(r, topLeft);
            mem.write32(r + 4, bottomRight);
        }
        else // OffsetRect / InsetRect
        {
            for (unsigned i = 0; i < 8; i += 2)
            {
                auto delta = mem.read16(usp + (i & 2));
                mem.write16(r + i, mem.read16(r + i) + (op == 0xa8a9 && i >= 4 ? -delta : delta));
            }
        }
    }
    else return false;
    core->set_reg(USP, usp + pop);
    mem.write32(sp + 2, pc + 2);
    trap = -1;
    return true;
}
} // namespace aux68k
