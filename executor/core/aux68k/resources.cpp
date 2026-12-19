#include "machine.h"
#include <algorithm>
#include <cstdio>
#include <string_view>

namespace aux68k
{
using namespace cpu::m68k;
namespace
{
using Bytes = std::string_view;

uint16_t word(Bytes s, size_t i)
{
    return (uint8_t(s[i]) << 8) | uint8_t(s[i + 1]);
}

uint32_t longword(Bytes s, size_t i)
{
    return (uint32_t(word(s, i)) << 16) | word(s, i + 2);
}

Bytes slice(Bytes data, size_t start, size_t length)
{
    if (start > data.size() || length > data.size() - start) return {};
    return data.substr(start, length);
}

// AppleSingle and AppleDouble v1 use the same descriptor table.
Bytes forkBytes(Bytes file, uint32_t magic)
{
    if (file.size() < 26 || longword(file, 0) != magic || longword(file, 4) != 0x10000) return {};
    size_t end = 26 + 12 * word(file, 24);
    if (end > file.size()) return {};
    for (size_t i = 26; i < end; i += 12)
    {
        if (longword(file, i) != 2) continue;
        auto offset = longword(file, i + 4);
        if (offset < end) return {};
        auto fork = slice(file, offset, longword(file, i + 8));
        if (fork.size() < 16 || longword(fork, 4) < 16) return {};
        auto map = slice(fork, longword(fork, 4), longword(fork, 12));
        if (map.size() >= 28) return fork;
    }
    return {};
}

// Reference offsets are relative to the type list. Data offsets are
// 24-bit and exclude the attribute byte in the reference record.
Bytes resource(Bytes fork, uint32_t type, uint16_t id, const Bytes *name = nullptr)
{
    auto data = slice(fork, longword(fork, 0), longword(fork, 8));
    auto map = slice(fork, longword(fork, 4), longword(fork, 12));
    size_t list = word(map, 24);
    if (list + 2 > map.size()) return {};
    unsigned types = uint16_t(word(map, list) + 1);
    if (list + 2 + types * 8 > map.size()) return {};
    for (size_t i = list + 2; i < list + 2 + types * 8; i += 8)
    {
        if (longword(map, i) != type) continue;
        size_t start = list + word(map, i + 6);
        size_t end = start + (1u + word(map, i + 4)) * 12;
        if (end > map.size()) return {};
        for (size_t r = start; r < end; r += 12)
        {
            if (name)
            {
                auto rel = word(map, r + 2);
                size_t pos = word(map, 26) + rel;
                if (rel == 0xffff || pos >= map.size()) continue;
                auto n = uint8_t(map[pos]);
                if (n != name->size() || slice(map, pos + 1, n) != *name) continue;
            }
            else if (word(map, r) != id) continue;
            auto pos = longword(map, r + 4) & 0xffffff;
            if (pos + 4 > data.size()) return {};
            return slice(data, pos + 4, longword(data, pos));
        }
        break;
    }
    return {};
}

Bytes findFork(const Files &files, std::string path)
{
    auto it = files.find(path);
    if (it == files.end()) return {};
    auto single = forkBytes(*it->second, 0x51600);
    if (!single.empty()) return single;
    path.insert(path.rfind('/') + 1, "%");
    it = files.find(path);
    return it == files.end() ? Bytes{} : forkBytes(*it->second, 0x51607);
}
} // namespace

void Machine::setApplication(const Files &files, std::string path)
{
    auto leaf = path.substr(path.rfind('/') + 1);
    unsigned length = std::min<size_t>(leaf.size(), 31);
    mem.write8(0x910, length);
    for (unsigned i = 0; i < length; ++i) mem.write8(0x911 + i, leaf[i]);
    resourceFiles.erase(2);
    auto fork = findFork(files, path);
    if (!fork.empty()) resourceFiles.emplace(2, fork);
}

uint32_t Machine::Zone::take(uint32_t count)
{
    if (!count || count > size || live.size() >= 4096) return 0;
    uint32_t need = 12 + ((count + 3) & ~3u);
    uint32_t addr = first;
    for (auto &[p, length] : live)
    {
        if (addr + need <= p) break;
        addr = p + length;
    }
    if (addr + need > limit) return 0;
    live.emplace(addr, need);
    return addr;
}

uint32_t Machine::newPtr(uint32_t size, Runtime::NewPtr allocatePtr)
{
    if (zone.first && mem.read32(0x118) == zone.base) return zone.take(size);
    // cmdo allocates its parsing heap with NewPtr, then passes it to
    // InitZone. Never let ROMlib traverse guest-writable zone links.
    if (size > page && size <= 4 * page && !zone.base)
    {
        constexpr uint32_t base = 0xe10000;
        for (unsigned i = 0; i < size; i += page)
            if (mem.mapped(base + i)) return 0;
        if (!allocate(base, size)) return 0;
        zone.base = base;
        zone.size = size;
        return base;
    }
    constexpr uint32_t toolboxBase = 0xe00000;
    if (!size || size > page - sharedBytes || blocks.size() >= 64 || mem.mapped(toolboxBase)) return 0;
    auto data = allocatePtr(size);
    if (!data) return 0;
    uint32_t ptr = toolboxBase + sharedBytes;
    blocks.emplace(ptr, Block{size, std::move(data)});
    sharedBytes += (size + 3) & ~3u;
    return ptr;
}

uint32_t Machine::newHandle(uint32_t size, Runtime::NewPtr allocatePtr)
{
    if (nextMaster >= 0xa000) return 0;
    auto p = newPtr(size, allocatePtr);
    if (!p) return 0;
    auto h = nextMaster;
    nextMaster += 4;
    handles.emplace(h, p);
    mem.write32(h, p);
    return h;
}

void Machine::releaseHandle(uint32_t master)
{
    auto data = handles.at(master);
    zone.live.erase(data);
    blocks.erase(data);
    mem.write32(master, 0);
    handles.erase(master);
}

bool Machine::resourceTrap(uint16_t op, const Files &files, Runtime::NewPtr allocatePtr,
                           Runtime::InitManager manager, bool trace)
{
    auto usp = core->reg(USP), sp = core->reg(A7), a0 = core->reg(A0);
    auto pc = mem.read32(sp + 2);
    auto result = [&](int err) {
        core->set_reg(D0, err);
        mem.write16(0x220, err);
        mem.write16(sp, (mem.read16(sp) & ~0xf) | (err ? 8 : 4));
    };
    auto copyHandle = [&](Bytes bytes, unsigned padding = 0) {
        auto h = newHandle(bytes.size() + padding, allocatePtr);
        if (h)
            for (unsigned i = 0; i < bytes.size(); ++i) mem.write8(handles.at(h) + i, bytes[i]);
        return h;
    };
    switch (op)
    {
        case 0xa93b: // GetMenuBar, empty at startup
        {
            uint8_t bar[Runtime::qdSize]{};
            if (!valid(usp, 4) || !manager(op, bar)) return false;
            auto h = copyHandle(Bytes(reinterpret_cast<char *>(bar), 12));
            mem.write32(usp, h);
            if (trace) fprintf(stderr, "  GetMenuBar handle=%08x\n", h);
            break;
        }
        case 0xa997: // OpenResFile
        {
            if (!valid(usp, 6)) return false;
            auto name = mem.read32(usp);
            if (!valid(name, 1)) return false;
            unsigned n = mem.read8(name);
            if (!valid(name, n + 1)) return false;
            std::string path;
            for (unsigned i = 1; i <= n; ++i) path += char(mem.read8(name + i));
            if (path.rfind("/:", 0) != 0) return false;
            path.erase(0, 1);
            for (auto &ch : path)
                if (ch == ':') ch = '/';
            auto fork = findFork(files, path);
            int ref = -1, err = files.count(path) ? -39 : -43;
            if (!fork.empty() && resourceFiles.size() < 16)
            {
                ref = 3 + resourceFiles.size();
                resourceFiles.emplace(ref, fork);
                mem.write16(0xa5a, ref);
                err = 0;
            }
            mem.write16(0xa60, err);
            mem.write16(usp + 4, ref);
            core->set_reg(USP, usp + 4);
            if (trace) fprintf(stderr, "  OpenResFile %s ref=%d err=%d\n", path.c_str(), ref, err);
            break;
        }
        case 0xa975: // TickCount
            if (!valid(usp, 4)) return false;
            mem.write32(usp, event.ticks);
            break;
        case 0xa9a1: // GetNamedResource
        {
            if (!valid(usp, 12)) return false;
            auto name = mem.read32(usp), type = mem.read32(usp + 4);
            if (!valid(name, 1)) return false;
            unsigned len = mem.read8(name);
            if (!valid(name, len + 1)) return false;
            std::string text;
            for (unsigned i = 1; i <= len; ++i) text += char(mem.read8(name + i));
            Bytes key = text, bytes;
            for (auto it = resourceFiles.rbegin(); it != resourceFiles.rend(); ++it)
            {
                bytes = resource(it->second, type, 0, &key);
                if (!bytes.empty()) break;
            }
            auto h = bytes.empty() ? 0u : copyHandle(bytes);
            mem.write16(0xa60, bytes.empty() ? -192 : h ? 0 : -108);
            mem.write32(usp + 8, h);
            core->set_reg(USP, usp + 8);
            if (trace) fprintf(stderr, "  GetNamedResource %08x %s -> %08x\n", type, text.c_str(), h);
            break;
        }
        case 0xa81f: // Get1Resource
        {
            if (!valid(usp, 10)) return false;
            auto it = resourceFiles.find(mem.read16(0xa5a));
            auto type = mem.read32(usp + 2);
            auto id = mem.read16(usp);
            Bytes bytes;
            if (it != resourceFiles.end()) bytes = resource(it->second, type, id);
            auto h = bytes.empty() ? 0u : copyHandle(bytes);
            mem.write16(0xa60, bytes.empty() ? -192 : h ? 0 : -108);
            mem.write32(usp + 6, h);
            core->set_reg(USP, usp + 6);
            if (trace) fprintf(stderr, "  Get1Resource type=%08x id=%u bytes=%zu handle=%08x\n", type, id, bytes.size(), h);
            break;
        }
        case 0xa019: // InitZone
        {
            if (!valid(a0, 14) || !zone.base || zone.first || mem.read32(a0) != zone.base ||
                mem.read32(a0 + 4) != zone.base + zone.size || mem.read32(a0 + 10)) return false;
            unsigned masters = mem.read16(a0 + 8);
            if (masters * 4 + 96 >= zone.size) return false;
            zone.first = zone.base + 76 + masters * 4;
            zone.limit = zone.base + zone.size - 16;
            mem.write32(zone.base, zone.limit);
            mem.write16(zone.base + 20, masters);
            mem.write32(0x118, zone.base);
            result(0);
            if (trace) fprintf(stderr, "  InitZone size=%u masters=%u\n", zone.size, masters);
            break;
        }
        case 0xa01b: // SetZone
            if (a0 != appZone && (!zone.first || a0 != zone.base)) return false;
            mem.write32(0x118, a0);
            result(0);
            break;
        case 0xa122: // NewHandle
        case 0xaa07: // NewPixPat, initial pattern only
        {
            if (op == 0xaa07 && !valid(usp, 4)) return false;
            auto h = newHandle(op == 0xaa07 ? 28 : core->reg(D0), allocatePtr);
            if (op == 0xaa07)
            {
                if (h)
                {
                    uint32_t data = handles.at(h);
                    mem.write16(data + 14, 0xffff);
                    mem.write32(data + 20, 0xaa55aa55);
                    mem.write32(data + 24, 0xaa55aa55);
                }
                mem.write32(usp, h);
            }
            else
            {
                core->set_reg(A0, h);
                result(h ? 0 : -108);
            }
            break;
        }
        case 0xa028:
        case 0xa128: // RecoverHandle
        {
            uint32_t h = 0;
            for (auto &[master, ptr] : handles)
                if (ptr == a0) { h = master; break; }
            core->set_reg(A0, h);
            result(h ? 0 : -109);
            break;
        }
        case 0xa9f0: // Classic short-format LoadSeg
        {
            if (!valid(usp, 2)) return false;
            auto id = mem.read16(usp);
            auto it = resourceFiles.find(mem.read16(0xa5a));
            if (it == resourceFiles.end()) return false;
            auto code = resource(it->second, 0x434f4445, id);
            if (code.size() < 6 || word(code, 0) == 0xa89f) return false;
            uint64_t table = uint64_t(core->reg(A5)) + mem.read16(0x934) + word(code, 0);
            unsigned count = word(code, 2);
            // Validate the complete CODE 0 jump table slice before
            // replacing any MOVE.W #seg,-(SP); LoadSeg pair with JMP.
            if (!count || table > UINT32_MAX || segments.count(table) || !valid(table, count * 8) ||
                pc < table + 6 || pc >= table + count * 8 || (pc - table) % 8 != 6) return false;
            for (unsigned i = 0; i < count; ++i)
            {
                uint32_t slot = table + i * 8;
                if (mem.read16(slot + 2) != 0x3f3c || mem.read16(slot + 4) != id ||
                    mem.read16(slot + 6) != op || (mem.read16(slot) & 1) || mem.read16(slot) + 6u > code.size()) return false;
            }
            // The 68040 fetches ahead even when the last instruction
            // is RTS. Keep the lookahead inside the code allocation.
            auto h = copyHandle(code, 4);
            if (!h) return false;
            for (unsigned i = 0; i < count; ++i)
            {
                uint32_t slot = table + i * 8;
                auto dest = handles.at(h) + 4 + mem.read16(slot);
                mem.write16(slot, id);
                mem.write16(slot + 2, 0x4ef9);
                mem.write32(slot + 4, dest);
            }
            segments.emplace(table, Segment{count, h});
            core->set_reg(USP, usp + 2);
            mem.write32(sp + 2, pc - 4); // retry through the new JMP
            trap = -1;
            if (trace) fprintf(stderr, "  LoadSeg id=%u count=%u bytes=%zu entry=%08x\n",
                               id, count, code.size(), mem.read32(pc - 2));
            return true;
        }
        case 0xa9f1: // UnloadSeg takes the address of a patched JMP
        {
            if (!valid(usp, 4)) return false;
            auto address = mem.read32(usp);
            auto it = segments.upper_bound(address);
            if (it == segments.begin()) return false;
            --it;
            auto [count, h] = it->second;
            auto offset = address - it->first;
            if (offset >= count * 8 || offset % 8 != 2 || !handles.count(h) ||
                !valid(it->first, count * 8)) return false;
            for (unsigned i = 0; i < count; ++i)
            {
                auto slot = it->first + i * 8;
                auto id = mem.read16(slot);
                auto target = mem.read32(slot + 4);
                mem.write16(slot, target - handles.at(h) - 4);
                mem.write16(slot + 2, 0x3f3c);
                mem.write16(slot + 4, id);
                mem.write16(slot + 6, 0xa9f0);
            }
            releaseHandle(h);
            segments.erase(it);
            core->set_reg(USP, usp + 4);
            break;
        }
        case 0xa064: // MoveHHi
        case 0xa029: // HLock: fixed guest master pointers never move
            result(handles.count(a0) ? 0 : -109);
            break;
        case 0xa9a3: // ReleaseResource
        {
            if (!valid(usp, 4)) return false;
            auto it = handles.find(mem.read32(usp));
            if (it == handles.end()) return false;
            releaseHandle(it->first);
            mem.write16(0xa60, 0);
            core->set_reg(USP, usp + 4);
            break;
        }
        default: return false;
    }
    mem.write32(sp + 2, pc + 2);
    trap = -1;
    return true;
}

bool Machine::layoutTrap(uint16_t op, Runtime::InitManager manager, bool trace)
{
    auto usp = core->reg(USP), sp = core->reg(A7);
    auto pc = mem.read32(sp + 2);
    constexpr uint32_t port = 0x8100;
    unsigned pop;
    if (op == 0xa887 || op == 0xa88a) // TextFont / TextSize
    {
        if (!valid(usp, 2)) return false;
        mem.write16(port + (op == 0xa887 ? 68 : 74), mem.read16(usp));
        pop = 2;
    }
    else if (op == 0xa88c) // StringWidth
    {
        if (!valid(usp, 6)) return false;
        uint32_t str = mem.read32(usp);
        if (!valid(str, 1)) return false;
        unsigned length = mem.read8(str) + 1;
        uint8_t data[Runtime::qdSize]{};
        if (length > sizeof data - 4 || !valid(str, length)) return false;
        for (unsigned i = 0; i < 4; ++i) data[i] = mem.read8(port + (i < 2 ? 68 : 72) + i);
        for (unsigned i = 0; i < length; ++i) data[i + 4] = mem.read8(str + i);
        if (!manager(op, data)) return false;
        mem.write16(usp + 4, (data[0] << 8) | data[1]);
        if (trace) fprintf(stderr, "  StringWidth bytes=%u width=%u\n", length - 1, mem.read16(usp + 4));
        pop = 4;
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
