#include "machine.h"
#include <algorithm>
#include <cstdio>
#include <optional>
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
std::string forkBytes(const RegularFile &source, uint32_t magic)
{
    std::string file(26, 0);
    if (!source.read(0, file.data(), 26) || longword(file, 0) != magic || longword(file, 4) != 0x10000) return {};
    size_t end = 26 + 12 * word(file, 24);
    file.resize(end);
    if (!source.read(26, file.data() + 26, end - 26)) return {};
    for (size_t i = 26; i < end; i += 12)
    {
        if (longword(file, i) != 2) continue;
        auto offset = longword(file, i + 4);
        if (offset < end) return {};
        auto length = longword(file, i + 8);
        if (offset > source.size || length > source.size - offset || length > (16 << 20)) return {};
        std::string fork(length, 0);
        if (!source.read(offset, fork.data(), length)) return {};
        if (fork.size() < 16 || longword(fork, 4) < 16) return {};
        auto map = slice(fork, longword(fork, 4), longword(fork, 12));
        if (map.size() >= 28) return fork;
    }
    return {};
}

// Reference offsets are relative to the type list. Data offsets are
// 24-bit and exclude the attribute byte in the reference record.
Bytes resource(Bytes fork, uint32_t type, uint16_t id, const Bytes *name = nullptr, size_t *entry = nullptr)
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
            if (entry) *entry = r;
            return slice(data, pos + 4, longword(data, pos));
        }
        break;
    }
    return {};
}

std::string findFork(const FileTree &files, std::string path)
{
    auto data = files.file(path);
    if (!data) return {};
    auto single = forkBytes(*data, 0x51600);
    if (!single.empty()) return single;
    path.insert(path.rfind('/') + 1, "%");
    auto companion = files.file(path);
    return companion ? forkBytes(*companion, 0x51607) : std::string{};
}
} // namespace

void Machine::setApplication(const FileTree &files, std::string path)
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
    // Keep an empty handle addressable without exposing a byte of stale
    // zone data as text through GetHandleSize or HandToHand.
    auto p = newPtr(std::max(1u, size), allocatePtr);
    if (!p) return 0;
    auto h = nextMaster;
    nextMaster += 4;
    handles.emplace(h, p);
    handleSizes.emplace(h, size);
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
    handleSizes.erase(master);
    pinned.erase(master);
    editorCopies.erase(master);
    pixPats.erase(master);
}

int Machine::resizeHandle(uint32_t h, uint32_t size, Runtime::NewPtr allocatePtr)
{
    auto old = handles.at(h);
    if (size == handleSizes.at(h)) return 0;
    if (!size || size > page * 4) return -108;
    bool inZone = zone.live.count(old);
    if (!inZone && (size > page || (zone.first && mem.read32(0x118) == zone.base))) return -108;
    auto dest = inZone ? zone.take(size) : newPtr(size, allocatePtr);
    if (!dest) return -108;
    for (unsigned i = 0; i < std::min(size, handleSizes.at(h)); ++i)
        mem.write8(dest + i, mem.read8(old + i));
    zone.live.erase(old);
    blocks.erase(old);
    handles[h] = dest;
    handleSizes[h] = size;
    mem.write32(h, dest);
    return 0;
}

uint32_t Machine::loadResource(uint32_t type, uint16_t id, Runtime::NewPtr alloc)
{
    for (auto it = resourceFiles.rbegin(); it != resourceFiles.rend(); ++it)
    {
        auto code = resource(it->second.fork, type, id);
        if (!code.empty()) return copyHandle(alloc, code.data(), code.size(), 4);
    }
    return 0;
}

uint32_t Machine::copyHandle(Runtime::NewPtr allocatePtr, const void *data, unsigned size, unsigned padding)
{
    auto h = newHandle(size + padding, allocatePtr);
    if (h)
    {
        auto dest = handles.at(h);
        for (unsigned i = 0; i < size; ++i)
            mem.write8(dest + i, static_cast<const uint8_t *>(data)[i]);
    }
    return h;
}

std::pair<uint32_t, size_t> Machine::getResource(uint32_t type, uint16_t id, Runtime::NewPtr allocatePtr,
                                                 bool currentOnly, const Bytes *name)
{
    auto it = resourceFiles.find(mem.read16(0xa5a));
    if (it == resourceFiles.end()) return {};
    for (;;)
    {
        auto &file = it->second;
        size_t entry;
        auto bytes = resource(file.fork, type, id, name, &entry);
        if (!bytes.empty())
        {
            // Named and numbered lookups share one master per open map.
            // Released master addresses are never reused by this Machine.
            auto &h = file.loaded[entry];
            if (!handles.count(h)) h = copyHandle(allocatePtr, bytes.data(), bytes.size());
            return {h, bytes.size()};
        }
        if (currentOnly || it == resourceFiles.begin()) return {};
        --it;
    }
}

bool Machine::resourceTrap(uint16_t op, const FileTree &files, Runtime::NewPtr allocatePtr,
                           Runtime::InitManager manager, bool trace)
{
    auto usp = core->reg(USP), sp = core->reg(A7), a0 = core->reg(A0);
    auto pc = mem.read32(sp + 2);
    auto result = [&](int err) {
        core->set_reg(D0, err);
        mem.write16(0x220, err);
        mem.write16(sp, (mem.read16(sp) & ~0xf) | (err ? 8 : 4));
    };
    auto guestSetZone = [&](uint32_t z) -> std::optional<int> {
        if (z != appZone && (!zone.first || z != zone.base)) return {};
        mem.write32(0x118, z);
        return 0;
    };
    // Fixed guest masters never move. These calls only validate the handle.
    auto guestHLock = [&](uint32_t h) -> std::optional<int> { return handles.count(h) ? 0 : -109; };
    auto guestHUnlock = guestHLock;
    auto guestMoveHHi = guestHLock;
    auto guestDisposeHandle = [&](uint32_t h) -> std::optional<int> {
        if (!handles.count(h)) return -109;
        if (pinned.count(h) && (!editorCopies.count(h) || !bridge ||
                                !restoreEditor || !restoreEditor(*bridge, h))) return -109;
        releaseHandle(h);
        return 0;
    };
    auto guestSetHandleSize = [&](uint32_t h, uint32_t size) -> std::optional<int> {
        if (!handles.count(h)) return -109;
        if (pinned.count(h)) return -117;
        return resizeHandle(h, size, allocatePtr);
    };
    auto guestGetPtrSize = [&](uint32_t address) {
        auto block = blocks.find(address);
        return block == blocks.end() ? -110 : int(block->second.size);
    };
    auto guestGetHandleSize = [&](uint32_t h) {
        return handles.count(h) ? int(handleSizes.at(h)) : -109;
    };
    auto sizeResult = [&](int size) {
        if (size < 0) return result(size);
        result(0);
        core->set_reg(D0, size);
        if (size) mem.write16(sp, mem.read16(sp) & ~4);
    };
    // Guest handles never enter ROMlib. An invalid address stops the trap,
    // while an allocation failure returns a Memory Manager error to the guest.
    auto live = [&](uint32_t h) {
        return handles.count(h) && mem.read32(h) == handles.at(h);
    };
    auto duplicate = [&](uint32_t src, uint32_t &h, uint32_t size, const char *name) -> std::optional<int> {
        if (!valid(src, size)) return {};
        h = newHandle(size, allocatePtr);
        if (!h) return -108;
        auto dest = handles.at(h);
        for (unsigned i = 0; i < size; ++i) mem.write8(dest + i, mem.read8(src + i));
        if (trace && size >= 2)
            fprintf(stderr, "  %s bytes=%u first=%04x\n", name, size, mem.read16(dest));
        return 0;
    };
    auto guestPtrToHand = [&](uint32_t src, uint32_t &h, uint32_t size) {
        return duplicate(src, h, size, "PtrToHand");
    };
    auto guestHandToHand = [&](uint32_t &h) -> std::optional<int> {
        if (!live(h)) return {};
        auto src = h;
        auto err = duplicate(handles.at(src), h, handleSizes.at(src), "HandToHand");
        if (err == 0 && editorCopies.count(src)) editorCopies.at(src) = h;
        return err;
    };
    auto replace = [&](uint32_t src, uint32_t h, uint32_t size, bool append) -> std::optional<int> {
        if (!live(h)) return -109;
        if (pinned.count(h)) return -117;
        auto offset = append ? handleSizes.at(h) : 0u;
        if (size > page * 4 || offset > page * 4 - size) return -108;
        if (!valid(src, size)) return {};
        // The input can point into the handle that resizeHandle relocates.
        std::vector<uint8_t> copy(size);
        for (unsigned i = 0; i < size; ++i) copy[i] = mem.read8(src + i);
        if (auto err = resizeHandle(h, offset + size, allocatePtr)) return err;
        auto dest = handles.at(h) + offset;
        for (unsigned i = 0; i < size; ++i) mem.write8(dest + i, copy[i]);
        return 0;
    };
    auto guestPtrToXHand = [&](uint32_t src, uint32_t h, uint32_t size) {
        return replace(src, h, size, false);
    };
    auto guestPtrAndHand = [&](uint32_t src, uint32_t h, uint32_t size) {
        return replace(src, h, size, true);
    };
    auto guestHandAndHand = [&](uint32_t src, uint32_t h) -> std::optional<int> {
        if (!live(src)) return -109;
        return replace(handles.at(src), h, handleSizes.at(src), true);
    };
    switch (op)
    {
#include "guest_register.inc"
        case 0xa9f9: // InfoScrap, the private low-memory scrap record
            if (!valid(usp, 4)) return false;
            mem.write32(usp, 0x960);
            break;
        case 0xa9fd: // GetScrap: size probe in an empty private scrap
            if (!valid(usp, 16) || mem.read32(usp + 8)) return false;
            mem.write32(usp + 12, -102); // noTypeErr
            core->set_reg(USP, usp + 12);
            break;
        case 0xa346: // NGetTrapAddress, OS
        case 0xa746: // NGetTrapAddress, Toolbox
        {
            // The measured probes compare addresses. If the guest calls
            // one, the thunk re-enters this CPU's own A-line dispatcher.
            auto index = core->reg(D0) & 0xff;
            auto entry = 0x8210u;
            uint16_t trapWord = 0xa89f;
            if (op == 0xa346 && index == 0x90) { entry += 4; trapWord = 0xa090; }
            else if (op == 0xa346 && index == 0x55) { entry += 8; trapWord = 0xa055; }
            else if (index != 0x9f) return false;
            mem.write16(entry, trapWord);
            mem.write16(entry + 2, 0x4e75);
            core->set_reg(A0, entry);
            core->set_reg(D0, 0);
            mem.write16(sp, (mem.read16(sp) & ~0xf) | 4);
            break;
        }
        case 0xa090: // SysEnvirons v1
        {
            uint8_t data[Runtime::qdSize]{};
            if (core->reg(D0) != 1 || !valid(a0, 16) || !manager(op, data)) return false;
            for (unsigned i = 0; i < 16; ++i) mem.write8(a0 + i, data[i]);
            core->set_reg(D0, 0);
            mem.write16(sp, (mem.read16(sp) & ~0xf) | 4);
            break;
        }
        case 0xa214: // PBHGetVol
        case 0xa207: // PBHGetVInfo, default root only
        {
            bool info = op == 0xa207;
            if (!valid(a0, info ? 122 : 52)) return false;
            auto ref = mem.read16(a0 + 22);
            if (info && (mem.read16(a0 + 28) || (ref && ref != rootWD && ref != 0xffff))) return false;
            auto name = mem.read32(a0 + 18);
            if (name && !valid(name, 2)) return false;
            if (name) mem.write16(name, 0x012f);
            mem.write16(a0 + 4, 5);
            mem.write16(a0 + 6, op);
            mem.write16(a0 + 16, 0);
            if (!info)
            {
                rootOpen = true;
                mem.write16(a0 + 22, rootWD);
                mem.write16(a0 + 32, 0xffff);
                mem.write32(a0 + 48, 2);
            }
            else
            {
                mem.write16(a0 + 22, 0xffff);
                for (unsigned i = 30; i < 122; ++i) mem.write8(a0 + i, 0);
                mem.write32(a0 + 48, 512); // allocation block size
                mem.write16(a0 + 64, 0x4244); // HFS signature
                mem.write32(a0 + 82, files.fs.size());
            }
            core->set_reg(D0, 0);
            mem.write16(sp, (mem.read16(sp) & ~0xf) | 4);
            break;
        }
        case 0xa99a: // CloseResFile
        {
            if (!valid(usp, 2)) return false;
            auto ref = mem.read16(usp);
            bool closed = resourceFiles.erase(ref);
            if (closed && mem.read16(0xa5a) == ref)
                mem.write16(0xa5a, resourceFiles.empty() ? 0 : resourceFiles.rbegin()->first);
            mem.write16(0xa60, closed ? 0 : -193);
            core->set_reg(USP, usp + 2);
            break;
        }
        case 0xaa08: // DisposePixPat, private NewPixPat records only
        {
            if (!valid(usp, 4)) return false;
            auto h = mem.read32(usp);
            if (!handles.count(h) || !pixPats.erase(h)) return false;
            releaseHandle(h);
            core->set_reg(USP, usp + 4);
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
            int ref = -1, err = files.hasFile(path) ? -39 : -43;
            if (!fork.empty() && resourceFiles.size() < 16)
            {
                ref = 3 + resourceFiles.size();
                while (resourceFiles.count(ref)) ++ref;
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
        case 0xa820: // Get1NamedResource
        case 0xa9a1: // GetNamedResource
        {
            if (!valid(usp, 12)) return false;
            auto name = mem.read32(usp), type = mem.read32(usp + 4);
            if (!valid(name, 1)) return false;
            unsigned len = mem.read8(name);
            if (!valid(name, len + 1)) return false;
            std::string text;
            for (unsigned i = 1; i <= len; ++i) text += char(mem.read8(name + i));
            Bytes key = text;
            auto [h, size] = getResource(type, 0, allocatePtr, op == 0xa820, &key);
            mem.write16(0xa60, !size ? -192 : h ? 0 : -108);
            mem.write32(usp + 8, h);
            core->set_reg(USP, usp + 8);
            if (trace) fprintf(stderr, "  GetNamedResource %08x %s -> %08x\n", type, text.c_str(), h);
            break;
        }
        case 0xa994: // CurResFile
            if (!valid(usp, 2)) return false;
            mem.write16(usp, mem.read16(0xa5a));
            break;
        case 0xa998: // UseResFile
            if (!valid(usp, 2)) return false;
            if (resourceFiles.count(mem.read16(usp)))
            {
                mem.write16(0xa5a, mem.read16(usp));
                mem.write16(0xa60, 0);
            }
            else mem.write16(0xa60, -193);
            core->set_reg(USP, usp + 2);
            break;
        case 0xa9a0: // GetResource, starting at the current map
        case 0xa81f: // Get1Resource
        {
            if (!valid(usp, 10)) return false;
            auto type = mem.read32(usp + 2);
            auto id = mem.read16(usp);
            auto [h, size] = getResource(type, id, allocatePtr, op == 0xa81f);
            mem.write16(0xa60, !size ? (op == 0xa81f ? -192 : 0) : h ? 0 : -108);
            mem.write32(usp + 6, h);
            core->set_reg(USP, usp + 6);
            if (trace) fprintf(stderr, "  %s type=%08x id=%u bytes=%zu handle=%08x\n",
                               op == 0xa81f ? "Get1Resource" : "GetResource", type, id, size, h);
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
                    pixPats.insert(h);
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
            auto code = resource(it->second.fork, 0x434f4445, id);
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
            auto h = copyHandle(allocatePtr, code.data(), code.size(), 4);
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
        case 0xa9a3: // ReleaseResource
        {
            if (!valid(usp, 4)) return false;
            auto it = handles.find(mem.read32(usp));
            if (it == handles.end() || pinned.count(it->first)) return false;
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

} // namespace aux68k
