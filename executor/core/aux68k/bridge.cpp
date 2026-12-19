// COFF and ROMlib have separate address spaces. The generated Pascal
// adapters pass scalars, checked copies and objects from this process only.
#include "machine.h"
#include "picker.h"
#include <ControlMgr.h>
#include <DialogMgr.h>
#include <DeskMgr.h>
#include <ToolboxEvent.h>
#include <MemoryMgr.h>
#include <MenuMgr.h>
#include <OSUtil.h>
#include <OSEvent.h>
#include <TextEdit.h>
#include <WindowMgr.h>
#include <quickdraw/cquick.h>
#include <rsys/process.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace aux68k
{
using namespace Executor;
using namespace cpu::m68k;

struct Machine::Bridge
{
    Machine &m;
    Runtime::NewPtr alloc;
    bool trace;
    struct Dialog
    {
        DialogPtr ptr;
        uint32_t vis;
        std::vector<uint32_t> items, owned;
    };
    std::map<uint32_t, Dialog> dialogs;
    std::map<uint32_t, ControlHandle> controls;
    std::map<uint32_t, MenuHandle> menus;
    std::map<uint32_t, RgnHandle> regions;
    std::map<uint32_t, TEHandle> texts;
    std::map<uint32_t, uint32_t> textHandles;

    Bridge(Machine &machine, Runtime::NewPtr allocate, bool tracing)
        : m(machine), alloc(allocate), trace(tracing) {}

    ~Bridge()
    {
        if (!process_is_coff()) return;
        for (auto &[h, region] : regions) C_DisposeRgn(region);
        if (savedBar) DisposeHandle(savedBar);
        if (updating) C_EndUpdate(dialogs.at(updating).ptr);
        for (auto &[id, te] : texts) C_TEDispose(te);
        for (auto &[id, dialog] : dialogs) C_DisposeDialog(dialog.ptr);
        for (auto &[id, menu] : menus) C_DisposeMenu(menu);
    }

    template<class T>
    T lookup(const std::map<uint32_t, T> &objects, uint32_t h)
    {
        auto it = objects.find(h);
        return it != objects.end() && m.handles.count(h) && m.mem.read32(h) == m.handles.at(h)
            ? it->second : nullptr;
    }

    bool read(uint32_t p, void *dest, unsigned n)
    {
        if (!m.valid(p, n)) return false;
        for (unsigned i = 0; i < n; ++i) static_cast<uint8_t *>(dest)[i] = m.mem.read8(p + i);
        return true;
    }
    template<class T> bool read(uint32_t p, T &v) { return read(p, &v, sizeof v); }
    bool read(uint32_t p, Str255 &s)
    {
        return m.valid(p, 1) && read(p, s, 1u + m.mem.read8(p));
    }

    void write(uint32_t p, const void *src, unsigned n)
    {
        for (unsigned i = 0; i < n; ++i) m.mem.write8(p + i, static_cast<const uint8_t *>(src)[i]);
    }
    template<class T> void write(uint32_t p, const T &v) { write(p, &v, sizeof v); }
    void write(uint32_t p, const Str255 &s) { write(p, s, 1u + s[0]); }

    void syncControl(uint32_t h, ControlHandle c)
    {
        auto p = m.handles.at(h);
        // Keep owner and nextControl in guest space. Skip CDEF/data/action.
        auto bytes = reinterpret_cast<const uint8_t *>((*c).get());
        write(p + 8, bytes + 8, 16);
        static_assert(offsetof(ControlRecord, contrlRfCon) == 36 && offsetof(ControlRecord, contrlTitle) == 40);
        write(p + 36, bytes + 36, 5u + bytes[40]);
    }

    uint32_t control(uint32_t dp, ControlHandle c)
    {
        if (!c) return 0;
        auto h = m.newHandle(sizeof(ControlRecord), alloc);
        if (!h) return 0;
        controls.emplace(h, c);
        m.pinned.insert(h);
        dialogs.at(dp).owned.push_back(h);
        auto p = m.handles.at(h);
        auto head = dp + offsetof(WindowRecord, controlList);
        m.mem.write32(p, m.mem.read32(head));
        m.mem.write32(head, h);
        m.mem.write32(p + 4, dp);
        m.mem.write32(p + 24, 0);
        m.mem.write32(p + 28, 0);
        m.mem.write32(p + 32, 0);
        syncControl(h, c);
        return h;
    }

    bool doNewDialog(uint32_t storage, uint32_t bounds, uint32_t title, bool visible, int16_t proc,
                     uint32_t behind, bool goAway, int32_t ref, uint32_t list, uint32_t &dp)
    {
        Rect r;
        Str255 s{};
        if (storage || visible || behind != UINT32_MAX || proc != 1 || !read(bounds, r) ||
            !read(title, s) || !m.handles.count(list) || m.pinned.count(list) || dialogs.size() >= 8) return false;
        return openDialog(r, s, goAway, ref, list, dp);
    }

    bool openDialog(const Rect &r, ConstStringPtr s, bool goAway, int32_t ref, uint32_t list, uint32_t &dp)
    {
        auto base = m.handles.at(list), size = m.handleSizes.at(list);
        if (size < 2 || size > 32768 || !m.valid(base, size) || m.mem.read32(list) != base) return false;
        unsigned count = m.mem.read16(base) + 1u;
        if (count > 256) return false;
        std::vector<uint32_t> items;
        unsigned pos = 2;
        for (unsigned i = 0; i < count; ++i)
        {
            if (pos + 14 > size) return false;
            auto p = base + pos;
            auto type = m.mem.read8(p + 12) & 127;
            if (m.mem.read32(p) || (type != 0 && type != 4 && type != 5 && type != 6 &&
                                    type != 8 && type != 16)) return false;
            items.push_back(p);
            pos += 14 + ((m.mem.read8(p + 13) + 1u) & ~1u);
        }
        if (pos > size) return false;
        dp = m.newPtr(sizeof(DialogRecord), alloc);
        if (!dp) return false;
        // ROMlib peeks at a two-byte resource id even for empty items.
        auto copy = NewHandleClear(size + 2);
        if (!copy) return false;
        read(base, *copy, size);
        auto ptr = C_NewDialog(nullptr, &r, s, false, 1, reinterpret_cast<WindowPtr>(-1),
                               goAway, ref, copy);
        if (!ptr) { DisposeHandle(copy); return false; }
        auto &d = dialogs[dp];
        auto vis = m.newHandle(sizeof(Region), alloc);
        d = {ptr, vis, std::move(items), {list, vis}};
        if (!vis) return false;
        m.pinned.insert(vis);
        m.pinned.insert(dp);
        m.pinned.insert(list);
        DialogRecord record{};
        record.window.port = *ptr;
        record.window.port.portBits.baseAddr = nullptr;
        record.window.port.visRgn = record.window.port.clipRgn = nullptr;
        record.window.port.grafProcs = nullptr;
        record.window.windowKind = dialogKind;
        record.window.goAwayFlag = goAway;
        record.window.refCon = ref;
        record.editField = DIALOG_EDIT_FIELD(ptr);
        record.editOpen = DIALOG_EDIT_OPEN(ptr);
        record.aDefItem = 1;
        write(dp, record);
        m.mem.write32(dp + offsetof(GrafPort, visRgn), vis);
        syncWindow(dp);
        m.mem.write32(dp + offsetof(DialogRecord, items), list);
        for (unsigned i = 0; i < count; ++i)
        {
            auto p = d.items[i];
            GUEST<INTEGER> type;
            GUEST<Handle> item;
            Rect rect;
            C_GetDialogItem(ptr, i + 1, &type, &item, &rect);
            if (!item.get())
            {
                if (type & ctrlItem) return false;
                continue;
            }
            uint32_t h;
            if (type & ctrlItem) h = control(dp, reinterpret_cast<ControlHandle>(item.get()));
            else
            {
                unsigned len = m.mem.read8(p + 13);
                h = m.newHandle(std::max(1u, len), alloc);
                if (h)
                {
                    d.owned.push_back(h);
                    m.pinned.insert(h);
                    for (unsigned j = 0; j < len; ++j)
                        m.mem.write8(m.handles.at(h) + j, m.mem.read8(p + 14 + j));
                }
            }
            if (!h) return false;
            m.mem.write32(p, h);
            if (trace && !i && (type & ctrlItem))
            {
                auto data = m.handles.at(h);
                fprintf(stderr, "  First control type=%d titleBytes=%u value=%d\n",
                        int(type), m.mem.read8(data + 40), int16_t(m.mem.read16(data + 18)));
            }
        }
        if (trace) fprintf(stderr, "  NewDialog items=%u bytes=%u dp=%08x visible=%d\n", count, pos, dp, 0);
        return true;
    }

    uint32_t itemAt(uint32_t dp, int16_t n)
    {
        auto it = dialogs.find(dp);
        if (it == dialogs.end() || n < 1 || size_t(n) > it->second.items.size()) return 0;
        return it->second.items[n - 1];
    }

    bool doGetDialogItem(uint32_t dp, int16_t n, uint32_t type, uint32_t out, uint32_t rect)
    {
        auto p = itemAt(dp, n);
        if (!p || !m.valid(type, 2) || !m.valid(out, 4) || !m.valid(rect, 8)) return false;
        GUEST<INTEGER> kind;
        GUEST<Handle> item;
        Rect r;
        C_GetDialogItem(dialogs.at(dp).ptr, n, &kind, &item, &r);
        if ((kind & ctrlItem) &&
            reinterpret_cast<Handle>(lookup(controls, m.mem.read32(p))) != item.get()) return false;
        write(type, kind);
        m.mem.write32(out, m.mem.read32(p));
        write(rect, r);
        return true;
    }

    bool doSetDialogItem(uint32_t dp, int16_t n, int16_t type, uint32_t h, uint32_t rect)
    {
        Rect r;
        auto p = itemAt(dp, n);
        if (!p || !read(rect, r) || (m.mem.read8(p + 12) & (statText | editText))) return false;
        Handle item = nullptr;
        if ((type & 127) >= 4 && (type & 127) <= 7)
        {
            auto c = lookup(controls, h);
            if (!c || (*c)->contrlOwner != dialogs.at(dp).ptr) return false;
            item = reinterpret_cast<Handle>(c);
        }
        else if (type & 127) return false;
        // User-item procedures stay on the UNIX CPU. Never install a COFF
        // callback address in the classic DITL.
        C_SetDialogItem(dialogs.at(dp).ptr, n, type, item, &r);
        m.mem.write32(p, h);
        write(p + 4, r);
        m.mem.write8(p + 12, type);
        return true;
    }

    bool doHiliteControl(uint32_t h, int16_t state)
    {
        auto c = lookup(controls, h);
        if (!c) return false;
        // A custom definition can hilite its label while drawing. Avoid
        // having the placeholder button redraw over the guest's text.
        if (variants.count(h)) (*c)->contrlHilite = state;
        else C_HiliteControl(c, state);
        syncControl(h, c);
        return true;
    }

    bool doNewControl(uint32_t dp, uint32_t bounds, uint32_t title, bool vis, int16_t value,
                      int16_t min, int16_t max, int16_t proc, int32_t ref, uint32_t &out)
    {
        Rect r;
        Str255 s{};
        if (!dialogs.count(dp) || !read(bounds, r) || !read(title, s)) return false;
        auto original = proc;
        // Keep ROMlib's backing object for lifetime and control values.
        // The guest draws the frame definitions via drawCntl.
        if (proc == 0x1010 || proc == 0x1024 || (proc >= 0x1028 && proc <= 0x102a)) proc = 0;
        if (proc < 0 || proc > 2) return false;
        out = control(dp, C_NewControl(dialogs.at(dp).ptr, &r, s, vis, value, min, max, proc, ref));
        if (out && original != proc) variants[out] = original;
        return out != 0;
    }

    bool doDisposeDialog(uint32_t dp)
    {
        if (!dialogs.count(dp) || updating == dp) return false;
        auto &d = dialogs.at(dp);
        if (m.currentPort() == dp && !doSetPort(0x8100)) return false;
        for (auto h : d.owned)
            if (texts.count(h))
            {
                C_TEDispose(texts.at(h));
                texts.erase(h);
                textHandles.erase(h);
            }
        C_DisposeDialog(d.ptr);
        for (auto h : d.owned)
        {
            controls.erase(h);
            variants.erase(h);
            m.releaseHandle(h);
        }
        dialogs.erase(dp);
        if (dialogs.empty())
        {
            for (auto &[id, h] : definitions) m.releaseHandle(h);
            definitions.clear();
        }
        m.pinned.erase(dp);
        m.zone.live.erase(dp);
        m.blocks.erase(dp);
        return true;
    }

    bool doSetPort(uint32_t port)
    {
        auto a5 = m.mem.read32(0x904);
        if (!m.valid(a5, 4) || !m.valid(m.mem.read32(a5), 4) ||
            (!dialogs.count(port) && port != 0x8100)) return false;
        C_SetPort(port == 0x8100 ? LMGetWMgrPort() : dialogs.at(port).ptr);
        m.mem.write32(m.mem.read32(a5), port);
        return true;
    }

    bool doGetPort(uint32_t out)
    {
        if (!m.valid(out, 4) || !m.currentPort()) return false;
        m.mem.write32(out, m.currentPort());
        return true;
    }

    bool doTENew(uint32_t dest, uint32_t view, uint32_t &h)
    {
        Rect d, v;
        auto port = m.currentPort();
        if (!dialogs.count(port) || !read(dest, d) || !read(view, v)) return false;
        auto ptr = dialogs.at(port).ptr;
        ptr->txFont = m.mem.read16(port + offsetof(GrafPort, txFont));
        ptr->txSize = m.mem.read16(port + offsetof(GrafPort, txSize));
        ThePortGuard guard(ptr);
        auto te = C_TENew(&d, &v);
        if (!te) return false;
        TERec copy = **te;
        copy.wordBreak = copy.clikLoop = copy.highHook = copy.caretHook = nullptr;
        copy.hText = nullptr;
        copy.inPort = nullptr;
        copy.recalBack = copy.recalLines = 0;
        h = m.copyHandle(alloc, &copy, sizeof copy, 104 - sizeof copy);
        auto text = h ? m.newHandle(1, alloc) : 0;
        if (!text) { C_TEDispose(te); return false; }
        texts.emplace(h, te);
        textHandles.emplace(h, text);
        for (auto id : {h, text})
        {
            m.pinned.insert(id);
            dialogs.at(port).owned.push_back(id);
        }
        m.mem.write32(m.handles.at(h) + offsetof(TERec, hText), text);
        m.mem.write32(m.handles.at(h) + offsetof(TERec, inPort), port);
        return true;
    }

    bool doNewMenu(int16_t id, uint32_t title, uint32_t &h)
    {
        Str255 s{};
        if (!read(title, s)) return false;
        auto menu = C_NewMenu(id, s);
        if (!menu) return false;
        h = m.newHandle(sizeof(MenuInfo), alloc);
        if (!h) { C_DisposeMenu(menu); return false; }
        menus.emplace(h, menu);
        // Only the header snapshot lives in the disposable guest zone.
        auto p = m.handles.at(h);
        m.mem.write32(p + 2, 0);
        m.mem.write16(p, id);
        m.mem.write32(p + 6, 0);
        m.mem.write32(p + 10, UINT32_MAX);
        write(p + 14, s);
        return true;
    }

    // Run Pascal callbacks on the UNIX CPU between UpdateDialog and
    // EndUpdate. A private return trap lets the scheduler keep its normal
    // slice bounds, including while the guest calls more Toolbox routines.
    struct Draw
    {
        uint32_t code, object;
        uint16_t number;
        bool definition;
    };
    static constexpr uint16_t callbackReturn = 0xafff;
    static constexpr uint32_t returnPC = 0x8230;
    std::vector<Draw> draws;
    size_t nextDraw = 0;
    // D0–D7 and A0–A6. USP and the exception frame are saved separately.
    uint32_t registers[cpu::m68k::A7]{};
    uint32_t resumePC = 0, resumeSP = 0;
    uint16_t resumeSR = 0;
    std::map<uint16_t, uint32_t> definitions;
    std::map<uint32_t, uint16_t> variants;

    void saveRegisters(uint32_t sp)
    {
        resumeSR = m.mem.read16(sp);
        for (int i = 0; i < cpu::m68k::A7; ++i) registers[i] = m.core->reg(i);
    }

    void restoreRegisters(uint32_t sp)
    {
        for (int i = 0; i < cpu::m68k::A7; ++i) m.core->set_reg(i, registers[i]);
        m.mem.write16(sp, resumeSR);
    }

    bool nextCallback()
    {
        auto sp = m.core->reg(A7);
        if (!nextDraw)
        {
            resumeSP = m.core->reg(USP);
            resumePC = m.mem.read32(sp + 2);
            saveRegisters(sp);
        }
        else
        {
            auto expected = resumeSP - (draws[nextDraw - 1].definition ? 4 : 0);
            if (m.core->reg(USP) != expected) return false;
            restoreRegisters(sp);
        }
        if (nextDraw == draws.size())
        {
            draws.clear();
            nextDraw = 0;
            m.core->set_reg(USP, resumeSP);
            m.mem.write32(sp + 2, resumePC);
        }
        else
        {
            auto draw = draws[nextDraw++];
            unsigned bytes = draw.definition ? 20 : 10;
            auto frame = resumeSP - bytes;
            if (!m.valid(frame, bytes) || !m.valid(draw.code, 2) || (draw.code & 1)) return false;
            m.mem.write16(returnPC, callbackReturn);
            m.mem.write32(frame, returnPC);
            if (draw.definition)
            {
                m.mem.write32(frame + 4, 0); // draw the whole control
                m.mem.write16(frame + 8, drawCntl);
                m.mem.write32(frame + 10, draw.object);
                m.mem.write16(frame + 14, draw.number);
                m.mem.write32(frame + 16, 0); // long result
            }
            else
            {
                m.mem.write16(frame + 4, draw.number);
                m.mem.write32(frame + 6, draw.object);
            }
            m.core->set_reg(USP, frame);
            m.mem.write32(sp + 2, draw.code);
            if (trace) fprintf(stderr, "  callback %s %u target=%08x\n",
                               draw.definition ? "CDEF" : "userItem", draw.number, draw.code);
        }
        m.trap = -1;
        return true;
    }

    bool doTESetText(uint32_t src, int32_t length, uint32_t h)
    {
        auto te = lookup(texts, h);
        if (!te || length < 0 || length > 32767 || !m.valid(src, length)) return false;
        std::vector<char> data(length + 1);
        read(src, data.data(), length);
        C_TESetText(data.data(), length, te);
        if (trace) fprintf(stderr, "  TESetText h=%08x bytes=%d\n", h, length);
        return (*te)->teLength == length && syncText(h, te);
    }

    // Commando reads the edited bytes and GetHandleSize directly.
    bool syncText(uint32_t h, TEHandle te)
    {
        int length = (*te)->teLength;
        auto p = m.handles.at(h);
        auto text = textHandles.at(h);
        // An empty logical handle retains a byte of backing storage.
        if (length < 0 || (length && m.resizeHandle(text, length, alloc))) return false;
        m.handleSizes[text] = length;
        if (length) write(m.handles.at(text), *(*te)->hText, length);
        m.mem.write16(p + offsetof(TERec, teLength), length);
        write(p + offsetof(TERec, selStart), &(*te)->selStart, 6);
        return true;
    }

    bool doNewRgn(uint32_t &h)
    {
        auto region = C_NewRgn();
        if (!region) return false;
        h = m.copyHandle(alloc, *region, sizeof(Region));
        if (!h) { C_DisposeRgn(region); return false; }
        m.pinned.insert(h);
        regions.emplace(h, region);
        return true;
    }

    bool syncRegion(uint32_t h, RgnHandle region)
    {
        int length = (*region)->rgnSize;
        if (length < int(sizeof(Region)) || length > GetHandleSize(reinterpret_cast<Handle>(region)) ||
            m.resizeHandle(h, length, alloc)) return false;
        write(m.handles.at(h), *region, length);
        return true;
    }

    bool doDisposeRgn(uint32_t h)
    {
        auto region = lookup(regions, h);
        if (!region) return false;
        C_DisposeRgn(region);
        regions.erase(h);
        m.releaseHandle(h);
        return true;
    }

    bool drawingText(uint32_t src, int32_t length, std::vector<char> &data)
    {
        auto port = m.currentPort();
        if (!dialogs.count(port) || length < 0 || length > 32767) return false;
        data.resize(length + 1);
        if (!read(src, data.data(), length)) return false;
        C_TextFont(m.mem.read16(port + offsetof(GrafPort, txFont)));
        C_TextSize(m.mem.read16(port + offsetof(GrafPort, txSize)));
        return true;
    }

    bool doDrawText(uint32_t src, int16_t offset, int16_t length)
    {
        std::vector<char> data;
        if (offset < 0 || src > UINT32_MAX - offset || !drawingText(src + offset, length, data)) return false;
        C_DrawText(data.data(), 0, length);
        return true;
    }

    bool doTETextBox(uint32_t src, int32_t length, uint32_t bounds, int16_t just)
    {
        Rect r;
        std::vector<char> data;
        if (!read(bounds, r) || !drawingText(src, length, data)) return false;
        C_TETextBox(data.data(), length, &r, just);
        return true;
    }

    static Point point(uint32_t value)
    {
        return Point{int16_t(value >> 16), int16_t(value)};
    }

    bool doFindWindow(uint32_t where, uint32_t window, uint32_t &part)
    {
        if (!m.valid(window, 4)) return false;
        GUEST<WindowPtr> w{};
        part = C_FindWindow(point(where), &w);
        auto id = guestWindow(w.get());
        if (w.get() && !id) part = inDesk;
        m.mem.write32(window, id);
        return true;
    }

    bool doFindDialogItem(uint32_t id, uint32_t where, uint32_t &out)
    {
        if (!dialogs.count(id)) return false;
        out = C_FindDialogItem(dialogs.at(id).ptr, point(where));
        return true;
    }

    // Track standard push buttons, checkboxes and radios across host
    // turns. Never spin in ROMlib TrackControl waiting for browser input.
    ControlHandle tracking = nullptr;
    int16_t trackingItem = 0;
    bool selectMouse(EventRecord &event, uint32_t dialog, uint32_t item, uint32_t &out)
    {
        auto ptr = C_FrontWindow();
        auto id = guestWindow(ptr);
        if (!id || !ROMlib_process_is_front()) return false;
        ThePortGuard guard(ptr);
        if (!tracking)
        {
            GUEST<Point> local = event.where;
            C_GlobalToLocal(&local);
            auto n = C_FindDialogItem(ptr, local.get()) + 1;
            auto p = itemAt(id, n);
            m.mem.write32(dialog, id);
            m.mem.write16(item, -1);
            if (!p || !(m.mem.read8(p + 12) & ctrlItem)) return true;
            auto h = m.mem.read32(p);
            auto c = lookup(controls, h);
            if (!c || variants.count(h) || (*c)->contrlOwner != ptr ||
                (m.mem.read8(p + 12) & itemDisable) || (*c)->contrlHilite == 255 ||
                !C_TestControl(c, local.get())) return true;
            tracking = c;
            trackingItem = n;
        }
        EventRecord release{};
        bool up = GetOSEvent(mUpMask, &release);
        GUEST<Point> pos;
        if (up)
        {
            pos = release.where;
            C_GlobalToLocal(&pos);
        }
        else C_GetMouse(&pos);
        int16_t part = C_TestControl(tracking, pos.get());
        C_HiliteControl(tracking, up ? 0 : part);
        if (!up)
        {
            retry = m.yield = true;
            return true;
        }
        if (part)
        {
            m.mem.write16(item, trackingItem);
            out = 1;
        }
        if (trace) fprintf(stderr, "  DialogSelect item=%d part=%d\n", trackingItem, part);
        tracking = nullptr;
        return true;
    }

    uint32_t updating = 0;

    uint32_t guestWindow(WindowPtr ptr) const
    {
        for (auto &[id, d] : dialogs)
            if (d.ptr == ptr) return id;
        return 0;
    }

    void syncWindow(uint32_t id)
    {
        auto &d = dialogs.at(id);
        auto w = reinterpret_cast<WindowPeek>(d.ptr);
        m.mem.write8(id + offsetof(WindowRecord, visible), w->visible);
        m.mem.write8(id + offsetof(WindowRecord, hilited), w->hilited);
        // Guest code passes the port's visRgn back to UpdateDialog.
        // Keep the full clipping region on the Mac side.
        auto p = m.handles.at(d.vis);
        m.mem.write16(p, sizeof(Region));
        write(p + 2, (*d.ptr->visRgn)->rgnBBox);
    }

    bool doShowWindow(uint32_t id)
    {
        if (!dialogs.count(id)) return false;
        if (!ROMlib_process_is_front())
        {
            process_coff_request_front();
            retry = true;
            m.yield = true;
            return true;
        }
        // Commando takes over dispatch by changing dialogKind to a
        // private application window kind before showing the window.
        auto kind = int16_t(m.mem.read16(id + offsetof(WindowRecord, windowKind)));
        if (kind < 0) return false;
        reinterpret_cast<WindowPeek>(dialogs.at(id).ptr)->windowKind = kind;
        C_ShowWindow(dialogs.at(id).ptr);
        syncWindow(id);
        if (trace) fprintf(stderr, "  ShowWindow dp=%08x front=%08x\n", id, guestWindow(C_FrontWindow()));
        return true;
    }

    bool doHideWindow(uint32_t id)
    {
        if (!dialogs.count(id) || updating) return false;
        C_HideWindow(dialogs.at(id).ptr);
        syncWindow(id);
        return true;
    }

    bool doFrontWindow(uint32_t &out)
    {
        auto w = C_FrontWindow();
        out = guestWindow(w);
        return !w || out;
    }

    bool doBeginUpdate(uint32_t id)
    {
        if (updating || !dialogs.count(id)) return false;
        C_BeginUpdate(dialogs.at(id).ptr);
        updating = id;
        syncWindow(id);
        return true;
    }

    bool doUpdateDialog(uint32_t id, uint32_t region)
    {
        if (!id || updating != id) return false;
        auto &d = dialogs.at(id);
        if (region != d.vis) return false;
        if (!draws.empty() || m.currentPort() != id) return false;
        std::vector<ControlHandle> hidden;
        for (auto p : d.items)
        {
            auto h = m.mem.read32(p);
            if (!variants.count(h)) continue;
            auto c = lookup(controls, h);
            if (!c || (*c)->contrlOwner != d.ptr || !(*c)->contrlVis) continue;
            auto proc = variants.at(h);
            auto &definition = definitions[proc >> 4];
            if (!definition)
            {
                definition = m.loadResource(0x43444546, proc >> 4, alloc); // CDEF
                if (!definition) return false;
                m.pinned.insert(definition);
            }
            hidden.push_back(c);
            if (C_RectInRgn(&(*c)->contrlRect, d.ptr->visRgn))
                draws.push_back({m.handles.at(definition), h, uint16_t(proc & 15), true});
        }
        // Only the real control definition should paint these items.
        // Keep ROMlib responsible for ordinary controls and text.
        for (auto c : hidden) (*c)->contrlVis = 0;
        C_UpdateDialog(d.ptr, d.ptr->visRgn);
        for (auto c : hidden) (*c)->contrlVis = 255;
        for (unsigned i = 0; i < d.items.size(); ++i)
        {
            auto p = d.items[i], addr = m.mem.read32(p);
            Rect r;
            if (addr && !(m.mem.read8(p + 12) & 127) && read(p + 4, r) &&
                C_RectInRgn(&r, d.ptr->visRgn))
                draws.push_back({addr, id, uint16_t(i + 1), false});
        }
        if (trace) fprintf(stderr, "  UpdateDialog dp=%08x vis=%08x\n", id, region);
        return true;
    }

    bool doEndUpdate(uint32_t id)
    {
        if (!id || updating != id) return false;
        C_EndUpdate(dialogs.at(id).ptr);
        updating = 0;
        syncWindow(id);
        return true;
    }

    bool waiting = false;
    uint32_t deadline = 0;

    bool beforeDeadline(uint32_t now, uint32_t ticks)
    {
        if (!waiting) deadline = now + std::min(ticks, uint32_t(INT32_MAX));
        waiting = int32_t(now - deadline) < 0;
        if (waiting) m.yield = true;
        return waiting;
    }

    bool doWaitNextEvent(int16_t mask, uint32_t dest, int32_t sleep, uint32_t mouse, uint32_t &out)
    {
        if (mouse || updating || !m.valid(dest, sizeof(EventRecord))) return false;
        EventRecord event{};
        out = ROMlib_coff_event(mask, &event);
        if (event.what == activateEvt || event.what == updateEvt)
        {
            auto id = guestWindow(guest_cast<WindowPtr>(event.message));
            if (!id) return false;
            event.message = id;
            if (trace) fprintf(stderr, "  WNE what=%d dp=%08x\n", int(event.what), id);
        }
        else if (event.what != nullEvent && event.what != keyDown &&
                 event.what != keyUp && event.what != autoKey &&
                 event.what != mouseDown && event.what != mouseUp) return false;
        if (trace && event.what == keyDown)
            fprintf(stderr, "  WNE key=%08x modifiers=%04x\n", uint32_t(event.message), uint16_t(event.modifiers));
        // Keep the Pascal frame intact while asleep. Each host turn
        // checks for pending activation or redraw before the timeout.
        if (!out) m.yield = true; // zero-sleep polling still ends this turn
        if (!out && sleep && beforeDeadline(C_TickCount(), sleep))
        {
            retry = true;
            return true;
        }
        waiting = false;
        write(dest, event);
        return true;
    }

    bool readEvent(uint32_t address, EventRecord &event)
    {
        if (!read(address, event)) return false;
        if (event.what == activateEvt || event.what == updateEvt)
        {
            auto it = dialogs.find(event.message);
            if (it == dialogs.end()) return false;
            event.message = guest_cast<LONGINT>(it->second.ptr);
        }
        else if (event.what != nullEvent && event.what != keyDown &&
                 event.what != keyUp && event.what != autoKey &&
                 event.what != mouseDown && event.what != mouseUp) return false;
        return true;
    }

    bool doDialogSelect(uint32_t address, uint32_t dialog, uint32_t item, uint32_t &out)
    {
        EventRecord event;
        if (!readEvent(address, event) || !m.valid(dialog, 4) || !m.valid(item, 2)) return false;
        if (event.what == mouseDown) return selectMouse(event, dialog, item, out);
        GUEST<DialogPtr> dp{};
        GUEST<INTEGER> hit{};
        out = C_DialogSelect(&event, &dp, &hit);
        m.mem.write32(dialog, guestWindow(dp.get()));
        write(item, hit);
        return true;
    }

    bool doIsDialogEvent(uint32_t address, uint32_t &out)
    {
        EventRecord event;
        if (!readEvent(address, event)) return false;
        out = C_IsDialogEvent(&event);
        return true;
    }

    Handle savedBar = nullptr;
    uint32_t savedMenu = 0;

    bool doGetMenuBar(uint32_t &bar)
    {
        if (savedBar) return false;
        savedBar = C_GetMenuBar();
        if (!savedBar || GetHandleSize(savedBar) != 12 || (*savedBar)[0] || (*savedBar)[1]) return false;
        savedMenu = bar = m.copyHandle(alloc, *savedBar, 12);
        if (trace) fprintf(stderr, "  GetMenuBar handle=%08x\n", bar);
        return bar != 0;
    }

    bool doSetMenuBar(uint32_t bar)
    {
        // Only restore an unchanged snapshot. Never install guest handles.
        uint8_t bytes[12];
        if (!savedBar || bar != savedMenu || !m.handles.count(bar) || m.handleSizes.at(bar) != 12 ||
            !read(m.handles.at(bar), bytes) || memcmp(bytes, *savedBar, 12)) return false;
        C_SetMenuBar(savedBar);
        return true;
    }

    bool doGetKeys(uint32_t dest)
    {
        uint8_t keys[16]{};
        if (!m.valid(dest, sizeof keys)) return false;
        if (ROMlib_process_is_front()) C_GetKeys(keys);
        write(dest, keys);
        return true;
    }

    bool doDrawMenuBar()
    {
        if (ROMlib_process_is_front()) C_DrawMenuBar();
        return true;
    }

    Picker picker;

    // Commando CODE 4's getManyFiles hook maintains a linked FileRec list
    // alongside SFReply. Its free routine expects its own malloc headers.
    // Call the guest's allocator via the jump table for each owned object.
    bool allocateSelection(FileTree &tree)
    {
        auto sp = m.core->reg(A7);
        if (picker.allocating)
        {
            if (m.core->reg(USP) != resumeSP - 4) return false;
            auto ptr = m.core->reg(cpu::m68k::D0);
            if (!ptr) return false;
            picker.pointers.push_back(ptr);
            restoreRegisters(sp);
        }
        else
        {
            picker.allocating = true;
            resumeSP = m.core->reg(USP);
            saveRegisters(sp);
        }
        auto a5 = m.core->reg(cpu::m68k::A5);
        auto count = picker.pointers.size();
        if (count < 4 * picker.selected.size())
        {
            auto &path = picker.selected[count / 4];
            unsigned size = count % 4 == 0 ? 22 : path.size() + 1;
            m.mem.write16(returnPC + 2, callbackReturn);
            m.mem.write32(resumeSP - 8, returnPC + 2);
            m.mem.write32(resumeSP - 4, size);
            m.core->set_reg(USP, resumeSP - 8);
            m.mem.write32(sp + 2, a5 + 0x29a);
            m.trap = -1;
            return true;
        }
        auto &ptr = picker.pointers;
        uint32_t tail = a5 - 4222;
        for (size_t i = 0; i < picker.selected.size(); ++i)
        {
            auto &path = picker.selected[i];
            auto name = path.substr(path.rfind('/') + 1);
            auto node = ptr[4 * i], leaf = ptr[4 * i + 1];
            auto absolute = ptr[4 * i + 2], display = ptr[4 * i + 3];
            if (!m.valid(node, 22) || !m.valid(leaf, name.size() + 1) ||
                !m.valid(absolute, path.size() + 1) || !m.valid(display, path.size() + 1)) return false;
            m.mem.write8(leaf, name.size());
            write(leaf + 1, name.data(), name.size());
            write(absolute, path.c_str(), path.size() + 1);
            write(display, path.c_str(), path.size() + 1);
            auto dir = path.substr(0, path.rfind('/'));
            m.mem.write32(node, dir.empty() ? 2 : tree.ino(dir));
            m.mem.write16(node + 4, -1);
            m.mem.write32(node + 6, leaf);
            m.mem.write32(node + 10, absolute);
            m.mem.write32(node + 14, display);
            m.mem.write32(tail, node);
            tail = node + 18;
        }
        m.mem.write32(tail, 0);
        m.mem.write32(a5 - 4100, tail);
        const auto &last = picker.selected.back();
        auto name = last.substr(last.rfind('/') + 1);
        auto reply = a5 - 3982;
        m.mem.write8(reply, 1);
        m.mem.write32(reply + 2, 0x54455854);
        m.mem.write16(reply + 6, rootWD);
        m.mem.write8(reply + 10, name.size());
        write(reply + 11, name.data(), name.size());
        return finishPicker();
    }

    bool finishPicker()
    {
        auto usp = m.core->reg(USP);
        if (picker.allocating) usp = resumeSP;
        auto target = m.mem.read32(usp);
        if (trace) fprintf(stderr, "  Pack3 files=%zu return=%08x\n", picker.pointers.size() / 4, target);
        picker = {};
        m.mem.write32(m.core->reg(A7) + 2, target);
        m.core->set_reg(USP, usp + 38); // auto-pop return, selector and SFPGetFile args
        m.trap = -1;
        return true;
    }

    bool pickFiles(FileTree &tree)
    {
        auto usp = m.core->reg(USP), a5 = m.core->reg(cpu::m68k::A5);
        if (!picker.dialog)
        {
            // Restrict private layout assumptions to the measured Commando
            // dialog and its three hook slots. Other Pack3 calls stay visible.
            if (picker.allocating || !ROMlib_process_is_front() || !m.valid(usp - 8, 46) || !m.valid(a5 - 4222, 4222 + 1464) || updating ||
                m.mem.read16(usp + 4) != 4 || m.mem.read16(usp + 10) != 4000 ||
                m.mem.read16(usp + 24) != 0xffff ||
                m.mem.read32(usp + 6) != a5 + 1450 || m.mem.read32(usp + 12) != a5 - 3982 ||
                m.mem.read32(usp + 16) != a5 + 1442 || m.mem.read32(usp + 26) != a5 + 1458 ||
                !m.valid(m.mem.read32(usp), 2)) return false;
            // Reopen with the previous list from the caller's FileRec**.
            auto owner = m.mem.read32(a5 - 4096);
            if (!m.valid(owner, 4)) return false;
            for (auto node = m.mem.read32(owner); node; node = m.mem.read32(node + 18))
            {
                if (!m.valid(node, 22) || picker.selected.size() >= 128) return false;
                auto path = m.mem.read32(node + 10);
                std::string name;
                while (name.size() < 256 && m.valid(path, 1) && m.mem.read8(path))
                    name += char(m.mem.read8(path++));
                if (!tree.fs.count(name) || name.size() > 255) return false;
                picker.selected.push_back(name);
            }
            auto list = m.loadResource(0x4449544c, 4000, alloc);
            if (!list) return false;
            auto pos = point(m.mem.read32(usp + 34));
            Rect bounds{};
            C_SetRect(&bounds, pos.h, pos.v, pos.h + 352, pos.v + 298);
            Str255 title{};
            if (!openDialog(bounds, title, false, 0, list, picker.dialog) ||
                dialogs.at(picker.dialog).items.size() != 18 ||
                !picker.setup(dialogs.at(picker.dialog).ptr, tree)) return false;
            if (trace) fprintf(stderr, "  Pack3 SFPGetFile dialog=4000 origin=%d,%d\n", pos.h, pos.v);
        }
        auto result = picker.poll(dialogs.at(picker.dialog).ptr, tree);
        if (result == Picker::wait)
        {
            m.yield = true;
            return true;
        }
        if (!doDisposeDialog(picker.dialog)) return false;
        picker.dialog = 0;
        for (int i = 0; i < 74; ++i) m.mem.write8(a5 - 3982 + i, 0);
        m.mem.write32(a5 - 4222, 0);
        if (result == Picker::cancel) return finishPicker();
        return allocateSelection(tree);
    }

    bool retry = false;

    bool dispatch(uint16_t op, FileTree &tree)
    {
        if (op == 0xadea) return pickFiles(tree);
        if (op == callbackReturn && m.mem.read32(m.core->reg(A7) + 2) == returnPC + 2 && picker.allocating)
            return allocateSelection(tree);
        if (op == callbackReturn && m.mem.read32(m.core->reg(A7) + 2) == returnPC && nextDraw)
            return nextCallback();
        retry = false;
        auto usp = m.core->reg(USP);
        auto finish = [&](unsigned pop) {
            if (retry) return true;
            m.core->set_reg(USP, usp + pop);
            auto pc = m.core->reg(A7) + 2;
            m.mem.write32(pc, m.mem.read32(pc) + 2);
            if (!draws.empty() && !nextDraw) return nextCallback();
            m.trap = -1;
            return true;
        };
        if (op == 0xa03b) // Delay, A0 ticks in and D0 final tick out
        {
            auto now = C_TickCount();
            if (beforeDeadline(now, m.core->reg(cpu::m68k::A0))) return true;
            m.core->set_reg(cpu::m68k::D0, now);
            return finish(0);
        }
        // EqualString uses register lengths and two unprefixed strings.
        if (op == 0xa03c || op == 0xa23c || op == 0xa43c || op == 0xa63c)
        {
            auto lengths = m.core->reg(cpu::m68k::D0);
            if (lengths & 0x80008000) return false;
            std::vector<uint8_t> left(lengths >> 16), right(lengths & 0xffff);
            if (!read(m.core->reg(cpu::m68k::A0), left.data(), left.size()) ||
                !read(m.core->reg(cpu::m68k::A1), right.data(), right.size())) return false;
            bool different = ROMlib_RelString(left.data(), right.data(), op & 0x400 ? 1 : 0,
                                               !(op & 0x200), lengths) != 0;
            if (trace) fprintf(stderr, "  EqualString lengths=%08x result=%d\n", lengths, different);
            m.core->set_reg(cpu::m68k::D0, different);
            auto sp = m.core->reg(A7);
            m.mem.write16(sp, (m.mem.read16(sp) & ~15) | (different ? 0 : 4));
            return finish(0);
        }
        switch (op)
        {
#include "pascal.inc"
            default: return false;
        }
    }
};

bool Runtime::macToolbox(Machine &m, uint16_t op, NewPtr alloc, bool trace, FileTree &tree)
{
    if (!process_is_coff()) return false;
    if (!m.bridge) m.bridge = std::make_shared<Machine::Bridge>(m, alloc, trace);
    return m.bridge->dispatch(op, tree);
}
} // namespace aux68k
