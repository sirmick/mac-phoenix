// COFF and ROMlib have separate address spaces. The generated Pascal
// adapters pass scalars, checked copies and objects from this process only.
#include "machine.h"
#include "picker.h"
#include "terminal_tool.h"
#include <CommTool.h>
#include <ControlMgr.h>
#include <DialogMgr.h>
#include <FontMgr.h>
#include <DeskMgr.h>
#include <ToolboxEvent.h>
#include <ToolboxUtil.h>
#include <MemoryMgr.h>
#include <MenuMgr.h>
#include <Iconutil.h>
#include <menu/menu.h>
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
    std::map<uint32_t, WindowPtr> windows;
    std::map<uint32_t, uint32_t> windowVis;
    std::map<uint32_t, ControlHandle> controls;
    std::map<uint32_t, MenuHandle> menus;
    std::map<int16_t, MenuHandle> barMenus;
    std::map<uint32_t, RgnHandle> regions;
    std::map<uint32_t, TEHandle> texts;
    std::map<uint32_t, uint32_t> textHandles;

    Bridge(Machine &machine, Runtime::NewPtr allocate, bool tracing)
        : m(machine), alloc(allocate), trace(tracing) {}

    GrafPtr scratch = nullptr;

    ~Bridge()
    {
        if (!process_is_coff()) return;
        if (popup) doDeleteMenu((*popup)->menuID);
        for (auto [id, menu] : barMenus)
            if (C_GetMenuHandle(id) == menu) C_DeleteMenu(id);
        if (scratch)
        {
            if (qdGlobals().thePort == scratch) C_SetPort(LMGetWMgrPort());
            C_ClosePort(scratch);
            DisposePtr(reinterpret_cast<Ptr>(scratch));
        }
        for (auto &[h, region] : regions) C_DisposeRgn(region);
        if (savedBar) DisposeHandle(savedBar);
        if (updating) C_EndUpdate(window(updating));
        for (auto &[id, te] : texts) C_TEDispose(te);
        for (auto &[id, dialog] : dialogs) C_DisposeDialog(dialog.ptr);
        for (auto &[id, ptr] : windows) C_DisposeWindow(ptr);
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
    bool read(uint32_t p, DateTimeRec &d)
    {
        // ROMlib indexes its cumulative month table with month - 1.
        return read(p, &d, sizeof d) && d.month >= 1 && d.month <= 12;
    }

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

    // The Q800 sizes guest records through the last Pascal title byte.
    // ROMlib keeps its full ControlRecord. Grow the copy behind the same master.
    static unsigned controlSize(ControlHandle c)
    {
        return offsetof(ControlRecord, contrlTitle) + 1 + (*c)->contrlTitle[0];
    }

    bool syncControl(uint32_t h, ControlHandle c)
    {
        auto size = controlSize(c);
        if (size > m.handleSizes.at(h) && m.resizeHandle(h, size, alloc)) return false;
        auto p = m.handles.at(h);
        // Keep owner and nextControl in guest space. Skip CDEF/data/action.
        auto bytes = reinterpret_cast<const uint8_t *>((*c).get());
        write(p + 8, bytes + 8, 16);
        static_assert(offsetof(ControlRecord, contrlRfCon) == 36 && offsetof(ControlRecord, contrlTitle) == 40);
        write(p + 36, bytes + 36, size - 36);
        return true;
    }

    uint32_t control(uint32_t dp, ControlHandle c)
    {
        if (!c) return 0;
        auto h = m.newHandle(controlSize(c), alloc);
        if (!h) return 0;
        controls.emplace(h, c);
        m.pinned.insert(h);
        if (dialogs.count(dp)) dialogs.at(dp).owned.push_back(h);
        auto p = m.handles.at(h);
        auto head = dp + offsetof(WindowRecord, controlList);
        m.mem.write32(p, m.mem.read32(head));
        m.mem.write32(head, h);
        m.mem.write32(p + 4, dp);
        m.mem.write32(p + 24, 0);
        m.mem.write32(p + 28, 0);
        m.mem.write32(p + 32, 0);
        return syncControl(h, c) ? h : 0;
    }

    bool doGetString(int16_t id, uint32_t &out)
    {
        auto [h, size] = m.getResource(0x53545220, id, alloc, false); // STR
        m.mem.write16(0xa60, !size ? -192 : h ? 0 : -108);
        if (h && (m.mem.read32(h) != m.handles.at(h) || !m.handleSizes.at(h) ||
                  m.mem.read8(m.handles.at(h)) >= m.handleSizes.at(h))) return false;
        out = h;
        return true;
    }

    bool doDetachResource(uint32_t h)
    {
        // Detach keeps the master and its data alive. A later lookup must
        // fetch a fresh copy, even when it uses the other lookup convention.
        if (m.handles.count(h) && !m.pinned.count(h) && m.mem.read32(h) == m.handles.at(h))
            for (auto &[ref, file] : m.resourceFiles)
                for (auto &[entry, loaded] : file.loaded)
                    if (loaded == h)
                    {
                        loaded = 0;
                        m.mem.write16(0xa60, 0);
                        return true;
                    }
        m.mem.write16(0xa60, -192);
        return true;
    }

    WindowPtr window(uint32_t id) const
    {
        if (auto it = dialogs.find(id); it != dialogs.end()) return it->second.ptr;
        auto it = windows.find(id);
        return it == windows.end() ? nullptr : it->second;
    }

    bool doCloseWindow(uint32_t id)
    {
        if (!windows.count(id) || updating == id) return false;
        auto ptr = windows.at(id);
        uint32_t link = 0x9d6;
        for (size_t i = 0; m.mem.read32(link) != id; ++i)
        {
            auto prev = m.mem.read32(link);
            if (i >= windows.size() || !windows.count(prev)) return false;
            link = prev + offsetof(WindowRecord, nextWindow);
        }
        if (m.currentPort() == id && !doSetPort(0x8100)) return false;
        m.mem.write32(link, m.mem.read32(id + offsetof(WindowRecord, nextWindow)));
        for (auto it = controls.begin(); it != controls.end(); )
        {
            if ((*it->second)->contrlOwner != ptr) { ++it; continue; }
            m.releaseHandle(it->first);
            variants.erase(it->first);
            it = controls.erase(it);
        }
        // Only the ROMlib copy was allocated by NewWindow. The guest
        // retains its own (possibly embedded) record after CloseWindow.
        C_DisposeWindow(ptr);
        windows.erase(id);
        m.releaseHandle(windowVis.at(id));
        windowVis.erase(id);
        m.pinned.erase(std::prev(m.blocks.upper_bound(id))->first);
        return true;
    }

    bool doNewWindow(uint32_t storage, uint32_t bounds, uint32_t title, bool visible,
                     int16_t proc, uint32_t behind, bool goAway, int32_t ref, uint32_t &id)
    {
        Rect r;
        Str255 name{};
        if (visible || proc != 8 || behind != UINT32_MAX || windows.size() >= 8 ||
            !read(bounds, r) || !read(title, name) || r.left >= r.right || r.top >= r.bottom) return false;
        // A COFF WindowRecord can be embedded in a larger guest allocation.
        // ROMlib always allocates its own record in the Mac partition.
        id = storage ? storage : m.newPtr(sizeof(WindowRecord), alloc);
        if (!id || window(id) || !m.block(id, sizeof(WindowRecord))) return false;
        auto base = std::prev(m.blocks.upper_bound(id))->first;
        if (m.pinned.count(base) || std::any_of(m.handles.begin(), m.handles.end(),
                [base](const auto &entry) { return entry.second == base; })) return false;
        auto ptr = C_NewWindow(nullptr, &r, name, false, proc, reinterpret_cast<WindowPtr>(-1), goAway, ref);
        if (!ptr) return false;
        auto vis = m.newHandle(sizeof(Region), alloc);
        if (!vis) { C_DisposeWindow(ptr); return false; }
        windows.emplace(id, ptr);
        windowVis.emplace(id, vis);
        m.pinned.insert(vis);
        m.pinned.insert(base);
        WindowRecord record{};
        record.windowKind = userKind;
        record.goAwayFlag = goAway;
        record.refCon = ref;
        record.port = *ptr;
        record.port.portBits.baseAddr = nullptr;
        record.port.visRgn = record.port.clipRgn = nullptr;
        record.port.picSave = record.port.rgnSave = record.port.polySave = nullptr;
        record.port.grafProcs = nullptr;
        write(id, record);
        // CommandShell walks the guest WindowList to service ready PTYs.
        m.mem.write32(id + offsetof(WindowRecord, nextWindow), m.mem.read32(0x9d6));
        m.mem.write32(0x9d6, id);
        m.mem.write32(id + offsetof(GrafPort, visRgn), vis);
        syncWindow(id);
        if (trace) fprintf(stderr, "  NewWindow id=%08x storage=%08x ref=%08x\n", id, storage, unsigned(ref));
        return true;
    }

    bool doSetOrigin(int16_t h, int16_t v)
    {
        auto id = m.currentPort();
        if (!windows.count(id) || qdGlobals().thePort != window(id)) return false;
        C_SetOrigin(h, v);
        syncWindow(id);
        return true;
    }

    bool doTextMode(int16_t mode)
    {
        auto id = m.currentPort();
        if (!window(id) || qdGlobals().thePort != window(id)) return false;
        C_TextMode(mode);
        m.mem.write16(id + offsetof(GrafPort, txMode), mode);
        return true;
    }

    bool doParamText(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
    {
        Str255 args[4]{};
        unsigned i = 0;
        for (auto p : {a, b, c, d})
        {
            if (p && !read(p, args[i])) return false;
            ++i;
        }
        C_ParamText(a ? args[0] : nullptr, b ? args[1] : nullptr,
                    c ? args[2] : nullptr, d ? args[3] : nullptr);
        return true;
    }

    uint32_t alert = 0;
    int pressed = 0;
    bool filtering = false;
    uint16_t alertHit = 0;

    // Pascal ModalFilter(dialog, event, &hit). The guest handles Return
    // and Command-period and flashes the chosen button via HiliteControl.
    bool filterKey(uint32_t filter, const EventRecord &event)
    {
        if (sending || nextDraw || picker.allocating) return false;
        resumeSP = m.core->reg(USP);
        auto frame = resumeSP - 36;
        if (!m.valid(frame, 36)) return false;
        auto sp = m.core->reg(A7);
        resumePC = m.mem.read32(sp + 2);
        saveRegisters(sp);
        m.mem.write16(returnPC + 6, callbackReturn);
        m.mem.write32(frame, returnPC + 6);
        m.mem.write32(frame + 4, frame + 18);
        m.mem.write32(frame + 8, frame + 20);
        m.mem.write32(frame + 12, alert);
        m.mem.write32(frame + 16, 0);
        write(frame + 20, event);
        m.core->set_reg(USP, frame);
        m.mem.write32(sp + 2, filter);
        filtering = retry = true;
        m.trap = -1;
        return true;
    }

    // CommandShell's close confirmation uses its own ALRT and DITL.
    // Leave the Pascal call parked while the Mac waits for a response.
    bool doCautionAlert(int16_t id, uint32_t filter, uint32_t &result)
    {
        if (!alert && trace) fprintf(stderr, "  CautionAlert id=%d filter=%08x\n", id, filter);
        if (filtering || id != 130 || (filter & 1) || !m.valid(filter, 2)) return false;
        if (!alert)
        {
            auto [h, size] = m.getResource(0x414c5254, id, alloc, false);
            if (!h || size != 12 || m.mem.read32(h) != m.handles.at(h)) return false;
            auto p = m.handles.at(h);
            Rect bounds;
            if (!read(p, bounds) || bounds.left >= bounds.right || bounds.top >= bounds.bottom ||
                m.mem.read16(p + 10) != 0x5555) return false;
            auto list = m.loadResource(0x4449544c, m.mem.read16(p + 8), alloc);
            Str255 title{};
            if (!list || !openDialog(bounds, title, false, 0, list, alert)) return false;
            auto dp = dialogs.at(alert).ptr;
            if (!Picker::control(dp, 1) || !Picker::control(dp, 2)) return false;
            C_ShowWindow(dp);
        }
        auto dp = dialogs.at(alert).ptr;
        EventRecord e{};
        result = alertHit;
        alertHit = 0;
        if (!result && ROMlib_coff_event(everyEvent, &e))
        {
            ThePortGuard guard(dp);
            if (e.what == updateEvt && guest_cast<WindowPtr>(e.message) == dp)
            {
                C_BeginUpdate(dp);
                C_UpdateDialog(dp, dp->visRgn);
                Rect icon{10, 20, 42, 52};
                if (auto handle = C_GetIcon(cautionIcon)) C_PlotIcon(&icon, handle);
                Rect r = (*Picker::control(dp, 1))->contrlRect;
                C_InsetRect(&r, -4, -4);
                C_PenSize(3, 3);
                C_FrameRoundRect(&r, 16, 16);
                C_PenNormal();
                C_EndUpdate(dp);
            }
            else if (e.what == keyDown) return filterKey(filter, e);
            else if (e.what == mouseDown || e.what == mouseUp)
            {
                GUEST<Point> pt = e.where;
                C_GlobalToLocal(&pt);
                int item = C_FindDialogItem(dp, pt.get()) + 1;
                if (e.what == mouseDown && (item == 1 || item == 2))
                {
                    pressed = item;
                    C_HiliteControl(Picker::control(dp, item), 10);
                }
                else if (e.what == mouseUp && pressed)
                {
                    C_HiliteControl(Picker::control(dp, pressed), 0);
                    if (item == pressed) result = item;
                    pressed = 0;
                }
            }
        }
        if (!result)
        {
            retry = m.yield = true;
            return true;
        }
        if (!doDisposeDialog(alert)) return false;
        pressed = alert = 0;
        return true;
    }

    bool doNewDialog(uint32_t storage, uint32_t bounds, uint32_t title, bool visible, int16_t proc,
                     uint32_t behind, bool goAway, int32_t ref, uint32_t list, uint32_t &dp)
    {
        Rect r;
        Str255 s{};
        if (storage || visible || behind != UINT32_MAX || proc != 1 || !read(bounds, r) ||
            !read(title, s) || !m.handles.count(list) || m.pinned.count(list) || dialogs.size() >= 9) // xterm opens nine dialogs
        {
            if (trace) fprintf(stderr, "  NewDialog rejected proc=%d visible=%d count=%zu\n",
                               proc, visible, dialogs.size());
            return false;
        }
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
        return syncControl(h, c);
    }

    bool doNewControl(uint32_t dp, uint32_t bounds, uint32_t title, bool vis, int16_t value,
                      int16_t min, int16_t max, int16_t proc, int32_t ref, uint32_t &out)
    {
        Rect r;
        Str255 s{};
        if (!window(dp) || !read(bounds, r) || !read(title, s)) return false;
        if (trace) fprintf(stderr, "  NewControl proc=%04x bounds=%d,%d,%d,%d visible=%d value=%d min=%d max=%d\n",
                           uint16_t(proc), int(r.top), int(r.left), int(r.bottom), int(r.right), vis, value, min, max);
        auto original = proc;
        // Keep ROMlib's backing object for lifetime and control values.
        // The guest draws the frame definitions via drawCntl.
        if (proc == 0x1010 || proc == 0x1021 || proc == 0x1024 || (proc >= 0x1028 && proc <= 0x102a)) proc = 0;
        if ((proc < 0 || proc > 2) && proc != scrollBarProc)
        {
            if (trace) fprintf(stderr, "  NewControl unsupported proc=%04x\n", uint16_t(proc));
            return false;
        }
        out = control(dp, C_NewControl(window(dp), &r, s, vis, value, min, max, proc, ref));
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
        if (!m.valid(a5, 4) || !m.valid(m.mem.read32(a5), 4)) return false;
        if (port && port == m.openPort)
        {
            // Commando animates the dialog frame in its own screen port.
            if (!scratch)
            {
                scratch = reinterpret_cast<GrafPtr>(NewPtrClear(sizeof(GrafPort)));
                if (!scratch) return false;
                C_OpenPort(scratch);
            }
            C_SetPort(scratch);
        }
        else if (port == 0x8100) C_SetPort(LMGetWMgrPort());
        else if (auto ptr = window(port)) C_SetPort(ptr);
        else return false;
        m.mem.write32(m.mem.read32(a5), port);
        return true;
    }

    bool doGetPort(uint32_t out)
    {
        if (!m.valid(out, 4) || !m.currentPort()) return false;
        m.mem.write32(out, m.currentPort());
        return true;
    }

    bool doGetCursor(int16_t id, uint32_t &out)
    {
        auto cursor = C_GetCursor(id);
        if (cursor && *cursor && GetHandleSize((Handle)cursor) >= int(sizeof(Cursor)))
            out = m.copyHandle(alloc, *cursor, sizeof(Cursor));
        return true;
    }

    bool doSetCursor(uint32_t src)
    {
        // Finder still owns the displayed cursor.
        Cursor cursor;
        static_assert(sizeof cursor == 68);
        if (!read(src, cursor)) return false;
        write(0x844, cursor);
        return true;
    }

    bool doTextFont(int16_t font)
    {
        auto port = m.currentPort();
        if (!port) return false;
        m.mem.write16(port + offsetof(GrafPort, txFont), font);
        return true;
    }

    bool doTextSize(int16_t size)
    {
        auto port = m.currentPort();
        if (!port) return false;
        m.mem.write16(port + offsetof(GrafPort, txSize), size);
        return true;
    }

    void loadFont(uint32_t port, GrafPtr ptr)
    {
        ptr->txFont = m.mem.read16(port + offsetof(GrafPort, txFont));
        ptr->txSize = m.mem.read16(port + offsetof(GrafPort, txSize));
    }

    bool doTENew(uint32_t dest, uint32_t view, uint32_t &h)
    {
        Rect d, v;
        auto port = m.currentPort();
        if (!port || !read(dest, d) || !read(view, v)) return false;
        // Only dialogs own live editors. Startup asks for a detached snapshot.
        auto dialog = dialogs.find(port);
        GrafPort metrics = *LMGetWMgrPort();
        auto ptr = dialog == dialogs.end() ? &metrics : dialog->second.ptr;
        loadFont(port, ptr);
        ThePortGuard guard(ptr);
        auto te = C_TENew(&d, &v);
        if (!te) return false;
        TERec copy = **te;
        copy.wordBreak = copy.clikLoop = copy.highHook = copy.caretHook = nullptr;
        copy.hText = nullptr;
        copy.inPort = nullptr;
        copy.recalBack = copy.recalLines = 0;
        h = m.copyHandle(alloc, &copy, sizeof copy, 104 - sizeof copy);
        auto text = h ? m.newHandle(0, alloc) : 0;
        if (!text)
        {
            C_TEDispose(te);
            if (h) m.releaseHandle(h);
            h = 0;
            return dialog == dialogs.end();
        }
        m.mem.write32(m.handles.at(h) + offsetof(TERec, hText), text);
        m.mem.write32(m.handles.at(h) + offsetof(TERec, inPort), port);
        if (dialog == dialogs.end())
        {
            C_TEDispose(te);
            if (trace) fprintf(stderr, "  TENew handle=%08x text=%08x port=%08x\n", h, text, port);
            return true;
        }
        texts.emplace(h, te);
        textHandles.emplace(h, text);
        for (auto id : {h, text})
        {
            m.pinned.insert(id);
            m.editorCopies.emplace(id, 0);
            dialog->second.owned.push_back(id);
        }
        return true;
    }

    bool syncMenu(uint32_t h, MenuHandle menu)
    {
        // Commando builds its popup in a temporary zone. Only resource
        // menus have a guest copy of the variable-length item list.
        if (!m.pinned.count(h)) return true;
        auto size = GetHandleSize((Handle)menu);
        if (size < 16 || size > 32767) return false;
        if (unsigned(size) > m.handleSizes.at(h) && m.resizeHandle(h, size, alloc)) return false;
        auto dest = m.handles.at(h);
        auto src = reinterpret_cast<const uint8_t *>((*menu).get());
        static_assert(offsetof(MenuInfo, menuProc) == 6 && offsetof(MenuInfo, menuData) == 14);
        write(dest, src, 6);
        m.mem.write32(dest + 6, 0); // never export ROMlib's MDEF handle
        write(dest + 10, src + 10, size - 10);
        m.handleSizes[h] = size;
        return true;
    }

    bool doGetMenu(int16_t id, uint32_t &out)
    {
        auto [h, length] = m.getResource(0x4d454e55, id, alloc, false); // MENU
        if (!h)
        {
            m.mem.write16(0xa60, length ? -108 : -192);
            return true;
        }
        m.mem.write16(0xa60, 0);
        out = h;
        if (menus.count(h)) return lookup(menus, h) != nullptr;
        auto size = m.handleSizes.at(h);
        if (size < 16 || size > 32767 || m.mem.read32(h) != m.handles.at(h)) return false;
        std::vector<uint8_t> bytes(size);
        if (!read(m.handles.at(h), bytes.data(), size)) return false;
        // Standard text MDEF only. Check the title, each length-prefixed
        // item plus its four attributes, and the list terminator first.
        if (id <= 0 || ((bytes[0] << 8) | bytes[1]) != id ||
            bytes[6] || bytes[7] || bytes[8] || bytes[9])
            return false;
        size_t pos = 15u + bytes[14];
        while (pos < size && bytes[pos])
        {
            if (bytes[pos] > 127) return false;
            pos += 5u + bytes[pos];
        }
        if (pos >= size) return false;
        auto menu = C_NewMenu(id, bytes.data() + 14);
        if (!menu) return false;
        SetHandleSize((Handle)menu, pos + 1);
        if (MemError() || !(*menu)->menuProc) { C_DisposeMenu(menu); return false; }
        // Keep the live definition from NewMenu. Import flags, title and items.
        memcpy(reinterpret_cast<uint8_t *>((*menu).get()) + 10, bytes.data() + 10, pos + 1 - 10);
        C_CalcMenuSize(menu);
        m.pinned.insert(h);
        menus.emplace(h, menu);
        if (trace) fprintf(stderr, "  GetMenu id=%d items=%d handle=%08x\n", id, C_CountMItems(menu), out);
        return syncMenu(out, menu);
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

    MenuHandle popup = nullptr;
    Rect popupBounds{};
    int16_t choice = 0;
    bool menuDown = false;

    bool doInsertMenu(uint32_t h, int16_t before)
    {
        auto menu = lookup(menus, h);
        if (!menu || popup) return false;
        auto id = int16_t((*menu)->menuID);
        if (C_GetMenuHandle(id)) return false;
        if (before != -1 && before != 0 && !C_GetMenuHandle(before)) return false;
        C_InsertMenu(menu, before);
        if (C_GetMenuHandle(id) != menu) return false;
        if (before == -1) popup = menu;
        else barMenus.emplace(id, menu);
        if (trace) fprintf(stderr, "  InsertMenu id=%d before=%d items=%d\n", id, before, C_CountMItems(menu));
        return true;
    }

    bool doDeleteMenu(int16_t id)
    {
        if (popup && (*popup)->menuID == id)
        {
            if (menuDown) ROMlib_close_popup();
            menuDown = false;
            popup = nullptr;
        }
        else
        {
            auto it = barMenus.find(id);
            if (it == barMenus.end() || C_GetMenuHandle(id) != it->second) return false;
            barMenus.erase(it);
        }
        C_DeleteMenu(id);
        return true;
    }

    bool doPopUpMenuSelect(uint32_t h, int16_t top, int16_t left, int16_t item, uint32_t &out)
    {
        if (!popup || popup != lookup(menus, h) || item < 1 || item > C_CountMItems(popup)) return false;
        if (!menuDown)
        {
            Rect bounds{};
            // ROMlib's standard MDEF swaps h and v for mPopUpRect.
            ROMlib_draw_popup(popup, Point{left, top}, item, bounds);
            popupBounds = bounds;
            menuDown = true;
            choice = 0;
        }
        EventRecord ev{};
        bool up = GetOSEvent(mUpMask, &ev);
        if (!up) GetOSEvent(0, &ev);
        choice = ROMlib_choose_popup(popup, popupBounds, ev.where, choice);
        if (!up)
        {
            retry = m.yield = true;
            return true;
        }
        ROMlib_close_popup();
        menuDown = false;
        if (choice) out = (uint32_t(uint16_t((*popup)->menuID)) << 16) | uint16_t(choice);
        if (trace) fprintf(stderr, "  PopUpMenuSelect menu=%d choice=%d\n", int((*popup)->menuID), choice);
        return true;
    }

    // Run drawing and tracking callbacks on the UNIX CPU. The private
    // return trap preserves the scheduler's ordinary slice bounds.
    struct Draw
    {
        uint32_t code, object;
        uint16_t number;
        bool definition;
        uint16_t message = drawCntl;
        uint32_t param = 0;
    };
    uint32_t popupItem = 0;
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
            auto last = draws[nextDraw - 1];
            // CDEF 257 returns part 1 from testCntl and owns the drag.
            // DialogSelect's result byte is still on the caller's stack.
            if (last.message == testCntl && m.mem.read32(expected) == 1)
                draws.push_back({last.code, last.object, last.number, true, autoTrack, 1});
            if (last.message == autoTrack && m.mem.read32(expected))
            {
                m.mem.write16(popupItem, trackingItem);
                m.mem.write8(resumeSP, 1); // DialogSelect Boolean
            }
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
                m.mem.write32(frame + 4, draw.param);
                m.mem.write16(frame + 8, draw.message);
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

    // Continue disposes the copies. Cancel disposes the original text first,
    // then its record, and uses the saved pair on the next TEUpdate.
    bool restoreEditor(uint32_t text)
    {
        auto it = std::find_if(textHandles.begin(), textHandles.end(),
                               [text](auto pair) { return pair.second == text; });
        if (it == textHandles.end() || m.mem.read32(text) != m.handles.at(text)) return false;
        auto h = it->first;
        auto saved = [&](uint32_t original) -> uint32_t {
            auto copy = m.editorCopies.find(original);
            if (copy == m.editorCopies.end()) return 0;
            auto id = copy->second;
            return m.handles.count(id) && !m.pinned.count(id) &&
                   m.mem.read32(id) == m.handles.at(id) ? id : 0;
        };
        auto record = saved(h), bytes = saved(text);
        auto te = lookup(texts, h);
        if (!record || !bytes || !te || m.handleSizes.at(record) != 104) return false;
        auto p = m.handles.at(record);
        auto owner = m.mem.read32(p + offsetof(TERec, inPort));
        auto length = m.mem.read16(p + offsetof(TERec, teLength));
        auto start = m.mem.read16(p + offsetof(TERec, selStart));
        auto end = m.mem.read16(p + offsetof(TERec, selEnd));
        if (!dialogs.count(owner) || dialogs.at(owner).ptr != (*te)->inPort ||
            m.mem.read32(p + offsetof(TERec, hText)) != bytes ||
            length != m.handleSizes.at(bytes) || start > end || end > length) return false;

        // Restore values only. No COFF callback, port or handle enters ROMlib.
        std::vector<char> data;
        if (!readText(m.handles.at(bytes), 0, length, data)) return false;
        ThePortGuard guard(dialogs.at(owner).ptr);
        C_TESetText(data.data(), length, te);
        if ((*te)->teLength != length) return false;
        C_TESetSelect(start, end, te);
        auto &owned = dialogs.at(owner).owned;
        std::replace(owned.begin(), owned.end(), h, record);
        std::replace(owned.begin(), owned.end(), text, bytes);
        texts.erase(h);
        textHandles.erase(h);
        texts.emplace(record, te);
        textHandles.emplace(record, bytes);
        m.pinned.erase(text);
        m.pinned.erase(h);
        m.pinned.insert(bytes);
        m.pinned.insert(record);
        m.editorCopies.erase(h);
        m.editorCopies.emplace(record, 0);
        m.editorCopies.emplace(bytes, 0);
        if (trace) fprintf(stderr, "  Restored editor %08x -> %08x length=%u\n", h, record, length);
        return true;
    }

    // Commando reads the edited bytes and GetHandleSize directly.
    bool syncText(uint32_t h, TEHandle te, int expected = -1)
    {
        int length = (*te)->teLength;
        if (expected >= 0)
        {
            if (trace) fprintf(stderr, "  TESetText h=%08x bytes=%d\n", h, expected);
            if (length != expected) return false;
        }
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

    bool readText(uint32_t src, int32_t offset, int32_t length, std::vector<char> &data)
    {
        if (offset < 0 || src > UINT32_MAX - offset || length < 0 || length > 32767) return false;
        data.resize(length + 1);
        return read(src + offset, data.data(), length);
    }

    bool drawingFont(uint32_t port)
    {
        if (!dialogs.count(port)) return false;
        C_TextFont(m.mem.read16(port + offsetof(GrafPort, txFont)));
        C_TextSize(m.mem.read16(port + offsetof(GrafPort, txSize)));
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

    // Track standard push buttons, checkboxes and radios across host
    // turns. Never spin in ROMlib TrackControl waiting for browser input.
    ControlHandle tracking = nullptr;
    int16_t trackingItem = 0;
    bool selectMouse(EventRecord &event, uint32_t dialog, uint32_t item, uint32_t &out)
    {
        auto ptr = C_FrontWindow();
        auto id = guestWindow(ptr);
        if (!dialogs.count(id) || !ROMlib_process_is_front()) return false;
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
            if (!c || (*c)->contrlOwner != ptr || (m.mem.read8(p + 12) & itemDisable) ||
                (*c)->contrlHilite == 255) return true;
            if (variants.count(h))
            {
                if (variants.at(h) != 0x1010) return true;
                if (!definitions.count(257) || !(*c)->contrlVis) return true;
                if (!draws.empty()) return false;
                auto pos = local.get();
                auto param = uint32_t(uint16_t(pos.v)) << 16 | uint16_t(pos.h);
                popupItem = item;
                trackingItem = n;
                draws.push_back({m.handles.at(definitions.at(257)), h, 0, true, testCntl, param});
                return true;
            }
            if (!C_TestControl(c, local.get())) return true;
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

    uint32_t updating = 0, updatePort = 0;

    uint32_t guestWindow(WindowPtr ptr) const
    {
        for (auto &[id, w] : windows)
            if (w == ptr) return id;
        for (auto &[id, d] : dialogs)
            if (d.ptr == ptr) return id;
        return 0;
    }

    void syncWindow(uint32_t id)
    {
        auto w = reinterpret_cast<WindowPeek>(window(id));
        m.mem.write8(id + offsetof(WindowRecord, visible), w->visible);
        m.mem.write8(id + offsetof(WindowRecord, hilited), w->hilited);
        if (windows.count(id))
        {
            auto p = m.handles.at(windowVis.at(id));
            m.mem.write16(p, sizeof(Region));
            write(p + 2, (*w->port.visRgn)->rgnBBox);
            write(id + offsetof(GrafPort, portRect), w->port.portRect);
            write(id + offsetof(GrafPort, portBits) + offsetof(BitMap, bounds), w->port.portBits.bounds);
            return;
        }
        auto &d = dialogs.at(id);
        // Guest code passes the port's visRgn back to UpdateDialog.
        // Keep the full clipping region on the Mac side.
        auto p = m.handles.at(d.vis);
        m.mem.write16(p, sizeof(Region));
        write(p + 2, (*d.ptr->visRgn)->rgnBBox);
    }

    bool doShowWindow(uint32_t id)
    {
        if (!window(id)) return false;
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
        reinterpret_cast<WindowPeek>(window(id))->windowKind = kind;
        C_ShowWindow(window(id));
        syncWindow(id);
        if (trace) fprintf(stderr, "  ShowWindow dp=%08x front=%08x\n", id, guestWindow(C_FrontWindow()));
        return true;
    }

    bool doBeginUpdate(uint32_t id)
    {
        if (updating || !window(id)) return false;
        // Dismissing the file chooser can expose the parent dialog too.
        // Keep guest callbacks in the port being repainted until EndUpdate.
        updatePort = m.currentPort();
        if (updatePort != id && !doSetPort(id)) return false;
        C_BeginUpdate(window(id));
        updating = id;
        syncWindow(id);
        return true;
    }

    bool doUpdateControls(uint32_t id, uint32_t region)
    {
        if (!windows.count(id) || windowVis.at(id) != region) return false;
        C_UpdateControls(window(id), window(id)->visRgn);
        return true;
    }

    bool doUpdateDialog(uint32_t id, uint32_t region)
    {
        if (!dialogs.count(id) || updating != id) return false;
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
        C_EndUpdate(window(id));
        updating = 0;
        syncWindow(id);
        return updatePort == id || doSetPort(updatePort);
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

    bool doGetNextEvent(int16_t mask, uint32_t dest, uint32_t &out)
    {
        return doWaitNextEvent(mask, dest, 0, 0, out);
    }

    bool doWaitNextEvent(int16_t mask, uint32_t dest, int32_t sleep, uint32_t mouse, uint32_t &out)
    {
        if ((mouse && !lookup(regions, mouse)) || updating || !m.valid(dest, sizeof(EventRecord))) return false;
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
        if (!out && !m.ioReady && sleep && beforeDeadline(C_TickCount(), sleep))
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
                if (!tree.hasFile(name) || name.size() > 255) return false;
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

    // Commando uses a direct Pack3 call for SFPPutFile and the auto-pop
    // glue for SFPGetFile. These two hooks return one SFReply, without
    // the multi-file list used by dialog 4000.
    bool redirectFile(FileTree &tree, bool save)
    {
        auto usp = m.core->reg(USP), a5 = m.core->reg(cpu::m68k::A5);
        auto args = usp + (save ? 0 : 4);
        if (updating || !ROMlib_process_is_front() || !m.valid(usp, save ? 28 : 38) ||
            !m.valid(a5 - 3982, 3982 + 1464) ||
            m.mem.read16(args) != (save ? 3 : 4) || m.mem.read32(args + 2) != a5 + 1450 ||
            m.mem.read16(args + 6) != (save ? 4006 : 4003) ||
            m.mem.read32(args + 8) != a5 - 3982 ||
            m.mem.read32(args + 12) != a5 + (save ? 1354 : 1362) ||
            (!save && (m.mem.read16(args + 20) != 0xffff || m.mem.read32(args + 22) != a5 + 1458 ||
                       !m.valid(m.mem.read32(usp), 2)))) return false;
        if (!picker.dialog)
        {
            auto id = m.mem.read16(args + 6);
            auto list = m.loadResource(0x4449544c, id, alloc);
            auto pos = point(m.mem.read32(args + (save ? 24 : 30)));
            Rect bounds{};
            C_SetRect(&bounds, pos.h, pos.v, pos.h + (save ? 304 : 348), pos.v + (save ? 184 : 214));
            Str255 title{}, prompt{}, name{};
            if (save && (!read(m.mem.read32(args + 20), prompt) || !read(m.mem.read32(args + 16), name))) return false;
            picker.mode = save ? Picker::save : Picker::existing;
            if (!list || !openDialog(bounds, title, false, 0, list, picker.dialog) ||
                dialogs.at(picker.dialog).items.size() != (save ? 8u : 12u) ||
                !picker.setup(dialogs.at(picker.dialog).ptr, tree, prompt, name)) return false;
            if (trace) fprintf(stderr, "  Pack3 redirect dialog=%u origin=%d,%d\n", id, pos.h, pos.v);
        }
        auto result = picker.poll(dialogs.at(picker.dialog).ptr, tree);
        if (result == Picker::wait)
        {
            m.yield = true;
            return true;
        }
        if (!doDisposeDialog(picker.dialog)) return false;
        auto reply = a5 - 3982;
        for (int i = 0; i < 74; ++i) m.mem.write8(reply + i, 0);
        if (result == Picker::accept)
        {
            m.mem.write8(reply, 1);
            if (!save) m.mem.write32(reply + 2, 0x54455854);
            auto dir = picker.directory;
            if (dir.size() > 1) dir.pop_back();
            m.redirectDir = dir == "/" ? 2 : tree.ino(dir);
            m.mem.write16(reply + 6, m.redirectDir == 2 ? 0xffff : redirectWD);
            m.mem.write8(reply + 10, picker.leaf.size());
            write(reply + 11, picker.leaf.data(), picker.leaf.size());
        }
        if (trace) fprintf(stderr, "  Pack3 redirect reply=%d name=%s\n", result == Picker::accept, picker.leaf.c_str());
        picker = {};
        auto pc = m.core->reg(A7) + 2;
        m.mem.write32(pc, save ? m.mem.read32(pc) + 2 : m.mem.read32(usp));
        m.core->set_reg(USP, usp + (save ? 28 : 38));
        m.trap = -1;
        return true;
    }

    bool retry = false;

    // CommandShell's private text tool. The 68K TermRecord stays in COFF
    // memory. The Mac side uses only the owner and allocations we registered.
    static constexpr uint16_t vt102 = 0x03ae;
    std::map<uint32_t, TerminalTool> terminals;

    void terminalSize(uint32_t record, TerminalTool &t, Rect view, int cols)
    {
        t.resize(view, cols);
        m.mem.write16(t.config + 8, t.cols);
        write(record + 64, t.view);
        write(record + 72, t.view);
        write(record + 80, Rect{1, 1, int16_t(t.rows), int16_t(t.cols)});
    }

    bool newTerminal(uint32_t block, uint32_t &result)
    {
        if (!m.valid(block, 48) || terminals.size() >= 8) return false;
        auto owner = m.mem.read32(block + 30), flags = m.mem.read32(block + 36);
        Rect view, term;
        if (m.mem.read16(block + 34) != vt102 || !windows.count(owner) || flags > 1 ||
            !read(m.mem.read32(block + 40), view) || !read(m.mem.read32(block + 44), term) ||
            view.left >= view.right || view.top >= view.bottom ||
            memcmp(&term, &view, sizeof view)) return false;
        // Offsets below are those of the two-byte-aligned 68K TermRecord.
        constexpr unsigned recordSize = 106, configSize = 48;
        auto h = m.newHandle(recordSize, alloc);
        auto config = h ? m.newPtr(configSize, alloc) : 0;
        auto old = config ? m.newPtr(configSize, alloc) : 0;
        if (!old) return false;
        for (auto id : {h, config, old}) m.pinned.insert(id);
        auto p = m.handles.at(h);
        for (unsigned i = 0; i < recordSize; ++i) m.mem.write8(p + i, 0);
        m.mem.write16(p, vt102);
        m.mem.write32(p + 2, flags);
        m.mem.write32(p + 8, m.mem.read32(block + 6));
        m.mem.write32(p + 12, m.mem.read32(block + 2));
        m.mem.write32(p + 20, config);
        m.mem.write32(p + 24, old);
        // Callbacks remain opaque COFF addresses, never Mac function pointers.
        m.mem.write32(p + 28, m.mem.read32(block + 10));
        m.mem.write32(p + 44, m.mem.read32(block + 26));
        m.mem.write32(p + 48, m.mem.read32(block + 18));
        m.mem.write32(p + 52, m.mem.read32(block + 22));
        m.mem.write32(p + 56, m.mem.read32(block + 14));
        m.mem.write32(p + 60, owner);
        m.mem.write16(p + 100, 1);
        for (auto addr : {config, old})
        {
            for (unsigned i = 0; i < configSize; ++i) m.mem.write8(addr + i, 0);
            m.mem.write16(addr, 1);
            m.mem.write32(addr + 2, 0x6d313030); // m100
            m.mem.write16(addr + 6, 9);
            m.mem.write16(addr + 10, 0x0808);
            m.mem.write16(addr + 12, 0x0016);
            m.mem.write16(addr + 42, 2);
        }
        auto &t = terminals.try_emplace(h, owner, config, old, bool(flags)).first->second;
        terminalSize(p, t, view, (int(view.right) - view.left - 6) / 6);
        m.mem.write16(old + 8, t.cols);
        result = h;
        return true;
    }

    bool streamTerminal(TerminalTool &t, uint32_t block)
    {
        auto length = m.mem.read32(block + 4), src = m.mem.read32(block + 8);
        if (m.mem.read16(block + 2) || length > 32767) return false;
        std::vector<char> data;
        if (!readText(src, 0, length, data)) return false;
        if (!t.stream({data.data(), length}, (m.mem.read16(t.config + 12) & 0x40) != 0)) return false;
        drawTerminal(t);
        return true;
    }

    void drawTerminal(TerminalTool &t)
    {
        if (!t.invisible)
        {
            auto ptr = windows.at(t.owner);
            ThePortGuard guard(ptr);
            auto font = int16_t(ptr->txFont), size = int16_t(ptr->txSize);
            Point pen = ptr->pnLoc;
            C_TextFont(4); // Monaco
            C_TextSize(9);
            C_EraseRect(&t.view);
            for (int i = 0; i < t.rows; ++i)
                if (!t.lines[i].empty())
                {
                    C_MoveTo(t.view.left + 3, t.view.top + 12 + 11 * i);
                    C_DrawText(t.lines[i].data(), 0, t.lines[i].size());
                }
            if (t.keypad && t.active)
            {
                int x = t.view.left + 3 + 6 * std::min(t.col, t.cols - 1);
                int y = t.view.top + 3 + 11 * t.row;
                Rect cursor{int16_t(y), int16_t(x), int16_t(y + 11), int16_t(x + 6)};
                C_InvertRect(&cursor);
            }
            C_MoveTo(pen.h, pen.v);
            C_TextFont(font);
            C_TextSize(size);
        }
    }

    bool terminalCall(uint16_t selector, uint32_t block, uint32_t &result)
    {
        if (selector == 0x0302) return newTerminal(block, result);
        if (!m.valid(block, 6)) return false;
        auto arg = m.mem.read32(block + 2);
        if (selector == 0x031f)
        {
            Str255 name{};
            if (!read(arg, name) || name[0] != 18 || memcmp(name + 1, "CommandShell VT102", 18)) return false;
            result = vt102;
            return true;
        }
        unsigned offset;
        switch (selector)
        {
            case 0x030a: offset = 12; break;
            case 0x0303: case 0x0313: case 0x0314: case 0x031b: offset = 2; break;
            case 0x0307: offset = 4; break;
            case 0x030b: case 0x0305: case 0x031c: case 0x030e: case 0x032b: offset = 6; break;
            default: return false;
        }
        if (!m.valid(block, offset + 4)) return false;
        auto h = m.mem.read32(block + offset);
        if (!terminals.count(h) || m.mem.read32(h) != m.handles.at(h)) return false;
        auto &t = terminals.at(h);
        auto p = m.handles.at(h);
        if (m.mem.read16(p) != vt102 || m.mem.read32(p + 60) != t.owner ||
            m.mem.read32(p + 20) != t.config || m.mem.read32(p + 24) != t.oldConfig) return false;
        if (selector != 0x0303 && !windows.count(t.owner)) return false;
        auto cfg = t.config;
        auto flags = m.mem.read16(cfg + 12);
        switch (selector)
        {
            case 0x0303: // TMDispose
                for (auto address : {t.config, t.oldConfig})
                {
                    m.pinned.erase(address);
                    m.zone.live.erase(address);
                    m.blocks.erase(address);
                }
                m.releaseHandle(h);
                terminals.erase(h);
                return true;
            case 0x030b: // TMMenu: no terminal tool menus, let the application handle it
                result = 0;
                return true;
            case 0x0313: // TMIdle
                m.mem.write32(p + 88, C_TickCount());
                return true;
            case 0x0307: // TMActivate
                t.active = m.mem.read8(block + 2) != 0;
                return true;
            case 0x0305: // TMUpdate
                drawTerminal(t);
                return true;
            case 0x030a: // TMStream
                result = m.mem.read32(block + 4);
                if (!streamTerminal(t, block)) return false;
                return true;
            case 0x031c: // TMSetConfig: one NUL-terminated setting per call
            {
                std::string option;
                for (unsigned i = 0; i <= 64; ++i)
                {
                    if (!m.valid(arg, i + 1)) return false;
                    auto ch = m.mem.read8(arg + i);
                    if (!ch) break;
                    option += char(ch);
                }
                if (option == "Cursor Block") flags &= ~2;
                else if (option == "RepeatControls True") flags |= 0x20;
                else if (option == "SwapBackspaceDelete True") flags |= 0x400;
                else if (option == "AutoWrap True") flags |= 0x40;
                else if (option == "BlinkCursor False") m.mem.write8(cfg + 10, 0);
                else return false;
                m.mem.write16(cfg + 12, flags);
                return true;
            }
            case 0x0314: // TMValidate after the guest copies the default config
                if (m.mem.read32(cfg + 2) != 0x6d313030 || m.mem.read16(cfg + 6) != 9 ||
                    !m.mem.read16(cfg + 8) || m.mem.read16(cfg + 8) > 160) return false;
                terminalSize(p, t, t.view, m.mem.read16(cfg + 8));
                return true;
            case 0x031b: // TMGetConfig returns a disposable guest Ptr
            {
                std::string text = "FontSize 9 Width " + std::to_string(t.cols);
                text += flags & 2 ? " Cursor Underline" : " Cursor Block";
                text += flags & 0x20 ? " RepeatControls True" : " RepeatControls False";
                text += flags & 0x40 ? " AutoWrap True" : " AutoWrap False";
                text += flags & 0x400 ? " SwapBackspaceDelete True" : " SwapBackspaceDelete False";
                text += m.mem.read8(cfg + 10) ? " BlinkCursor True" : " BlinkCursor False";
                text += " TerminalMode ANSI/VT102 TextFont VT100";
                result = m.newPtr(text.size() + 1, alloc);
                if (!result) return false;
                write(result, text.c_str(), text.size() + 1);
                return true;
            }
            case 0x030e: // TMResize
            {
                Rect view;
                if (!read(arg, view) || view.left >= view.right || view.top >= view.bottom) return false;
                terminalSize(p, t, view, (int(view.right) - view.left - 6) / 6);
                return true;
            }
            case 0x032b: // TMGetTermEnvirons
                if (!m.valid(arg, 32)) return false;
                for (unsigned i = 0; i < 32; ++i) m.mem.write8(arg + i, 0);
                m.mem.write16(arg + 2, 1);
                m.mem.write16(arg + 4, t.rows);
                m.mem.write16(arg + 6, t.cols);
                m.mem.write32(arg + 8, 0x000b0006);
                m.mem.write32(arg + 20, 0x00030003);
                if (trace) fprintf(stderr, "  Terminal %08x cols=%d rows=%d\n", h, t.cols, t.rows);
                return true;
        }
        return false;
    }

    // TMKey invokes CommandShell's Pascal sendProc on its own 68040.
    // Its write(2) targets the guest master. Resume only after RTD #14.
    bool sending = false;
    bool sendKey(uint32_t block)
    {
        if (sending || nextDraw || picker.allocating || !m.valid(block, 10)) return false;
        auto h = m.mem.read32(block + 6), addr = m.mem.read32(block + 2);
        EventRecord event;
        if (!terminals.count(h) || m.mem.read32(h) != m.handles.at(h) ||
            !read(addr, event) || (event.what != keyDown && event.what != autoKey)) return false;
        auto p = m.handles.at(h);
        auto &term = terminals.at(h);
        if (!windows.count(term.owner) || !term.active || term.invisible || m.mem.read32(p + 60) != term.owner) return false;
        auto code = m.mem.read32(p + 44);
        auto sp = m.core->reg(A7);
        resumeSP = m.core->reg(USP);
        auto frame = resumeSP - 24;
        if (!code || (code & 1) || !m.valid(code, 2) || !m.valid(frame, 24)) return false;
        resumePC = m.mem.read32(sp + 2) + 2;
        saveRegisters(sp);
        m.mem.write16(returnPC + 4, callbackReturn);
        m.mem.write32(frame, returnPC + 4);
        m.mem.write16(frame + 4, 0);
        m.mem.write32(frame + 6, m.mem.read32(p + 8));
        m.mem.write32(frame + 10, 1);
        m.mem.write32(frame + 14, frame + 22);
        m.mem.write32(frame + 18, 0);
        m.mem.write8(frame + 22, uint32_t(event.message) & 255);
        m.core->set_reg(USP, frame);
        m.mem.write32(sp + 2, code);
        sending = true;
        m.trap = -1;
        return true;
    }

    bool doDelay(int32_t ticks, GUEST<LONGINT> *finalTick)
    {
        auto now = C_TickCount();
        retry = beforeDeadline(now, ticks);
        if (!retry) *finalTick = now;
        return true;
    }

    void setErrorFlags(int16_t err)
    {
        // RTE restores the stacked SR. Preserve X and the upper bits.
        auto sp = m.core->reg(A7);
        m.mem.write16(sp, (m.mem.read16(sp) & ~15) | (err < 0 ? 8 : err == 0 ? 4 : 0));
    }

    bool dispatch(uint16_t op, FileTree &tree)
    {
        auto usp = m.core->reg(USP);
        if (filtering && op == callbackReturn)
        {
            auto sp = m.core->reg(A7);
            if (m.mem.read32(sp + 2) != returnPC + 6 || usp != resumeSP - 20) return false;
            if (m.mem.read8(usp)) alertHit = m.mem.read16(usp + 2);
            if (alertHit > 2) return false;
            restoreRegisters(sp);
            m.core->set_reg(USP, resumeSP);
            m.mem.write32(sp + 2, resumePC);
            filtering = false;
            m.trap = -1;
            return true;
        }
        // A nested callback would overwrite the saved modal filter frame.
        if (filtering && op != 0xa98d && op != 0xa95d && op != 0xa03b) return false;
        if (sending && op != callbackReturn) return false;
        if (op == callbackReturn && sending && m.mem.read32(m.core->reg(A7) + 2) == returnPC + 4)
        {
            if (usp != resumeSP - 6) return false;
            auto sp = m.core->reg(A7);
            restoreRegisters(sp);
            m.core->set_reg(USP, resumeSP);
            m.mem.write32(sp + 2, resumePC);
            sending = false;
            m.trap = -1;
            return true;
        }
        if (op == 0xa9ea) return redirectFile(tree, true);
        if (op == 0xadea && m.valid(usp, 12) && m.mem.read16(usp + 10) == 4003)
            return redirectFile(tree, false);
        if (op == 0xadea) return pickFiles(tree);
        if (op == callbackReturn && m.mem.read32(m.core->reg(A7) + 2) == returnPC + 2 && picker.allocating)
            return allocateSelection(tree);
        if (op == callbackReturn && m.mem.read32(m.core->reg(A7) + 2) == returnPC && nextDraw)
            return nextCallback();
        retry = false;
        auto finish = [&](unsigned pop) {
            if (retry) return true;
            m.core->set_reg(USP, usp + pop);
            auto pc = m.core->reg(A7) + 2;
            m.mem.write32(pc, m.mem.read32(pc) + 2);
            if (!draws.empty() && !nextDraw) return nextCallback();
            m.trap = -1;
            return true;
        };
        if (op == 0xa08b)
        {
            auto block = m.core->reg(cpu::m68k::A0);
            if (!m.valid(block, 2)) return false;
            auto selector = m.mem.read16(block);
            if (trace) fprintf(stderr, "  CTB %04x at %08x\n", selector, block);
            if (selector == 0x0304) return sendKey(block);
            if (selector != 0x0301 && (selector & 0xff00) == 0x0300)
            {
                uint32_t result = 0;
                if (!terminalCall(selector, block, result)) return false;
                m.core->set_reg(cpu::m68k::D0, result);
                setErrorFlags(int16_t(result));
                return finish(0);
            }
            // CommandShell's Q800 glue passes a selector word at A0 and
            // pops it itself. Of the three init calls, only InitTM replaces D0.L.
            auto high = m.core->reg(cpu::m68k::D0) & 0xffff0000u;
            int16_t err = 0;
            switch (selector)
            {
                case 0x0401: break; // InitCTBUtilities
                case 0x0501: err = InitCRM(); break; // already initialized on Mac startup
                case 0x0301: high = 0; break; // InitTM
                default: return false;
            }
            m.core->set_reg(cpu::m68k::D0, high | uint16_t(err));
            setErrorFlags(err);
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
#include "register.inc"
            default: return false;
        }
    }
};

bool Runtime::macToolbox(Machine &m, uint16_t op, NewPtr alloc, bool trace, FileTree &tree)
{
    if (!process_is_coff()) return false;
    if (!m.bridge)
    {
        m.bridge = std::make_shared<Machine::Bridge>(m, alloc, trace);
        m.restoreEditor = [](Machine::Bridge &b, uint32_t h) { return b.restoreEditor(h); };
    }
    return m.bridge->dispatch(op, tree);
}
} // namespace aux68k
