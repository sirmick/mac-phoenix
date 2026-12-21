#include "machine.h"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <set>

namespace aux68k
{
using namespace cpu::m68k;

namespace
{
// A private supervisor page. TRAP #0 and #15 stack a format-0 frame.
// $7100 stops run() at the vector, letting us service the call outside
// the CPU's C++ stack. RTE restores the guest PC, CCR and user stack.
constexpr uint32_t vectors = 0xff000000, gate = vectors + 1024;
constexpr uint32_t stack = 0xfffc0000;
// One private 64 KiB guest window for ROMlib blocks. Even valid Mac
// addresses may alias COFF low memory on the smaller System heap.
constexpr uint32_t toolboxBase = 0x00e00000;
constexpr uint32_t imageLimit = 0x80000000;

uint16_t word(const char *p)
{
    return (uint8_t(p[0]) << 8) | uint8_t(p[1]);
}

uint32_t longword(const char *p)
{
    return (uint32_t(word(p)) << 16) | word(p + 2);
}
} // namespace

Machine::Machine()
{
    mem.set_io(this);
    core = cpu::create("mame-68k", {}, mem, *this);
}

bool Machine::allocate(uint32_t addr, uint32_t count)
{
    for (uint64_t base = addr & ~(page - 1); base < uint64_t(addr) + count; base += page)
    {
        if (pages.count(base)) continue;
        if (base == toolboxBase && !blocks.empty()) return false;
        if (pages.size() >= 128) return false;
        auto &bytes = pages[base];
        bytes.resize(page);
        mem.map(base, page, bytes.data());
    }
    return true;
}

bool Machine::valid(uint32_t addr, uint32_t count) const
{
    if (!count || block(addr, count)) return true;
    if (!addr || uint64_t(addr) + count > (1ULL << 32)) return false;
    for (uint64_t base = addr & ~(page - 1); base < uint64_t(addr) + count; base += page)
        if (base == vectors || !mem.mapped(base)) return false;
    return true;
}

bool Machine::resize(uint32_t end)
{
    if (end < heap || end >= imageLimit || end - heap > 4 * 1024 * 1024) return false;
    if (end > brk && !allocate(brk, end - brk)) return false;
    brk = end;
    return true;
}

std::string Machine::load(const FileTree &files, const std::string &program, const Args &argv, const Args &env)
{
    if (argv.empty()) return "missing executable";
    uint32_t entry = 0;
    bool executable = false;
    std::vector<std::string> todo{program};
    std::set<std::string> loaded;
    std::map<uint32_t, uint32_t> ranges;
    for (size_t index = 0; index < todo.size(); ++index)
    {
        const auto name = todo[index];
        if (!loaded.insert(name).second) continue;
        auto contents = files.file(name);
        if (!contents) return "missing file: " + name;
        char header[48 + 64 * 40];
        const char *p = header;
        // Motorola COFF: 20-byte file header, 28-byte a.out header,
        // 40 bytes per section. Shared images can lack F_EXEC.
        if (!contents->read(0, header, 48) || word(p) != 0x150 || word(p + 16) != 28 ||
            (word(p + 20) != 0x10b && word(p + 20) != 0x108 && word(p + 20) != 0x107) ||
            (index == 0 && !(word(p + 18) & 2)))
            return "not executable 68k COFF: " + name;
        unsigned sections = word(p + 2);
        if (!sections || sections > 64 || !contents->read(48, header + 48, 40 * sections))
            return "invalid COFF section table";
        if (!index) entry = longword(p + 36);
        for (unsigned i = 0; i < sections; ++i)
        {
            const char *s = p + 48 + i * 40;
            uint32_t addr = longword(s + 12), len = longword(s + 16);
            uint32_t off = longword(s + 20), flags = longword(s + 36);
            if (!len || (flags & 2)) continue; // NOLOAD, including shared-library placeholders
            if (flags != 0x80 && (off < 48 + 40 * sections || off > contents->size || len > contents->size - off))
                return "truncated COFF section";
            // A/UX .lib contains NUL-padded absolute pathnames.
            if (flags == 0x200)
            {
                if (len > 32 * 1024) return "invalid COFF library list";
                std::string file(len, 0);
                if (!contents->read(off, file.data(), len)) return "cannot read COFF library list";
                for (size_t j = 0; j < len;)
                {
                    if (!file[j])
                    {
                        ++j;
                        continue;
                    }
                    size_t end = file.find('\0', j);
                    if (end >= len || file[j] != '/' || todo.size() >= 32)
                        return "invalid COFF library list";
                    todo.push_back(file.substr(j, end - j));
                    j = end + 1;
                }
                continue;
            }
            if (flags != 0x20 && flags != 0x40 && flags != 0x80) return "unsupported COFF section";
            if (addr >= imageLimit || len > imageLimit - addr) return "invalid COFF address";
            auto next = ranges.lower_bound(addr);
            if ((next != ranges.end() && next->first < addr + len) ||
                (next != ranges.begin() && std::prev(next)->second > addr))
                return "overlapping COFF sections";
            ranges.emplace(addr, addr + len);
            if (!allocate(addr, len)) return "COFF image too large";
            if (flags != 0x80)
            {
                char buffer[Ufs::block];
                for (uint32_t j = 0; j < len; j += Ufs::block)
                {
                    auto n = std::min(Ufs::block, len - j);
                    if (!contents->read(off + j, buffer, n)) return "cannot read COFF section";
                    for (unsigned k = 0; k < n; ++k) mem.write8(addr + j + k, buffer[k]);
                }
            }
            if (!index)
            {
                heap = std::max(heap, addr + len);
                if (flags == 0x20 && entry >= addr && entry < addr + len) executable = true;
            }
        }
    }
    if (!executable || (entry & 1)) return "invalid COFF entry";
    brk = heap;
    lowFree = !mem.mapped(0);
    if (!allocate(0, page) || !allocate(vectors, page) || !allocate(stack, 0u - stack))
        return "no stack space";
    for (unsigned i = 0; i < 256; ++i)
    {
        mem.write32(vectors + 4 * i, gate + 4 * i);
        mem.write16(gate + 4 * i, HOST_OP_RETURN);
        mem.write16(gate + 4 * i + 2, 0x4e73);
    }
    uint32_t top = 0xfffffff0;
    std::vector<uint32_t> args{uint32_t(argv.size())};
    for (auto list : {&argv, &env})
    {
        for (auto &s : *list)
        {
            if (s.size() >= top - stack) return "argument list too long";
            top -= s.size() + 1;
            args.push_back(top);
            for (unsigned i = 0; i < s.size(); ++i)
                mem.write8(top + i, s[i]);
        }
        args.push_back(0);
    }
    if (top - stack < args.size() * 4 + 4096) return "argument list too long";
    uint32_t sp = (top - args.size() * 4) & ~3u;
    for (unsigned i = 0; i < args.size(); ++i)
        mem.write32(sp + 4 * i, args[i]);
    core->reset();
    core->set_reg(VBR, vectors);
    core->set_reg(A7, vectors + page - 16);
    core->set_reg(SR, 0);
    core->set_reg(A7, sp);
    core->set_reg(D0, 0);
    core->set_pc(entry);
    return {};
}

std::unique_ptr<Machine> Machine::fork() const
{
    auto child = std::make_unique<Machine>();
    child->pages = pages;
    for (auto &[addr, bytes] : child->pages)
        child->mem.map(addr, page, bytes.data());
    // The attached parent owns ROMlib's blocks. Snapshot their guest bytes
    // into ordinary child RAM for the UNIX code between fork and exec.
    if (!blocks.empty())
    {
        if (!child->allocate(toolboxBase, page)) return nullptr;
        for (auto &[address, data] : blocks)
            std::copy_n(data.data.get(), data.size, child->pages.at(toolboxBase).data() + (address - toolboxBase));
    }
    // Called only after run() returned. No active host stack pointer to clone.
    std::vector<uint8_t> context(core->context_size());
    core->save_context(context.data());
    child->core->restore_context(context.data());
    child->lowFree = lowFree;
    child->heap = heap;
    child->brk = brk;
    child->trap = trap;
    return child;
}

cpu::Host::OpResult Machine::host_op(cpu::Core &c, uint32_t, uint32_t pc)
{
    if (pc == gate + 10 * 4 && ui >= UI::enabled && (c.reg(SR) & 0x2000))
        trap = 10;
    else if ((pc == gate + 32 * 4 || pc == gate + 47 * 4) && (c.reg(SR) & 0x2000))
    {
        trap = pc == gate + 32 * 4 ? 0 : 15;
    }
    else
    {
        char buf[90];
        snprintf(buf, sizeof buf, "exception at %08x (handler %08x)", mem.read32(c.reg(A7) + 2), pc);
        fault = buf;
    }
    return OpResult::Stop;
}

// Translate only live bytes. A direct page mapping would expose
// unrelated Macintosh objects and heap metadata.
uint8_t *Machine::block(uint32_t addr, uint32_t count) const
{
    auto it = blocks.upper_bound(addr);
    if (it == blocks.begin()) return nullptr;
    --it;
    auto offset = addr - it->first;
    return uint64_t(offset) + count <= it->second.size ? it->second.data.get() + offset : nullptr;
}

// Synchronous PBOpenWD and PBGetWDInfo. The reference fails this lookup
// even though /mac/bin exists in UNIX. There is no Mac volume mapping
// for slash paths yet. Never hand ROMlib an embedded UNIX pointer.
int Machine::workingDirectory(uint32_t pb, unsigned selector, bool trace)
{
    constexpr int paramErr = -50, fnfErr = -43;
    if (!valid(pb, 52)) return paramErr;
    auto name = mem.read32(pb + 18);
    int err = paramErr;
    // A single temporary working directory carries a Pack3 reply into
    // PBGetWDInfo. These refnums are never ROMlib descriptors.
    auto ref = mem.read16(pb + 22);
    if (selector == 7)
    {
        bool redirect = redirectDir && (ref == 0xffff || ref == redirectWD);
        if (!mem.read16(pb + 26) && (!ref || (rootOpen && ref == rootWD) || redirect) &&
            (!name || (ref != redirectWD && valid(name, 2))))
        {
            if (name) mem.write16(name, 0x012f); // Pascal "/"
            mem.write16(pb + 22, 0xffff);
            mem.write32(pb + 28, 0);
            mem.write16(pb + 32, 0xffff);
            mem.write32(pb + 48, redirect && ref == redirectWD ? redirectDir : 2);
            err = 0;
        }
        if (trace) fprintf(stderr, "  PBGetWDInfo ref=%04x result=%d\n", ref, err);
    }
    else if (!name && !ref && !mem.read32(pb + 48))
    {
        rootOpen = true;
        mem.write16(pb + 22, rootWD);
        err = 0;
        if (trace) fprintf(stderr, "  PBOpenWD default ref=%04x\n", rootWD);
    }
    else if (!ref && !mem.read32(pb + 48) && valid(name, 1))
    {
        auto length = mem.read8(name);
        if (length && valid(name, 1u + length) && mem.read8(name + 1) == '/')
        {
            err = fnfErr;
            if (trace)
            {
                fprintf(stderr, "  PBOpenWD result=%d path(hex)=", err);
                for (unsigned i = 1; i <= length; ++i) fprintf(stderr, "%02x", mem.read8(name + i));
                fprintf(stderr, "\n");
            }
        }
    }
    mem.write16(pb + 4, 5); // ioQType
    mem.write16(pb + 6, 0xa260);
    mem.write16(pb + 16, err); // libmac1_s reads ioResult directly
    return err;
}

// AUX_ID_TO_PATH uses the A/UX IDToPathRec, with a C leaf name.
// Resolve only directory identities in this session's UNIX tree.
bool Machine::idToPath(uint32_t record, const FileTree &tree)
{
    if (!valid(record, 16)) return false;
    auto buf = mem.read32(record), name = mem.read32(record + 4);
    auto size = mem.read32(record + 8), id = mem.read32(record + 12);
    std::string path;
    if (!name || !size || size > 1024) return false;
    if (id != 2)
    {
        for (const auto &[dir, ino] : tree.numbers)
            if (ino == id && tree.isDir(dir)) path = dir;
        if (path.empty()) return false;
    }
    path += '/';
    for (unsigned i = 0; i <= 63 && valid(name + i, 1); ++i)
    {
        char ch = mem.read8(name + i);
        if (!ch)
        {
            if (size <= path.size() || !valid(buf, path.size() + 1)) return false;
            for (size_t j = 0; j <= path.size(); ++j) mem.write8(buf + j, path[j]);
            return true;
        }
        if (ch == '/') return false;
        path += ch;
    }
    return false;
}

// Pascal traps leave their result in the caller's reserved slot. The
// exception frame lives on the supervisor stack until RTE.
bool Machine::startupTrap(uint16_t op, uint32_t pc, int pid, bool trace, const FileTree &tree)
{
    auto usp = core->reg(USP);
    auto sp = core->reg(A7);
    uint32_t d0 = core->reg(A5), a0 = pc + 2;
    unsigned pop;
    uint16_t flags = 4; // Z
    if (op == 0xabf9) // AUXDispatch(short selector, Ptr p)
    {
        if (!valid(usp, 10)) return false;
        auto param = mem.read32(usp);
        auto selector = mem.read16(usp + 4);
        int32_t result = 0;
        if (selector == 6 && ui == UI::started && valid(param, 4))
            result = hasChildren; // AUX_CHECK_KIDS
        else if (selector == 28 && ui == UI::started)
        {
            if (!idToPath(param, tree)) return false;
        }
        else if (param) return false;
        else if (selector == 25 && ui == UI::started)
            result = -1; // AUX_VFS_VREFNUM, the private "/" volume
        else if (selector == 47 && ui == UI::enabled)
            ui = UI::timer;
        else if (selector == 46 && ui == UI::timer)
        {
            ui = UI::started;
            suspendPending = true;
        }
        else return false;
        pop = 6;
        mem.write32(usp + pop, result);
        flags = result < 0 ? 8 : result == 0 ? 4 : 0;
        if (trace) fprintf(stderr, "  AUXDispatch selector=%u result=%d\n", selector, result);
    }
    else if (op == 0xa88f && ui == UI::started && valid(usp, 4))
    {
        // libmac1_s asks for a word then passes it straight back. Use
        // the current task's identity, never the foreground Mac's.
        auto selector = mem.read16(usp);
        if (selector == 0x13)
        {
            pop = 2;
            a0 = uint16_t(pid);
            mem.write16(usp + pop, a0);
            flags = 0;
        }
        else if (selector == 0x11 && mem.read16(usp + 2) == uint16_t(pid) && valid(usp, 8))
        {
            pop = 4;
            d0 = 0;
            mem.write32(usp + pop, 0);
        }
        else return false;
        if (trace) fprintf(stderr, "  OSDispatch selector=%04x task=%d\n", selector, pid);
    }
    else if (op == 0xa971 && ui == UI::started && valid(usp, 8))
    {
        auto record = mem.read32(usp);
        if (!valid(record, 16)) return false;
        bool suspend = suspendPending && (mem.read16(usp + 4) & 0x8000);
        if (suspend) suspendPending = false;
        mem.write16(record, suspend ? 15 : 0);
        mem.write32(record + 2, suspend ? 0x01000002 : 0);
        mem.write32(record + 6, event.ticks);
        mem.write16(record + 10, event.v);
        mem.write16(record + 12, event.h);
        mem.write16(record + 14, event.modifiers);
        pop = 6;
        mem.write8(usp + pop, suspend);
        d0 = (d0 & 0xffff0000) | (suspend ? 0x100 : 0);
        flags = suspend ? 0 : 4;
        if (trace) fprintf(stderr, "  EventAvail what=%d ticks=%u\n", suspend ? 15 : 0, event.ticks);
    }
    else return false;

    core->set_reg(USP, usp + pop);
    core->set_reg(D0, d0);
    core->set_reg(A0, a0);
    mem.write16(sp, (mem.read16(sp) & ~0xf) | flags);
    mem.write32(sp + 2, pc + 2);
    trap = -1;
    return true;
}

// A/UX 3.1.1 sendsig, ordinary stack. The handler preserves nonvolatile
// registers. The frame saves the scratch registers and a five-long context.
// Leave room above the context for the unmodelled FP save area.
void Machine::deliverSignal(unsigned number, uint32_t handler, uint32_t mask)
{
    constexpr uint32_t frameSize = 196;
    // At a syscall boundary the core is about to execute RTE. A timeslice
    // can also end in ordinary user code with no exception frame.
    bool rte = core->reg(SR) & 0x2000;
    auto sp = core->reg(A7);
    auto old = rte ? core->reg(USP) : sp;
    auto frame = old - frameSize;
    if (handler < 2 || (handler & 1) || !valid(handler, 2) || old < frameSize || !valid(frame, frameSize))
    {
        fault = "invalid signal handler or stack";
        return;
    }
    for (unsigned i = 0; i < frameSize; i += 4) mem.write32(frame + i, 0);
    mem.write32(frame, frame + 36);
    mem.write32(frame + 4, number);
    mem.write32(frame + 12, frame + 44);
    mem.write32(frame + 20, core->reg(D0));
    mem.write32(frame + 24, core->reg(D1));
    mem.write32(frame + 28, core->reg(A0));
    mem.write32(frame + 32, core->reg(A1));
    mem.write16(frame + 36, 0x203c); // move.l #sigcleanup,d0
    mem.write32(frame + 38, 150);
    mem.write16(frame + 42, 0x4e4f); // trap #15
    mem.write32(frame + 48, mask);
    mem.write32(frame + 52, old);
    mem.write32(frame + 56, rte ? mem.read32(sp + 2) : core->pc());
    mem.write32(frame + 60, rte ? mem.read16(sp) : core->reg(SR));
    if (rte)
    {
        core->set_reg(USP, frame);
        mem.write32(sp + 2, handler);
    }
    else
    {
        core->set_reg(A7, frame);
        core->set_pc(handler);
    }
    trap = -1;
}

bool Machine::signalCleanup(uint32_t &mask)
{
    // RTS popped the return address before entering the stack stub.
    auto frame = core->reg(USP) - 4;
    if (!valid(frame, 36)) return false;
    auto context = mem.read32(frame + 12);
    if (!valid(context, 20)) return false;
    auto pc = mem.read32(context + 12);
    if ((pc & 1) || !valid(pc, 2)) return false;
    mask = mem.read32(context + 4);
    core->set_reg(D0, mem.read32(frame + 20));
    core->set_reg(D1, mem.read32(frame + 24));
    core->set_reg(A0, mem.read32(frame + 28));
    core->set_reg(A1, mem.read32(frame + 32));
    core->set_reg(USP, mem.read32(context + 8));
    auto sp = core->reg(A7);
    mem.write32(sp + 2, pc);
    mem.write16(sp, mem.read32(context + 16) & 0x1f); // only user condition codes
    trap = -1;
    return true;
}

void Machine::exitToShell(uint32_t handler)
{
    deliverSignal(15, handler, 0);
    if (!fault.empty()) { fault = "ExitToShell: " + fault; return; }
    bridge.reset();
    grafReady = windowsReady = false;
    ui = UI::inactive;
    trap = -1;
    yield = true;
}

void Machine::toolbox(Runtime::NewPtr allocatePtr, Runtime::InitManager initManager, Runtime::Toolbox call,
                      FileTree &tree, int pid, bool trace)
{
    auto sp = core->reg(A7);
    auto pc = mem.read32(sp + 2);
    auto op = mem.read16(pc);
    auto d0 = core->reg(D0);
    auto a0 = core->reg(A0);
    int err;
    if (op == 0xa86e && ui == UI::started && initManager)
    {
        auto usp = core->reg(USP);
        auto a5 = mem.read32(0x904);
        uint8_t globals[Runtime::qdSize]{};
        // A nested CODE application supplies its own qdvar. Its thePort
        // need not be adjacent to A5. Neither pointer is a host address.
        auto slot = valid(usp, 4) ? mem.read32(usp) : 0;
        auto base = slot + 4u - Runtime::qdSize;
        if (slot < Runtime::qdSize - 4 || !valid(base, sizeof globals) ||
            !valid(a5, 4) || !initManager(op, globals))
        {
            fault = "invalid hybrid InitGraf context";
            return;
        }
        for (unsigned i = 0; i < sizeof globals; ++i) mem.write8(base + i, globals[i]);
        mem.write32(a5, slot);
        grafReady = true;
        core->set_reg(USP, usp + 4);
        mem.write32(sp + 2, pc + 2);
        if (trace)
            fprintf(stderr, "  InitGraf A5=%08x slot=%08x port=%08x seed=%u row=%u gray=%08x\n",
                    a5, mem.read32(a5), mem.read32(slot), mem.read32(base + 76),
                    mem.read16(base + 84), mem.read32(base + 178));
        trap = -1;
        return;
    }
    uint32_t patch = 0;
    if (op == 0xa93e && menuKey != originalMenuKey && pc != originalMenuKey) patch = menuKey;
    if ((op == 0xa128 || op == 0xa028) && recover != originalRecover && pc != originalRecover)
        patch = recover;
    if (patch)
    {
        // Enter the guest handler with a Pascal return address. Only
        // the UNIX core executes it, even when the code is in a NewPtr.
        auto usp = core->reg(USP);
        if (!valid(usp - 4, 4) || !valid(patch, 2))
        {
            fault = "invalid guest trap patch";
            return;
        }
        mem.write32(usp - 4, pc + 2);
        core->set_reg(USP, usp - 4);
        mem.write32(sp + 2, patch);
        trap = -1;
        return;
    }
    if ((op == 0xa146 || op == 0xa047) && (d0 == 0x13e || d0 == 0x28) && ui == UI::started)
    {
        auto &vector = d0 == 0x13e ? menuKey : recover;
        if (op == 0xa146)
        {
            // A call through the saved vector must not re-enter the patch.
            mem.write16(originalMenuKey, 0xa93e);
            mem.write32(originalRecover, 0xa1284e75); // RecoverHandle; RTS
            core->set_reg(A0, vector);
            err = 0;
        }
        else if (a0 && !(a0 & 1) && valid(a0, 2))
        {
            vector = a0;
            err = 0;
        }
        else err = -50;
        if (trace) fprintf(stderr, "  %s %04x vector=%08x result=%d\n",
                           d0 == 0x13e ? "MenuKey" : "RecoverHandle", op, vector, err);
    }
    else if (op == 0xa032 && ui == UI::started) // FlushEvents, private OS event only
    {
        if (d0 & 0x8000) suspendPending = false;
        err = 0;
    }
    else if (op == 0xa02e) // BlockMove
    {
        auto dest = core->reg(A1);
        if (!valid(a0, d0) || !valid(dest, d0)) err = -50;
        else
        {
            for (uint32_t i = 0; i < d0; ++i)
            {
                uint32_t index = dest > a0 ? d0 - 1 - i : i;
                mem.write8(dest + index, mem.read8(a0 + index));
            }
            err = 0;
        }
    }
    else if ((op == 0xa063 || op == 0xa036) && initManager && ui == UI::started)
    {
        uint8_t unused[Runtime::qdSize]{};
        err = initManager(op, unused) ? 0 : -108;
        mem.write16(0x220, err);
    }
    else if (op == 0xa850 && grafReady) // private InitCursor, Finder owns the displayed cursor
    {
        for (unsigned i = 0; i < 68; ++i)
            mem.write8(0x844 + i, mem.read8(0x8000 - Runtime::qdSize + 94 + i));
        mem.write16(0x8d0, 0);
        mem.write8(0x8cc, 1);
        mem.write32(sp + 2, pc + 2);
        trap = -1;
        return;
    }
    else if (grafReady && (op == 0xa8fe || op == 0xa912 ||
             (windowsReady && (op == 0xa930 || op == 0xa9cc || op == 0xa97b))))
    {
        auto usp = core->reg(USP);
        uint8_t data[Runtime::qdSize]{};
        if (op == 0xa97b && (!valid(usp, 4) || mem.read32(usp)))
        {
            fault = "unsupported InitDialogs resume procedure";
            return;
        }
        if (!initManager(op, data))
        {
            fault = "failed hybrid manager initialization";
            return;
        }
        if (op == 0xa912)
        {
            constexpr uint32_t port = 0x8100; // private, beyond the COFF A5 area
            for (unsigned i = 0; i < Runtime::portSize; ++i) mem.write8(port + i, data[i]);
            mem.write32(0x9de, port); // WMgrPort
            mem.write32(0x7ffc, port); // qd.thePort
            windowsReady = true;
        }
        if (op == 0xa97b) core->set_reg(USP, usp + 4);
        if (trace) fprintf(stderr, "  manager %04x port=%08x\n", op, mem.read32(0x7ffc));
        mem.write32(sp + 2, pc + 2);
        trap = -1;
        return;
    }
    else if (op == 0xa015 && windowsReady && rootOpen && valid(a0, 24) &&
             mem.read32(a0 + 18) == 0 && mem.read16(a0 + 22) == rootWD)
    {
        // PBSetVol reselects the guest's already active root working directory.
        mem.write16(a0 + 4, 5);
        mem.write16(a0 + 6, op);
        mem.write16(a0 + 16, 0);
        err = 0;
    }
    else if (op == 0xa260 && (d0 == 1 || d0 == 7))
        err = workingDirectory(a0, d0, trace);
    else if (op == 0xa01f) // DisposePtr accepts only a live allocation base
    {
        bool owned = pinned.count(a0) || std::any_of(handles.begin(), handles.end(),
            [a0](const auto &entry) { return entry.second == a0; });
        if (a0 && a0 == zone.base && mem.read32(0x118) != zone.base &&
            std::none_of(pinned.begin(), pinned.end(), [&](uint32_t id) {
                return zone.live.count(handles.count(id) ? handles.at(id) : id);
            }))
        {
            // The application switched out of the temporary parsing zone.
            // Its remaining handles and CODE mappings die with that zone.
            for (auto it = handles.begin(); it != handles.end(); )
            {
                auto [h, data] = *it++;
                if (zone.live.count(data)) releaseHandle(h);
            }
            for (auto it = segments.begin(); it != segments.end(); )
                if (!handles.count(it->second.handle)) it = segments.erase(it);
                else ++it;
            for (unsigned offset = 0; offset < zone.size; offset += page)
            {
                mem.unmap(zone.base + offset, page);
                pages.erase(zone.base + offset);
            }
            zone = {};
            err = 0;
        }
        else err = !owned && (zone.live.erase(a0) || blocks.erase(a0)) ? 0 : -110;
        if (blocks.empty()) sharedBytes = 0;
        mem.write16(0x220, err);
        if (trace) fprintf(stderr, "  %08x DisposePtr(%08x) MemErr=%d\n", pc, a0, err);
    }
    else if (op == 0xa11e)
    {
        uint32_t ptr = newPtr(d0, allocatePtr);
        err = ptr ? 0 : -108;
        if (trace) fprintf(stderr, "  %08x NewPtr(%u) -> %08x MemErr=%d\n", pc, d0, ptr, err);
        mem.write16(0x220, err);
        core->set_reg(A0, ptr);
    }
    else
    {
        if (startupTrap(op, pc, pid, trace, tree)) return;
        if (windowsReady && (resourceTrap(op, tree, allocatePtr, initManager, trace) ||
                             (call && call(*this, op, allocatePtr, trace, tree)))) return;
        if (windowsReady && op == 0xa86f && openGuestPort(allocatePtr, initManager, trace))
        {
            core->set_reg(USP, core->reg(USP) + 4);
            mem.write32(sp + 2, pc + 2);
            trap = -1;
            return;
        }
        char message[80];
        snprintf(message, sizeof message, "unsupported Toolbox trap %04x at %08x D0=%08x A0=%08x",
                 op, pc, d0, a0);
        fault = message;
        return;
    }
    // OS trap return tests the result, preserving X. RTE restores the CCR.
    mem.write16(sp, (mem.read16(sp) & ~0xf) | (err < 0 ? 8 : err == 0 ? 4 : 0));
    mem.write32(sp + 2, pc + 2);
    core->set_reg(D0, err);
    trap = -1;
}

void Machine::write(uint32_t addr, uint32_t value, int size)
{
    if (auto p = block(addr, size))
    {
        while (size)
        {
            p[--size] = value;
            value >>= 8;
        }
        return;
    }
    read(addr, size);
}

uint32_t Machine::read(uint32_t addr, int size)
{
    if (auto p = block(addr, size))
    {
        uint32_t value = 0;
        while (size--) value = (value << 8) | *p++;
        return value;
    }
    if (fault.empty())
    {
        char buf[80];
        snprintf(buf, sizeof buf, "unmapped address %08x at pc %08x", addr, core->pc());
        fault = buf;
        core->request_stop();
    }
    return 0;
}

void Machine::slice_end(cpu::Core &c)
{
    // A syscall can arrive on the last instruction of any slice.
    // Charge even a partial slice before testing why we stopped.
    if (--slices == 0 && trap < 0 && fault.empty()) c.request_stop();
}

unsigned Machine::run(unsigned budget)
{
    const unsigned quantum = std::min(budget, 8u);
    slices = quantum;
    core->run();
    return quantum - slices;
}

uint32_t Machine::arg(unsigned index) const
{
    if (!trap) return mem.read32(core->reg(USP) + 4 * (index + 1));
    static constexpr int regs[] = {A0, D1, A1, D2, A2, D3};
    return core->reg(regs[index]);
}

void Machine::result(int32_t value, int32_t second)
{
    uint32_t sp = core->reg(A7);
    bool error = value < 0;
    mem.write16(sp, (mem.read16(sp) & ~1u) | error);
    core->set_reg(D0, error ? 0u - uint32_t(value) : uint32_t(value));
    core->set_reg(D1, second);
    trap = -1;
}
} // namespace aux68k
