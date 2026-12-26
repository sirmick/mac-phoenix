/* Copyright 1986, 1989, 1990 by Abacus Research and
 * Development, Inc.  All rights reserved.
 */

#include <base/common.h>
#include <menu/menu.h>

#include <ProcessMgr.h>
#include <ThreadMgr.h>
#include <SegmentLdr.h>
#include <ResourceMgr.h>
#include <MemoryMgr.h>
#include <ToolboxEvent.h>

#include <mman/mman.h>
#include <error/error.h>
#include <prefs/prefs.h>
#include <rsys/cfm.h>
#include <PowerCore.h>
#include <rsys/process.h>
#include <mman/fullheap.h>
#include <base/traps.h>
#include <base/emustubs.h>
#include <sound/soundopts.h>
#include <rsys/ppc.h>
#include <ScrapMgr.h>
#include <FileMgr.h>
#include <file/file.h>
#include <AliasMgr.h>
#include <wind/wind.h>
#include <quickdraw/cquick.h>
#include <WindowMgr.h>
#include <ControlMgr.h>
#include <DialogMgr.h>
#include <QuickDraw.h>
#include <vector>
#include <algorithm>
#include <mutex>

using namespace Executor;
#include <AppleEvents.h>
#include <IntlUtil.h>
#include <OSEvent.h>
#include <ShutDown.h>
#include <TimeMgr.h>
#include <VRetraceMgr.h>
#include <rsys/launch.h>
#include <rsys/desk.h>
#include <rsys/drag.h>
#include <rsys/component.h>
#include <rsys/opentransport.h>
#include "appleevent/apple_events.h"
#include <osevent/osevent.h>
#include <res/resource.h>
#include <syn68k_public.h>
#include <rsys/quicktime.h>
#include <base/trapglue.h>

#include <minicoro.h>
#include <rsys/displaymode.h>
#include <functional>


#define declare_handle_type(type_prefix)        \
    typedef type_prefix##_t *type_prefix##_ptr; \
    typedef GUEST<type_prefix##_ptr> *type_prefix##_handle

declare_handle_type(size_resource);

static const int default_process_mode_flags = 0;

#define SIZE_FLAGS(size) ((*size)->flags)

static size_resource_handle
get_size_resource()
{
    Handle size;

    size = Get1Resource("SIZE"_4, 0);
    if(size == nullptr)
        size = Get1Resource("SIZE"_4, -1);
    return (size_resource_handle)size;
}

/* An application's SIZE flags, read at launch as the Process Manager does
   (process_create records them again once it runs). fsRdPerm opens a map
   of our own, so closing it closes nothing anyone else has open. */
static uint32_t launch_size_flags(FSSpec *spec)
{
    INTEGER save = CurResFile();
    INTEGER rn = FSpOpenResFile(spec, fsRdPerm);
    uint32_t flags = default_process_mode_flags;
    if(rn != -1)
    {
        if(size_resource_handle size = get_size_resource())
            flags = toHost(SIZE_FLAGS(size));
        CloseResFile(rn);
    }
    UseResFile(save);
    return flags;
}

/* ── Processes ──────────────────────────────────────────────────────────
 * Our Process Manager.  Every process but the first (the one Executor
 * boots, normally Finder) runs on a coroutine of its own (minicoro), so its
 * C++ frames (a trap that called back into guest code that called
 * WaitNextEvent...) stay on its own stack while others run.  Only one runs
 * at a time: the one holding the baton (pm_running).  A switch saves the
 * outgoing process's world and installs the incoming one's:
 *
 *   - the low memory 7.5.5's Process Manager switches: its list is the
 *     System file's 'lmem' -16458 (length.w, address.l pairs), plus
 *     ApplZone and ApplLimit (which it sets itself) and WindowList (the
 *     process's layer);
 *   - the 68k context (registers, interpreter state, nesting depth);
 *   - the trap tables: a process's own patches (Finder patches traps with
 *     code in its partition) only apply while it runs, as on 7.5.5;
 *   - host state modules register (ROMlib_process_register_state) and the
 *     Apple Event Manager's handler tables.
 *
 * As on 7.5.5, LaunchApplication only creates the process; it first runs
 * at the launcher's next event call, which switches to it.  A new process
 * starts from the low memory the first process had before its launch,
 * but for ApplScratch: its launcher's, as on a Mac. */

struct process_info
{
    struct process_info *next = nullptr;
    /* MacPhoenix: the PowerPC core's execution in progress (its JIT's host
       stack and the like) while parked: a process parked inside PowerPC
       code resumes after others ran theirs. */
    std::vector<uint8_t> ppc_exec;

    uint32_t mode = 0;
    uint32_t type = 0;
    uint32_t signature = 0;
    uint32_t size = 0;
    uint32_t launch_ticks = 0;

    ProcessSerialNumber serial_number = {};
    ProcessSerialNumber launcher = {};
    Str31 name = { 0 };
    Handle icon = nullptr; /* icon suite in the System heap */

    /* Partition in the Process Manager heap. */
    Handle partition = nullptr;
    uint32_t partition_size = 0;

    enum { fresh, parked, running, dead } state = fresh;
    std::vector<uint8_t> lowmem;
    std::vector<uint8_t> cpu;
    std::vector<uint8_t> host;
    std::vector<syn68k_addr_t> traps;
    AE_zone_tables_h ae_tables = nullptr;       /* Executor's Apple Event Manager */
    AE_zone_tables_h guest_ae_tables = nullptr; /* ExpandMem+$154: the guest's */

    /* Every process but the first: its coroutine and what it runs. */
    bool own_thread = false;
    mco_coro *co = nullptr;
    FSSpec app = {};
    /* A desk accessory's process (LaunchDeskAccessory): app is its file,
       da_name its DRVR (empty: the file's first). */
    bool desk_accessory = false;
    /* MacPhoenix: a control panel in the shell (LaunchControlPanel) */
    bool control_panel = false;
    std::function<bool()> coff_step;
    process_info *coff_caller = nullptr;
    bool coff_raise = false;
    /* Its launcher supplied the opening Apple event (see process_launch). */
    bool posted_open_event = false;
    /* Its launcher's ApplScratch: switched low memory that a new process
       starts with on a Mac (THINK C 6's Run hands the project's runtime
       stub its data there). */
    bool appl_scratch_set = false;
    uint8_t appl_scratch[12] = {};
    Str255 da_name = { 0 };

    /* Left by the process that quit and switched to us: screen to redraw,
       and (SIZE acceptAppDiedEvents) whose death to report. */
    RgnHandle uncovered = nullptr;
    bool died_pending = false;
    ProcessSerialNumber died = {};
    /* Brought to the front: what of its windows the layers that were in
       front covered, and suspend/resume to deliver (osEvt message). */
    RgnHandle raised = nullptr;
    /* Its front window was a modal dialog at its last event call (no
       process comes to the front meanwhile). */
    bool modal_front = false;
    int front_waits = 0; /* event calls a pending switch waited for it */
    bool activate_pending = false;
    bool os_event_pending = false;
    /* The event mask of the event call it is in (a modal dialog's
       GetNextEvent takes no Apple events). */
    INTEGER event_mask = -1;
    /* A Quit Apple event it cannot take (not SIZE isHighLevelEventAware):
       the Process Manager's puppet string, a click in the menu bar that
       MenuSelect answers with File > Quit. */
    bool puppet_quit = false;
    bool puppet_menu = false;
    /* Event calls made in the current background slice. */
    int background_calls = 0;
    /* When it last got a background slice (a sequence number). */
    uint32_t last_slice = 0;
    int32_t os_event_message = 0;
    /* Its last WaitNextEvent: when its sleep runs out (ticks). */
    uint32_t wake_tick = 0;
    /* WakeUpProcess asked (at interrupt time, say): its WaitNextEvent
       sleep ends at the next look, or the next call returns at once. */
    volatile bool wake_requested = false;
    Ptr layer = nullptr; /* its Layer Manager record (System heap) */

    /* Thread Manager: its threads (the main one first, made at the first
       Thread Manager call) and the one running. Null: only the main
       thread, which never asked. */
    std::vector<struct pm_thread *> threads;
    struct pm_thread *running_thread = nullptr;
    struct pm_thread *main_thread = nullptr;
    Ptr thread_scheduler = nullptr;
    int thread_critical = 0;
    int thread_pool = 0; /* CreateThreadPool's count, for kUsePremadeThread */
};
typedef struct process_info process_info_t;

static process_info_t *process_info_list;
static process_info_t *current_process_info;
static process_info_t *pending_launch;
static process_info_t *pending_front;
/* Layers, front first: whose windows are in front of whose. */
static std::vector<process_info_t *> layer_order;
static process_info_t *front_process;
/* The front process's name for the host's video thread (/api/app): copied
   at event calls, when a process comes to the front (one that never makes
   an event call, Exile polling Button(), is still the front one) and when
   a process ends, as CurApName at a frame names
   whichever process runs then (the agent, while an application quits). */
static std::mutex front_name_mutex;
static std::string front_name;
static void publish_front_name()
{
    std::string name;
    if(front_process && front_process->state != process_info_t::dead)
        name.assign((const char *)front_process->name + 1, front_process->name[0]);
    std::lock_guard<std::mutex> lk(front_name_mutex);
    front_name = name;
}
/* 7.5.5 numbers processes from $2000 (Jigsaw launched by Finder: $2001). */
static uint32_t next_free_psn = 0x2000;

static ProcessSerialNumber system_process = { 0, kSystemProcess };
static ProcessSerialNumber no_process = { 0, kNoProcess };
static ProcessSerialNumber current_process = { 0, kCurrentProcess };

#define PSN_EQ_P(psn0, psn1)                      \
    ((psn0).highLongOfPSN == (psn1).highLongOfPSN \
     && (psn0).lowLongOfPSN == (psn1).lowLongOfPSN)

static process_info_t *new_process()
{
    process_info_t *p = new process_info_t;
    p->serial_number.highLongOfPSN = 0;
    p->serial_number.lowLongOfPSN = next_free_psn++;
    p->launch_ticks = TickCount();
    process_info_t **pp = &process_info_list;
    while(*pp)
        pp = &(*pp)->next;
    *pp = p;
    return p;
}

static void forget_process(process_info_t *p)
{
    for(process_info_t **pp = &process_info_list; *pp; pp = &(*pp)->next)
        if(*pp == p)
        {
            *pp = p->next;
            break;
        }
}

static void hand_baton(process_info_t *to);

/* The first process: Executor's own thread. */
static void process_bootstrap()
{
    if(current_process_info)
        return;
    current_process_info = new_process();
    current_process_info->state = process_info_t::running;
    /* The default directory is per process (its volume is DefVCBPtr, in
       low memory): a launched application starts in its own folder. */
    ROMlib_process_register_state(&DefDirID, sizeof DefDirID);
    cpu_register_process_state();
    layer_order.push_back(current_process_info);
    front_process = current_process_info;
    /* It holds the baton from the start: its Thread Manager threads switch
       before any process does (8.6's Finder, the first process, yields to
       its threads at once). */
    hand_baton(current_process_info);
}

/* ── The switched world ── */

namespace
{
struct lm_range
{
    uint32_t addr;
    uint16_t len;
};
struct host_var
{
    void *p;
    size_t n;
};
}

static std::vector<lm_range> lm_ranges;
static size_t lm_bytes;
static size_t windowlist_offset; /* of WindowList in a saved world */
static std::vector<uint8_t> lowmem_template;
static std::vector<uint8_t> cpu_template;
static std::vector<syn68k_addr_t> traps_template;

static void save_traps(std::vector<syn68k_addr_t> &buf)
{
    buf.assign(tooltraptable, tooltraptable + NTOOLENTRIES);
    buf.insert(buf.end(), ostraptable, ostraptable + NOSENTRIES);
}

static void restore_traps(const std::vector<syn68k_addr_t> &buf)
{
    std::copy(buf.begin(), buf.begin() + NTOOLENTRIES, tooltraptable);
    std::copy(buf.begin() + NTOOLENTRIES, buf.end(), ostraptable);
}

static std::vector<host_var> &host_vars()
{
    static std::vector<host_var> vars;
    return vars;
}

void Executor::ROMlib_process_register_state(void *p, size_t n)
{
    host_vars().push_back({ p, n });
}

/* 7.5.5's 'lmem' -16458, should the System file lack it. */
static const uint8_t builtin_lmem[] = {
    0x00, 0x02, 0x00, 0x00, 0x01, 0x00, 0x00, 0x08, 0x00, 0x00, 0x01, 0x08,
    0x00, 0x08, 0x00, 0x00, 0x01, 0x14, 0x00, 0x01, 0x00, 0x00, 0x01, 0x5c,
    0x00, 0x02, 0x00, 0x00, 0x02, 0x78, 0x00, 0x01, 0x00, 0x00, 0x02, 0xf8,
    0x00, 0x04, 0x00, 0x00, 0x03, 0x16, 0x00, 0x22, 0x00, 0x00, 0x03, 0x1e,
    0x00, 0x08, 0x00, 0x00, 0x08, 0xe0, 0x00, 0xe4, 0x00, 0x00, 0x08, 0xf2,
    0x00, 0x04, 0x00, 0x00, 0x09, 0xda, 0x00, 0x08, 0x00, 0x00, 0x09, 0xe6,
    0x00, 0x32, 0x00, 0x00, 0x09, 0xf2, 0x00, 0x16, 0x00, 0x00, 0x0a, 0x26,
    0x00, 0x4c, 0x00, 0x00, 0x0a, 0x44, 0x00, 0x50, 0x00, 0x00, 0x0a, 0x98,
    0x00, 0x10, 0x00, 0x00, 0x0a, 0xec, 0x00, 0x01, 0x00, 0x00, 0x0b, 0x21,
    0x00, 0x04, 0x00, 0x00, 0x0b, 0x2a, 0x00, 0x04, 0x00, 0x00, 0x0b, 0x4c,
    0x00, 0x0c, 0x00, 0x00, 0x0b, 0x54, 0x00, 0x04, 0x00, 0x00, 0x0b, 0xa6,
    0x00, 0x06, 0x00, 0x00, 0x0b, 0xae, 0x00, 0x02, 0x00, 0x00, 0x0b, 0xaa,
    0x00, 0x3c, 0x00, 0x00, 0x0b, 0xc2, 0x00, 0x11, 0x00, 0x00, 0x0d, 0x32,
    0x00, 0x04, 0x00, 0x00, 0x0d, 0xcc, 0x00, 0x04, 0x00, 0x00, 0x0c, 0xc8,
    0x00, 0x00,
};

static void load_switch_list()
{
    if(!lm_ranges.empty())
        return;

    std::vector<uint8_t> data;
    INTEGER save_map = LM(CurMap);
    UseResFile(LM(SysMap));
    Handle h = Get1Resource("lmem"_4, -16458);
    UseResFile(save_map);
    if(h)
        data.assign((uint8_t *)*h, (uint8_t *)*h + GetHandleSize(h));
    else
        data.assign(builtin_lmem, builtin_lmem + sizeof builtin_lmem);

    for(size_t i = 0; i + 6 <= data.size(); i += 6)
    {
        uint16_t len = data[i] << 8 | data[i + 1];
        if(!len)
            break;
        uint32_t addr = data[i + 2] << 24 | data[i + 3] << 16 | data[i + 4] << 8 | data[i + 5];
        // The desk scrap lives in the system heap. Keep its ScrapStuff
        // and filename ($960..$97F) shared when switching applications,
        // including when loading the initial low memory for a new one.
        uint32_t end = addr + len;
        if(addr < 0x980 && end > 0x960)
        {
            if(addr < 0x960)
                lm_ranges.push_back({ addr, uint16_t(0x960 - addr) });
            if(end > 0x980)
                lm_ranges.push_back({ 0x980, uint16_t(end - 0x980) });
        }
        else
            lm_ranges.push_back({ addr, len });
    }
    lm_ranges.push_back({ 0x2AA, 4 }); /* ApplZone */
    lm_ranges.push_back({ 0x130, 4 }); /* ApplLimit */
    lm_ranges.push_back({ 0x9D6, 4 }); /* WindowList: the process's layer */
    /* Executor allocates these in the application's heap (7.5.5 shares
       them system-wide), so under Executor they belong to the process. */
    lm_ranges.push_back({ 0xCD0, 4 }); /* AuxWinHead */
    lm_ranges.push_back({ 0xCD4, 4 }); /* AuxCtlHead */
    lm_ranges.push_back({ 0xD50, 4 }); /* MenuCInfo */

    lm_bytes = 0;
    for(const lm_range &r : lm_ranges)
    {
        if(r.addr == 0x9D6)
            windowlist_offset = lm_bytes;
        lm_bytes += r.len;
    }
}

static void save_lowmem(std::vector<uint8_t> &buf)
{
    buf.resize(lm_bytes);
    size_t off = 0;
    for(const lm_range &r : lm_ranges)
    {
        memcpy(&buf[off], SYN68K_TO_US(r.addr), r.len);
        off += r.len;
    }
}

static void restore_lowmem(const std::vector<uint8_t> &buf)
{
    size_t off = 0;
    for(const lm_range &r : lm_ranges)
    {
        memcpy(SYN68K_TO_US(r.addr), &buf[off], r.len);
        off += r.len;
    }
}

static void share_system_part();

static void save_world(process_info_t *p)
{
    if(p == current_process_info)
        share_system_part();
    save_lowmem(p->lowmem);
    p->cpu.resize(syn68k_context_size());
    syn68k_save_context(p->cpu.data());
    p->ppc_exec.resize(getPowerCore().execContextSize());
    getPowerCore().saveExecContext(p->ppc_exec.data());
    save_traps(p->traps);
    p->host.clear();
    for(const host_var &v : host_vars())
        p->host.insert(p->host.end(), (uint8_t *)v.p, (uint8_t *)v.p + v.n);
    if(ROMlib_ae_private())
        p->ae_tables = ROMlib_ae_private()->appl_zone_tables;
    if(LM(ExpandMem))
        p->guest_ae_tables = LM(ExpandMem)->appl_zone_tables;
}

static void restore_world(process_info_t *p)
{
    restore_lowmem(p->lowmem);
    syn68k_restore_context(p->cpu.data());
    if(!p->ppc_exec.empty() && p->ppc_exec.size() == getPowerCore().execContextSize())
        getPowerCore().restoreExecContext(p->ppc_exec.data());
    restore_traps(p->traps);
    size_t off = 0;
    for(const host_var &v : host_vars())
    {
        /* State registered after this process was saved starts cleared. */
        if(off + v.n <= p->host.size())
            memcpy(v.p, &p->host[off], v.n);
        else
            memset(v.p, 0, v.n);
        off += v.n;
    }
    if(ROMlib_ae_private())
        ROMlib_ae_private()->appl_zone_tables = p->ae_tables;
    if(LM(ExpandMem))
        LM(ExpandMem)->appl_zone_tables = p->guest_ae_tables;
}

/* A new process's world: low memory and CPU as the first process had them
   before its launch, host state cleared. */
static void fresh_world(process_info_t *p)
{
    restore_lowmem(lowmem_template);
    syn68k_restore_context(cpu_template.data());
    restore_traps(traps_template);
    for(const host_var &v : host_vars())
        memset(v.p, 0, v.n);
    if(ROMlib_ae_private())
        ROMlib_ae_private()->appl_zone_tables = nullptr;
    if(LM(ExpandMem))
        LM(ExpandMem)->appl_zone_tables = nullptr;
}

void Executor::process_capture_template()
{
    process_bootstrap();
    load_switch_list();
    if(lowmem_template.empty())
    {
        save_lowmem(lowmem_template);
        cpu_template.resize(syn68k_context_size());
        syn68k_save_context(cpu_template.data());
        save_traps(traps_template);
    }
}

/* ── Layers ──
 * Each process's windows are its layer: its own window list (WindowList is
 * switched with the process).  The Window Manager works on the current
 * layer and asks here about the others: what the layers in front cover,
 * and to carry painting on into the layers behind.  A layer view lets it
 * look from another process's layer (LM(WindowList) is that process's
 * list meanwhile). */

/* MacPhoenix: 7.5.5's Layer Manager (LayerDispatch, $A829) sees the layers
 * as window records -- the current one's window list is WindowList, its
 * auxiliary window and control lists AuxWinHead and AuxCtlHead -- and lets
 * code make floating layers of its own: the Help Manager's balloon window
 * lives in one, in front of every process. A layer record here has what
 * Apple's has where code looks: +$4A $DEAD marks it, +$82 its parent,
 * +$86/+$8C its auxiliary lists, +$90 the next layer, +$94 its window
 * list, +$98 its refCon. Every process has a record too (for the Layer
 * Manager's answers; its list stays in low memory), and the root is the
 * parent of all. Floating layers are in front of the processes, in their
 * own order. The names of the selectors are guesses. */

enum
{
    layer_size = 0xA0,
    layer_mark = 0x4A,
    layer_parent = 0x82,
    layer_aux_win = 0x86,
    layer_aux_ctl = 0x8C,
    layer_next = 0x90,
    layer_windows = 0x94,
    layer_refcon = 0x98,
};
#define LAYER_FIELD(rec, off, T) (*(GUEST<T> *)((char *)(rec) + (off)))

static Ptr root_layer;
static std::vector<Ptr> floating_layers; /* front first */
static Ptr floating_current; /* the current layer, when it is a floating one */
/* The current process's lists while a floating layer is current. */
static GUEST<WindowPeek> process_list_stash;
static GUEST<AuxWinHandle> process_aux_win_stash;
static GUEST<AuxCtlHandle> process_aux_ctl_stash;
/* ... and its pending activate and deactivate events: a floating layer's
   windows (Control Strip's strip) are no application's, so showing one
   while its layer is current gives the application no activate event
   (SimpleSound, given one for the strip, took its refCon for its own
   data). */
static GUEST<WindowPtr> process_activate_stash, process_deactive_stash;
static bool root_current; /* SetCurLayer(root): FindWindow looks everywhere */
/* SetCurLayer to another process's layer: FindWindow looks at its windows
   (Apple's Drag Manager descends into the drop target's layer). */
static process_info_t *foreign_current;
/* The desktop layer (TakeDesktopLayer) and the process that took it. */
static WindowPtr desktop_layer;
static process_info_t *desktop_owner;
/* OSDispatch $19/$1A: no process switch at an event call while held. */
static int switch_hold;
/* No other process comes to the front while held (the Notification
   Manager's alert is up); background time goes on. */
static int front_hold;

namespace
{
struct Layer
{
    process_info_t *proc = nullptr;
    Ptr floating = nullptr;
    bool operator==(const Layer &o) const { return proc == o.proc && floating == o.floating; }
    bool operator!=(const Layer &o) const { return !(*this == o); }
    explicit operator bool() const { return proc || floating; }
};
}

static Ptr new_layer_record(Ptr parent, int32_t refcon)
{
    TheZoneGuard guard(LM(SysZone));
    Ptr rec = NewPtrSysClear(layer_size);
    if(!rec)
        return nullptr;
    LAYER_FIELD(rec, layer_mark, uint16_t) = 0xDEAD;
    LAYER_FIELD(rec, layer_parent, Ptr) = parent;
    LAYER_FIELD(rec, layer_refcon, int32_t) = refcon;
    return rec;
}

static Ptr root_layer_record()
{
    if(!root_layer)
        root_layer = new_layer_record(nullptr, 0);
    return root_layer;
}

static Ptr process_layer_record(process_info_t *p)
{
    if(!p->layer)
        p->layer = new_layer_record(root_layer_record(), 0);
    return p->layer;
}

static Layer current_layer()
{
    if(floating_current)
        return Layer{ nullptr, floating_current };
    return Layer{ current_process_info, nullptr };
}

static bool view_active;
static Layer view_layer;
static GUEST<WindowPeek> current_list_stash; /* while a view looks elsewhere */

static Layer viewer()
{
    return view_active ? view_layer : current_layer();
}

/* A layer's window list, wherever it is kept right now. */
static WindowPeek chain_of(Layer l)
{
    if(!l)
        return nullptr;
    if(l == viewer())
        return LM(WindowList);
    if(l == current_layer())
        return current_list_stash;
    if(l.floating)
        return LAYER_FIELD(l.floating, layer_windows, WindowPeek);
    if(l.proc == current_process_info)
        return process_list_stash; /* a floating layer is current */
    if(l.proc->lowmem.size() < windowlist_offset + 4)
        return nullptr;
    GUEST<WindowPeek> w;
    memcpy(&w, &l.proc->lowmem[windowlist_offset], sizeof w);
    return w;
}

static WindowPeek chain_of(process_info_t *p)
{
    return chain_of(Layer{ p, nullptr });
}

/* Front to back: the floating layers, then the processes. */
static std::vector<Layer> layer_sequence()
{
    std::vector<Layer> out;
    for(Ptr f : floating_layers)
        out.push_back(Layer{ nullptr, f });
    for(process_info_t *p : layer_order)
        out.push_back(Layer{ p, nullptr });
    return out;
}

namespace
{
struct LayerView
{
    bool saved_active;
    Layer saved_view;
    GUEST<WindowPeek> saved_list;

    explicit LayerView(Layer l)
        : saved_active(view_active), saved_view(view_layer), saved_list(LM(WindowList))
    {
        WindowPeek head = chain_of(l);
        if(!view_active)
            current_list_stash = LM(WindowList);
        view_active = true;
        view_layer = l;
        LM(WindowList) = head;
    }
    explicit LayerView(process_info_t *p)
        : LayerView(Layer{ p, nullptr })
    {
    }
    ~LayerView()
    {
        LM(WindowList) = saved_list;
        view_layer = saved_view;
        view_active = saved_active;
    }
};
}

static std::vector<Layer> layers_in_front_of(Layer v)
{
    std::vector<Layer> out;
    for(Layer l : layer_sequence())
    {
        if(l == v)
            break;
        out.push_back(l);
    }
    return out;
}

static std::vector<Layer> layers_behind(Layer v)
{
    std::vector<Layer> out;
    bool behind = false;
    for(Layer l : layer_sequence())
    {
        if(behind)
            out.push_back(l);
        if(l == v)
            behind = true;
    }
    return out;
}

static void subtract_layer(Layer l, RgnHandle rgn)
{
    for(WindowPeek w = chain_of(l); w; w = WINDOW_NEXT_WINDOW(w))
        if(WINDOW_VISIBLE(w))
            DiffRgn(rgn, WINDOW_STRUCT_REGION(w), rgn);
}

void Executor::ROMlib_layers_clip_above(RgnHandle rgn)
{
    if(!viewer())
        return;
    for(Layer l : layers_in_front_of(viewer()))
        subtract_layer(l, rgn);
}

bool Executor::ROMlib_layers_with_window(WindowPeek w, const std::function<void()> &f)
{
    for(Layer l : layer_sequence())
        for(WindowPeek x = chain_of(l); x; x = WINDOW_NEXT_WINDOW(x))
            if(x == w)
            {
                LayerView view(l);
                f();
                return true;
            }
    return false;
}

void Executor::ROMlib_layers_clip_below(RgnHandle rgn)
{
    if(!viewer())
        return;
    for(Layer l : layers_behind(viewer()))
        subtract_layer(l, rgn);
}

static Layer layer_of_record(Ptr rec);

/* PaintOne for each of a layer's windows that rh touches, front to back,
   taking their structures out of rh. */
static void paint_layer(Layer l, RgnHandle rh)
{
    LayerView view(l);
    for(WindowPeek w = LM(WindowList); w && !EmptyRgn(rh); w = WINDOW_NEXT_WINDOW(w))
    {
        if(!WINDOW_VISIBLE(w))
            continue;
        RgnHandle t = NewRgn();
        SectRgn(rh, WINDOW_STRUCT_REGION(w), t);
        if(!EmptyRgn(t))
        {
            PaintOne(w, rh);
            DiffRgn(rh, WINDOW_STRUCT_REGION(w), rh);
        }
        DisposeRgn(t);
    }
}

void Executor::ROMlib_layers_paint_behind(RgnHandle rh)
{
    if(!viewer())
        return;
    for(Layer l : layers_behind(viewer()))
    {
        if(EmptyRgn(rh))
            return;
        paint_layer(l, rh);
    }
}

void Executor::ROMlib_layers_paint_from(WindowPtr layer, RgnHandle rh)
{
    Layer from = layer_of_record((Ptr)layer); /* none: the root, every layer */
    bool started = !from;
    for(Layer l : layer_sequence())
    {
        if(l == from)
            started = true;
        if(!started)
            continue;
        if(EmptyRgn(rh))
            return;
        paint_layer(l, rh);
    }
}

void Executor::ROMlib_layers_calcvis_behind(RgnHandle rh)
{
    if(!viewer())
        return;
    for(Layer l : layers_behind(viewer()))
    {
        LayerView view(l);
        for(WindowPeek w = LM(WindowList); w; w = WINDOW_NEXT_WINDOW(w))
            if(WINDOW_VISIBLE(w))
                CalcVis(w);
    }
}

/* Every window's visible region, after the layers changed order. */
static void recalc_all_layers()
{
    for(Layer l : layer_sequence())
    {
        LayerView view(l);
        for(WindowPeek w = LM(WindowList); w; w = WINDOW_NEXT_WINDOW(w))
            if(WINDOW_VISIBLE(w))
                CalcVis(w);
    }
}

/* MacPhoenix: the screen changed size (displays.cpp). Every layer's
   windows whose title bar the new screen doesn't show move back onto it,
   as the Display Manager moves every application's (Display Manager aware
   or not: tests/guest/dmprobe); the desktop layer is the new GrayRgn; then
   every visible region and the whole screen again (update events for every
   window, the desktop repainted). */
void Executor::ROMlib_layers_screen_changed(const Rect &old_screen, const Rect &new_screen)
{
    auto move_windows = [&] {
        for(WindowPeek w = LM(WindowList); w; w = WINDOW_NEXT_WINDOW(w))
        {
            Rect s = (*WINDOW_STRUCT_REGION(w))->rgnBBox;
            if(EmptyRect(&s))
                continue;
            Point d = ROMlib_dm_window_offset(s, (*WINDOW_CONT_REGION(w))->rgnBBox.top,
                                              old_screen, new_screen);
            if(!d.h && !d.v)
                continue;
            /* MoveWindow's bookkeeping, without its painting: all of the
               screen is painted below */
            OffsetRgn(WINDOW_STRUCT_REGION(w), d.h, d.v);
            OffsetRgn(WINDOW_CONT_REGION(w), d.h, d.v);
            OffsetRgn(WINDOW_UPDATE_REGION(w), d.h, d.v);
            OffsetRect(&PORT_BOUNDS(w), -d.h, -d.v);
        }
    };
    std::vector<Layer> layers = layer_sequence();
    if(layers.empty())
        move_windows();     /* no Process Manager yet: the one list */
    for(Layer l : layers)
    {
        LayerView view(l);
        move_windows();
    }
    if(desktop_layer)   /* (its portRect: gd_update_all_ports, a screen-sized port) */
        CopyRgn(LM(GrayRgn), PORT_VIS_REGION(desktop_layer));
    if(layers.empty())
        CalcVisBehind(LM(WindowList), LM(GrayRgn));
    else
        recalc_all_layers();
    RgnHandle all = NewRgn();
    RectRgn(all, &new_screen);
    ROMlib_layers_paint_from(nullptr, all);
    if(!EmptyRgn(all))
        PaintOne(nullptr, all);
    DisposeRgn(all);
}

/* The process whose layer has a window at pt (front first), else null; a
   floating layer's window counts as the current process's. */
static process_info_t *layer_at(Point pt)
{
    for(Layer l : layer_sequence())
    {
        for(WindowPeek w = chain_of(l); w; w = WINDOW_NEXT_WINDOW(w))
            if(WINDOW_VISIBLE(w) && PtInRgn(pt, WINDOW_STRUCT_REGION(w)))
                return l.proc ? l.proc : current_process_info;
    }
    return nullptr;
}

/* The visible window at pt in any layer, front first (FindWindow with the
   root layer current). */
WindowPeek Executor::ROMlib_layers_window_at(Point pt)
{
    for(Layer l : layer_sequence())
        for(WindowPeek w = chain_of(l); w; w = WINDOW_NEXT_WINDOW(w))
            if(WINDOW_VISIBLE(w) && PtInRgn(pt, WINDOW_STRUCT_REGION(w)))
                return w;
    return nullptr;
}

bool Executor::ROMlib_root_layer_current()
{
    return root_current;
}

INTEGER Executor::ROMlib_layers_find_window(Point pt, GUEST<WindowPtr> *window)
{
    bool saved = root_current;
    root_current = true;
    INTEGER part = FindWindow(pt, window);
    root_current = saved;
    return part;
}

static Layer layer_of_record(Ptr rec)
{
    if(!rec || rec == root_layer)
        return Layer{};
    for(Ptr f : floating_layers)
        if(f == rec)
            return Layer{ nullptr, f };
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(p->layer == rec)
            return Layer{ p, nullptr };
    return Layer{};
}

static Ptr record_of(Layer l)
{
    if(l.floating)
        return l.floating;
    if(l.proc)
        return process_layer_record(l.proc);
    return nullptr;
}

bool Executor::ROMlib_layer_p(WindowPtr w)
{
    if(!w || LAYER_FIELD(w, layer_mark, uint16_t) != 0xDEAD)
        return false;
    return (Ptr)w == root_layer || (bool)layer_of_record((Ptr)w);
}

/* SetCurLayer: the Window Manager works on this layer's lists. Only the
   current process's own layer and floating ones can be current here; the
   root (or nil) leaves the lists and makes FindWindow look everywhere. */
static void set_current_layer(Ptr rec)
{
    root_current = false;
    foreign_current = nullptr;
    if(!rec || rec == root_layer_record())
    {
        root_current = true;
        return;
    }
    Layer l = layer_of_record(rec);
    if(!l || l == current_layer() || view_active)
        return;
    if(floating_current)
    {
        LAYER_FIELD(floating_current, layer_windows, WindowPeek) = LM(WindowList);
        LAYER_FIELD(floating_current, layer_aux_win, AuxWinHandle) = LM(AuxWinHead);
        LAYER_FIELD(floating_current, layer_aux_ctl, AuxCtlHandle) = LM(AuxCtlHead);
        LM(WindowList) = process_list_stash;
        LM(AuxWinHead) = process_aux_win_stash;
        LM(AuxCtlHead) = process_aux_ctl_stash;
        LM(CurActivate) = process_activate_stash;
        LM(CurDeactive) = process_deactive_stash;
        floating_current = nullptr;
    }
    if(l.floating)
    {
        process_list_stash = LM(WindowList);
        process_aux_win_stash = LM(AuxWinHead);
        process_aux_ctl_stash = LM(AuxCtlHead);
        process_activate_stash = LM(CurActivate);
        process_deactive_stash = LM(CurDeactive);
        LM(WindowList) = LAYER_FIELD(l.floating, layer_windows, WindowPeek);
        LM(AuxWinHead) = LAYER_FIELD(l.floating, layer_aux_win, AuxWinHandle);
        LM(AuxCtlHead) = LAYER_FIELD(l.floating, layer_aux_ctl, AuxCtlHandle);
        floating_current = l.floating;
    }
    else if(l.proc != current_process_info)
        foreign_current = l.proc;
}

static WindowPtr current_layer_record()
{
    if(root_current)
        return (WindowPtr)root_layer_record();
    if(foreign_current)
        return (WindowPtr)process_layer_record(foreign_current);
    return (WindowPtr)record_of(current_layer());
}

bool Executor::ROMlib_layers_foreign_current()
{
    return foreign_current != nullptr;
}

WindowPeek Executor::ROMlib_layers_foreign_window_at(Point pt)
{
    if(!foreign_current)
        return nullptr;
    for(WindowPeek w = chain_of(foreign_current); w; w = WINDOW_NEXT_WINDOW(w))
        if(WINDOW_VISIBLE(w) && PtInRgn(pt, WINDOW_STRUCT_REGION(w)))
            return w;
    return nullptr;
}

WindowPtr Executor::C_GetRootLayer()
{
    Ptr root = root_layer_record();
    /* its first child: the front layer */
    std::vector<Layer> seq = layer_sequence();
    LAYER_FIELD(root, layer_windows, Ptr) = seq.empty() ? nullptr : record_of(seq[0]);
    return (WindowPtr)root;
}

/* A 7.6.1 Quadra answers $9E2: the layer TakeDesktopLayer made. */
OSErr Executor::C_GetDesktopLayer(GUEST<WindowPtr> *layer)
{
    *layer = desktop_layer ? desktop_layer : (WindowPtr)root_layer_record();
    return noErr;
}

OSErr Executor::C_NewLayer(GUEST<WindowPtr> *layer, Boolean visible, Boolean flag,
                           WindowPtr behind, int32_t refcon)
{
    (void)visible, (void)flag;
    Ptr rec = new_layer_record(root_layer_record(), refcon);
    *layer = (WindowPtr)rec;
    if(!rec)
        return memFullErr;
    auto pos = floating_layers.end(); /* nil: behind the others */
    if(behind == (WindowPtr)-1)
        pos = floating_layers.begin();
    else if(behind)
    {
        auto it = std::find(floating_layers.begin(), floating_layers.end(), (Ptr)behind);
        if(it != floating_layers.end())
            pos = it + 1;
    }
    floating_layers.insert(pos, rec);
    for(size_t i = 0; i < floating_layers.size(); i++)
        LAYER_FIELD(floating_layers[i], layer_next, Ptr)
            = i + 1 < floating_layers.size() ? floating_layers[i + 1] : nullptr;
    static bool said;
    if(!said)
    {
        said = true;
        fprintf(stderr, "[Executor] layers: a floating layer (refCon $%X)\n", (unsigned)refcon);
    }
    return noErr;
}

void Executor::ROMlib_dispose_layer(WindowPtr w)
{
    Ptr rec = (Ptr)w;
    if(rec == floating_current)
        set_current_layer(process_layer_record(current_process_info));
    floating_layers.erase(std::remove(floating_layers.begin(), floating_layers.end(), rec),
                          floating_layers.end());
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(p->layer == rec)
            p->layer = nullptr;
    DisposePtr(rec);
}

/* OSDispatch $48: a layer floating over every process's (8.6's Control
   Strip), behind the floating layers made before it. */
OSErr Executor::C_NewFloatLayer(GUEST<WindowPtr> *layer)
{
    return C_NewLayer(layer, true, false, nullptr, 0);
}

/* LayerDispatch -2: nil, as the G3's 8.6 answers (difftest proc). */
WindowPtr Executor::C_ActiveWindow()
{
    return nullptr;
}

Boolean Executor::C_IsLayer(WindowPtr w)
{
    return ROMlib_layer_p(w);
}

WindowPtr Executor::C_GetCurLayer()
{
    return current_layer_record();
}

WindowPtr Executor::C_LMGetCurLayer()
{
    return current_layer_record();
}

void Executor::C_SetCurLayer(WindowPtr layer)
{
    set_current_layer((Ptr)layer);
}

WindowPtr Executor::C_SwapCurLayer(WindowPtr layer)
{
    WindowPtr old = current_layer_record();
    set_current_layer((Ptr)layer);
    return old;
}

/* The layer a window is in (a layer's: its parent; nil: the current). */
WindowPtr Executor::C_GetWindowLayer(WindowPtr w)
{
    if(!w)
        return current_layer_record();
    if(ROMlib_layer_p(w))
        return LAYER_FIELD(w, layer_parent, WindowPtr);
    for(Layer l : layer_sequence())
        for(WindowPeek wp = chain_of(l); wp; wp = WINDOW_NEXT_WINDOW(wp))
            if(wp == (WindowPeek)w)
                return (WindowPtr)record_of(l);
    return current_layer_record();
}

WindowPtr Executor::C_GetParent(WindowPtr w)
{
    return C_GetWindowLayer(w);
}

/* The layer with a visible window at pt, front first. */
static Layer layer_with_window_at(Point pt)
{
    for(Layer l : layer_sequence())
        for(WindowPeek w = chain_of(l); w; w = WINDOW_NEXT_WINDOW(w))
            if(WINDOW_VISIBLE(w) && PtInRgn(pt, WINDOW_STRUCT_REGION(w)))
                return l;
    return Layer{};
}

/* LayerDispatch 6: a layer's first child. */
WindowPtr Executor::C_GetLayerWindowList(WindowPtr layer)
{
    Ptr rec = (Ptr)layer;
    if(!rec || rec == root_layer_record())
    {
        std::vector<Layer> seq = layer_sequence();
        return seq.empty() ? nullptr : (WindowPtr)record_of(seq[0]);
    }
    Layer l = layer_of_record(rec);
    if(!l)
        return nullptr;
    return (WindowPtr)chain_of(l);
}

/* LayerDispatch 7: FindWindow in the current layer. With the root current
   the child layer at the point is the answer (inContent), as Apple's. */
INTEGER Executor::C_FindWindowInLayer(Point pt, GUEST<WindowPtr> *window)
{
    if(!root_current)
        return FindWindow(pt, window);
    *window = nullptr;
    LONGINT pointaslong = ((LONGINT)pt.v << 16) | (unsigned short)pt.h;
    if(MBDFCALL(mbHit, 0, pointaslong) != -1)
        return inMenuBar;
    Layer l = layer_with_window_at(pt);
    if(!l)
        return inDesk;
    *window = (WindowPtr)record_of(l);
    return inContent;
}

/* LayerDispatch 19 (8.x): FindWindow in the front layer with a window at
   the point, whichever it is: the window itself, not its layer. */
INTEGER Executor::C_FindWindowInAnyLayer(Point pt, GUEST<WindowPtr> *window)
{
    *window = nullptr;
    LONGINT pointaslong = ((LONGINT)pt.v << 16) | (unsigned short)pt.h;
    if(MBDFCALL(mbHit, 0, pointaslong) != -1)
        return inMenuBar;
    Layer l = layer_with_window_at(pt);
    if(!l)
        return FindWindow(pt, window); /* inDesk (no processes yet: the current list) */
    LayerView view(l);
    return FindWindow(pt, window);
}

/* OSDispatch $4 follows the caller even when GetCurLayer selects
   a floating layer or another process's layer. */
WindowPtr Executor::C_GetLayer()
{
    return current_process_info ? (WindowPtr)process_layer_record(current_process_info) : nullptr;
}

/* OSDispatch $F: the layer whose window is under the point, nil if none. */
WindowPtr Executor::C_GetLayerAtPoint(Point pt)
{
    LONGINT pointaslong = ((LONGINT)pt.v << 16) | (unsigned short)pt.h;
    if(MBDFCALL(mbHit, 0, pointaslong) != -1)
        return nullptr;
    Layer l = layer_with_window_at(pt);
    return l ? (WindowPtr)record_of(l) : nullptr;
}

/* The process owning a layer record or a window; a floating layer's
   window counts as the current process's; the desktop layer's as its
   owner's. */
static process_info_t *process_of_layer_or_window(Ptr x)
{
    if(!x)
        return nullptr;
    if(desktop_layer && x == (Ptr)desktop_layer)
        return desktop_owner;
    if(ROMlib_layer_p((WindowPtr)x))
    {
        Layer l = layer_of_record(x);
        if(!l)
            return nullptr;
        return l.proc ? l.proc : current_process_info;
    }
    for(Layer l : layer_sequence())
        for(WindowPeek w = chain_of(l); w; w = WINDOW_NEXT_WINDOW(w))
            if(w == (WindowPeek)x)
                return l.proc ? l.proc : current_process_info;
    return nullptr;
}

/* OSDispatch $62. */
OSErr Executor::C_GetWindowProcess(WindowPtr window, ProcessSerialNumber *psn)
{
    process_info_t *p = process_of_layer_or_window((Ptr)window);
    if(!p)
    {
        if(psn)
            *psn = no_process;
        return procNotFound;
    }
    *psn = p->serial_number;
    return noErr;
}

/* OSDispatch $56. */
OSErr Executor::C_GetDesktopProcess(ProcessSerialNumber *psn)
{
    if(!desktop_owner)
        return -603; /* as Apple's: no desk owner */
    *psn = desktop_owner->serial_number;
    return noErr;
}

/* OSDispatch $19/$1A. */
void Executor::C_DisableSwitching()
{
    switch_hold++;
}

void Executor::ROMlib_process_hold_front(bool hold)
{
    if(hold)
        front_hold++;
    else if(front_hold > 0)
        front_hold--;
}

void Executor::C_EnableSwitching()
{
    if(switch_hold > 0)
        switch_hold--;
}

/* A long of a process's switched low memory, wherever it is kept. */
static uint32_t lowmem_long(process_info_t *p, uint32_t addr)
{
    if(p == current_process_info)
        return *(GUEST<uint32_t> *)SYN68K_TO_US(addr);
    size_t off = 0;
    for(const lm_range &r : lm_ranges)
    {
        if(addr >= r.addr && addr + 4 <= r.addr + r.len && p->lowmem.size() >= off + r.len)
        {
            GUEST<uint32_t> v;
            memcpy(&v, &p->lowmem[off + (addr - r.addr)], sizeof v);
            return v;
        }
        off += r.len;
    }
    return 0;
}

static bool has_updates(process_info_t *p);

/* An activate or deactivate waits for this process: live low memory for
   the running process (its saved image dates from the last switch, and
   would show a deactivate it has long handled), the image for the rest. */
static bool activate_pending(process_info_t *p)
{
    if(p == current_process_info)
        return LM(CurActivate) != nullptr || LM(CurDeactive) != nullptr;
    return lowmem_long(p, 0xA64) /* CurActivate */
        || lowmem_long(p, 0xA68); /* CurDeactive */
}

/* An event waits for this process. With its_call, only one the event
   call it is making can take (its mask): counting one it cannot take,
   such as an Apple event while it sits in a modal dialog, would keep it
   running for good. Without, any: a parked process gets a turn for it,
   since the call it parked in may be a narrow EventAvail with the
   WaitNextEvent that takes it next (the Finder, answering an applet). */
static bool wants_event(process_info_t *p, bool its_call = false)
{
    INTEGER m = its_call ? p->event_mask : (INTEGER)-1;
    return ((m & updateMask) && has_updates(p))
        || ((m & app4Mask /* osMask */) && p->os_event_pending)
        || ((m & highLevelEventMask) && ROMlib_hle_pending(&p->serial_number))
        || ((m & activMask) && activate_pending(p));
}

/* Something waits for this process's next event call: an event, or the
   null event a SIZE canBackground process gets once its sleep runs out.
   This decides whether a process behind is given a slice. How long it
   keeps one is the event hook's business (only events its call can take,
   and a few calls at most): a process in a GetNextEvent loop, such as
   Executor's ModalDialog, never moves its wake tick. */
static bool wants_time(process_info_t *p)
{
    if(p->coff_step) return false; // driven by the UNIX scheduler at event boundaries
    return wants_event(p)
        || ((p->mode & 0x1000) && (int32_t)(TickCount() - p->wake_tick) >= 0);
}

static bool has_updates(process_info_t *p)
{
    for(WindowPeek w = chain_of(p); w; w = WINDOW_NEXT_WINDOW(w))
        if(WINDOW_VISIBLE(w) && !EmptyRgn(WINDOW_UPDATE_REGION(w)))
            return true;
    return false;
}

/* The desktop's process, the Finder: the first one listed that can come to
   the front. The background-only applications the system launched are
   listed ahead of it (launch_background_app), and one brought to the
   front has no menu bar (Folder Actions: the next click crashed). */
static process_info_t *desktop_process()
{
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(!(p->mode & 0x0400)) /* SIZE onlyBackground */
            return p;
    return process_info_list;
}

static void raise_layer(process_info_t *p)
{
    layer_order.erase(std::remove(layer_order.begin(), layer_order.end(), p), layer_order.end());
    layer_order.insert(layer_order.begin(), p);
}

/* ── The baton ──
 * Processes and Thread Manager threads are coroutines on the one host
 * thread Executor runs on; the first process's main thread is that
 * thread's own stack (the root). Exactly one context runs: pm_running's
 * running thread (turn()). A context that is not it waits by yielding, and
 * only the root resumes: waiting, it runs whoever's turn it is until its
 * own comes back. So a context may hand over from any depth, even from a
 * dialog filter that C++ ModalDialog called, and its C++ and 68k frames
 * stay on its stack meanwhile. The 68k core's state is switched with the
 * process's world or the thread's context (syn68k_save_context). */

static process_info_t *pm_running;
static std::vector<process_info_t *> reap_list;
static mco_coro *running_thread_coro(struct pm_thread *t);

/* The coroutine whose turn it is; null for the root. */
static mco_coro *turn()
{
    process_info_t *p = pm_running;
    if(p->running_thread && p->running_thread != p->main_thread)
        return running_thread_coro(p->running_thread);
    return p->co;
}

static void hand_baton(process_info_t *to)
{
    pm_running = to;
}

/* Until it is the calling context's turn: the running context's own
   (mco_running(), null for the root). The routine being served
   (traps::served_entry, what a full heap's fallback goes by) is the
   context's own: whoever ran meanwhile, a process or a Thread Manager
   thread, leaves it as it was here. */
static void wait_turn()
{
    const traps::Entrypoint *served = traps::served_entry;
    mco_coro *me = mco_running();
    if(me)
    {
        while(turn() != me)
            mco_yield(me);
        traps::served_entry = served;
        return;
    }
    for(mco_coro *next; (next = turn()) != nullptr;)
    {
        mco_result r = mco_resume(next);
        if(r != MCO_SUCCESS)
        {
            fprintf(stderr, "[Process Manager] cannot resume a %s coroutine: %s\n",
                    mco_status(next) == MCO_DEAD ? "finished" : "running",
                    mco_result_description(r));
            gui_fatal("process switch to a context that cannot run");
        }
    }
    traps::served_entry = served;
}

/* ── Process coroutines ──
 * Guest code is handed pointers into the C++ frames of the Toolbox code it
 * calls (an EventRecord on the stack...), so the stacks come from memory
 * the guest can address (syn68k_alloc_low, window 1), as Executor's own
 * thread's does. */

static const size_t stack_size = 4 * 1024 * 1024;

static void *coro_alloc(size_t size, void *)
{
    void *p = syn68k_alloc_low(size);
    memset(p, 0, size);
    return p;
}

static void coro_free(void *p, size_t size, void *)
{
    syn68k_free_low(p, size);
}

/* A coroutine running body: a process's life, or a Thread Manager
   thread's. It first runs when the root resumes it. */
static mco_coro *new_coro(std::function<void()> *body)
{
    mco_desc desc = mco_desc_init([](mco_coro *co) {
        (*(std::function<void()> *)mco_get_user_data(co))();
    }, stack_size);
    desc.user_data = body;
    desc.alloc_cb = coro_alloc;
    desc.dealloc_cb = coro_free;
    mco_coro *co;
    if(mco_create(&co, &desc) != MCO_SUCCESS)
        gui_fatal("cannot make a coroutine for a process or thread");
    return co;
}

static void free_coro(mco_coro *co)
{
    auto *body = (std::function<void()> *)mco_get_user_data(co);
    mco_destroy(co);
    delete body;
}

static void process_body(process_info_t *p);

static void start_coro(process_info_t *p)
{
    p->co = new_coro(new std::function<void()>([p]() { process_body(p); }));
}

/* Coroutines of processes that quit, collected once someone else runs. */
static void reap_dead()
{
    for(process_info_t *p : reap_list)
    {
        free_coro(p->co);
        delete p;
    }
    reap_list.clear();
}

std::string Executor::ROMlib_front_process_name()
{
    std::lock_guard<std::mutex> lk(front_name_mutex);
    return front_name;
}

std::vector<ROMlib_process_entry> Executor::ROMlib_process_entries()
{
    std::vector<ROMlib_process_entry> out;
    for(process_info_t *p = process_info_list; p; p = p->next)
    {
        if(!p->name[0] || p->state == process_info_t::fresh)
            continue; /* not launched yet */
        ROMlib_process_entry e;
        e.psn = p->serial_number;
        memcpy(e.name, p->name, p->name[0] + 1);
        e.icon = p->icon;
        e.current = p == current_process_info;
        out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const ROMlib_process_entry &a, const ROMlib_process_entry &b) {
        return IUCompString(a.name, b.name) < 0;
    });
    return out;
}

bool Executor::ROMlib_process_with_signature(OSType sig, ProcessSerialNumber *psn)
{
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(p->signature == sig && p->state != process_info_t::dead)
        {
            *psn = p->serial_number;
            return true;
        }
    return false;
}

/* The process has QuickDraw: its A5 world's first long points at its
   QuickDraw globals (InitGraf). A faceless one may never call InitGraf (a
   PowerPC tool that only writes a file); what draws in its world (GetPort)
   would follow a nil pointer. */
static bool has_quickdraw()
{
    uint32_t a5 = guest_cast<uint32_t>(LM(CurrentA5));
    return a5 && *ptr_from_longint<GUEST<uint32_t> *>(a5) != 0u;
}

/* Back on our thread after a switch: our world is in place. */
static void resumed()
{
    reap_dead();
    process_info_t *me = current_process_info;
    bool qd = has_quickdraw();
    ROMlib_app_menu_update();
    /* The menu bar is the front process's: a process given background
       time must not paint its own over it (Disk Copy's flickered over
       Finder's at every slice), and the front process back from lending
       time to one repaints it only if someone else's is up (every slice
       repainted it, 20 times a second with BridgeAgent in the background). */
    if(qd && me == front_process && ROMlib_menubar_drawn != LM(MenuList))
        DrawMenuBar();
    if(qd && me->uncovered)
    {
        /* What the process that quit covered: the desktop and our windows. */
        RgnHandle rgn = me->uncovered;
        me->uncovered = nullptr;
        if(LM(WindowList))
        {
            PaintBehind(LM(WindowList), rgn);
            CalcVisBehind(LM(WindowList), rgn);
        }
        else
            PaintOne(nullptr, rgn);
        DisposeRgn(rgn);
        if(me == front_process)
            DrawMenuBar();
    }
    if(qd && me->raised)
    {
        /* Brought to the front: redraw what the layers in front covered. */
        RgnHandle rgn = me->raised;
        me->raised = nullptr;
        recalc_all_layers();
        for(WindowPeek w = LM(WindowList); w && !EmptyRgn(rgn); w = WINDOW_NEXT_WINDOW(w))
        {
            if(!WINDOW_VISIBLE(w))
                continue;
            RgnHandle t = NewRgn();
            SectRgn(rgn, WINDOW_STRUCT_REGION(w), t);
            if(!EmptyRgn(t))
            {
                PaintOne(w, rgn);
                DiffRgn(rgn, WINDOW_STRUCT_REGION(w), rgn);
            }
            DisposeRgn(t);
        }
        DisposeRgn(rgn);
    }
    if(me->activate_pending)
    {
        me->activate_pending = false;
        if(WindowPtr w = qd ? FrontWindow() : nullptr)
        {
            HiliteWindow(w, true);
            if(!(me->mode & 0x0800)) /* SIZE doesActivateOnFGSwitch */
                LM(CurActivate) = w;
        }
        if(me->mode & 0x4000) /* SIZE acceptSuspendResumeEvents */
        {
            me->os_event_pending = true;
            me->os_event_message = 1 << 24 | 1; /* resume */
        }
    }
    if(me->died_pending)
    {
        /* 'aevt'/'obit' (kAEApplicationDied), as 7.5.5's Process Manager
           posts it: the dead process's serial number and its error. */
        me->died_pending = false;
        struct
        {
            GUEST<OSType> signature;
            GUEST<int16_t> major, minor;
            GUEST<OSType> marker;
            GUEST<OSType> err_key, err_type;
            GUEST<int32_t> err_size;
            GUEST<int32_t> err;
            GUEST<OSType> psn_key, psn_type;
            GUEST<int32_t> psn_size;
            GUEST<uint32_t> psn_high, psn_low;
        } msg = { "aevt"_4, 1, 1, ";;;;"_4,
                  "errn"_4, "long"_4, 4, 0,
                  "psn "_4, "psn "_4, 8, me->died.highLongOfPSN, me->died.lowLongOfPSN };
        static_assert(sizeof msg == 48);

        EventRecord evt = {};
        evt.what = kHighLevelEvent;
        evt.message = "aevt"_4;
        GUEST<uint32_t> id = "obit"_4;
        memcpy(&evt.where, &id, sizeof id);
        ProcessSerialNumber to = me->serial_number; /* guest-visible */
        PostHighLevelEvent(&evt, (Ptr)&to, 0, (Ptr)&msg, sizeof msg,
                           0x8000 /* receiverIDisPSN */);
    }
}

/* Called by the running process, on its own thread. */
static void switch_to(process_info_t *to)
{
    process_info_t *me = current_process_info;
    if(to == me)
        return;

    save_world(me);
    me->state = process_info_t::parked;
    current_process_info = to;
    if(to->state == process_info_t::fresh)
        start_coro(to);
    else
    {
        restore_world(to);
        to->state = process_info_t::running;
    }
    hand_baton(to);
    wait_turn();
    resumed();
}

bool Executor::process_in_other_partition(uint32_t addr)
{
    for(process_info_t *q = process_info_list; q; q = q->next)
        if(q != current_process_info && q->partition && *q->partition)
        {
            uint32_t lo = US_TO_SYN68K((Ptr)*q->partition);
            if(addr >= lo && addr - lo < q->partition_size)
                return true;
        }
    return false;
}

/* Remove what a process leaves in system-wide queues: VBL and Time Manager
   tasks living in its partition. */
static void remove_tasks_in(Ptr lo, Ptr hi)
{
    auto inside = [lo, hi](void *p) { return (Ptr)p >= lo && (Ptr)p < hi; };
    VBLTaskPtr next_vbl;
    for(VBLTaskPtr v = (VBLTaskPtr)LM(VBLQueue).qHead; v; v = next_vbl)
    {
        next_vbl = (VBLTaskPtr)v->qLink;
        if(inside(v))
            VRemove(v);
    }
}

uintptr_t Executor::ROMlib_process_key()
{
    return (uintptr_t)current_process_info;
}

/* What system-wide lists hold in [lo, hi) of a quitting process's memory:
   its fallback blocks in the System heap (fullheap.cpp), as for its
   partition. A global component whose code is there goes too; components
   it owned have gone already. */
static void release_range(uint32_t lo, uint32_t hi)
{
    remove_tasks_in((Ptr)SYN68K_TO_US(lo), (Ptr)SYN68K_TO_US(hi));
    ProcessSerialNumber none = {};
    ROMlib_movies_process_exit(lo, hi);
    ROMlib_sound_process_exit(lo, hi);
    ROMlib_ppc_process_exit(lo, hi);
    ROMlib_components_process_exit(&none, lo, hi);
    ROMlib_ot_process_exit(lo, hi);
    ROMlib_cfm_process_exit(lo, hi);
    ROMlib_forget_ports_in(lo, hi);
}

/* The current process quits: tidy up, switch to its launcher (or the
   first process) and let the coroutine end. */
static void exit_current()
{
    process_info_t *me = current_process_info;

    /* Its drag handlers, while its world is still in place. */
    ROMlib_drag_process_exit();
    if(desktop_owner == me)
        desktop_owner = nullptr;

    /* The screen its windows covered. */
    // A windowless background COFF job has covered no part of the
    // desktop. An empty update here still makes Finder repaint its menus.
    RgnHandle uncovered = nullptr;
    if(!me->coff_step || LM(WindowList))
    {
        TheZoneGuard guard(LM(SysZone));
        uncovered = NewRgn();
    }
    for(WindowPeek w = LM(WindowList); w; w = WINDOW_NEXT_WINDOW(w))
    {
        if(WINDOW_VISIBLE(w))
            UnionRgn(WINDOW_STRUCT_REGION(w), uncovered, uncovered);
        /* Host-side records of its windows (palettes) go with them. */
        pm_window_closed((WindowPtr)w);
    }
    LM(WindowList) = nullptr;

    /* Its resource files: everything above the System file and the
       system-mode files that sit right above it. */
    while(LM(TopMapHndl) && (*(resmaphand)LM(TopMapHndl))->resfn != LM(SysMap)
          && !ROMlib_system_resource_file_p((*(resmaphand)LM(TopMapHndl))->resfn))
        CloseResFile((*(resmaphand)LM(TopMapHndl))->resfn);

    uint32_t part_lo = 0, part_hi = 0;
    if(me->partition)
    {
        Ptr lo = *me->partition;
        part_lo = US_TO_SYN68K(lo);
        part_hi = part_lo + me->partition_size;
        remove_tasks_in(lo, lo + me->partition_size);
        TheZoneGuard guard(ROMlib_pm_zone);
        HUnlock(me->partition);
        DisposeHandle(me->partition);
        me->partition = nullptr;
    }

    if(me->icon)
        DisposeIconSuite(me->icon, true);
    me->icon = nullptr;
    layer_order.erase(std::remove(layer_order.begin(), layer_order.end(), me), layer_order.end());
    if(me->layer)
        DisposePtr(me->layer);
    me->layer = nullptr;
    if(pending_front == me)
        pending_front = nullptr;
    forget_process(me);
    ROMlib_hle_forget(&me->serial_number);
    ROMlib_movies_process_exit(part_lo, part_hi);
    ROMlib_sound_process_exit(part_lo, part_hi);
    ROMlib_ppc_process_exit(part_lo, part_hi);
    ROMlib_components_process_exit(&me->serial_number, part_lo, part_hi);
    ROMlib_ot_process_exit(part_lo, part_hi);
    ROMlib_cfm_process_exit(part_lo, part_hi);
    ROMlib_forget_ports_in(part_lo, part_hi);
    /* A GetNextEvent filter it put in and left there (the chain is the
       system's and outlives it): the chain ends there now. */
    uint32_t gne = guest_cast<syn68k_addr_t>(LM(jGNEFilter));
    if(gne >= part_lo && gne < part_hi)
        LM(jGNEFilter) = (ProcPtr)&stub_GNEFilterEnd;
    /* The Toolbox's allocations it made in the System heap when its heap
       was full go with it (docs/executor/FullHeap.md). */
    ROMlib_full_heap_process_exit((uintptr_t)me, release_range);
    me->state = process_info_t::dead;
    reap_list.push_back(me);

    process_info_t *launcher = nullptr;
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(PSN_EQ_P(p->serial_number, me->launcher))
            launcher = p;
    // A COFF turn returns to the process that lent it the Mac. Sending
    // that process an obit makes Finder look up a launch it never made.
    auto next = me->coff_caller ? me->coff_caller : launcher;
    if(!next)
        next = desktop_process();

    if(front_process == me)
    {
        raise_layer(next);
        front_process = next;
        next->modal_front = false; /* known again at its next event call */
        next->activate_pending = true;
    }
    current_process_info = next;
    restore_world(next);
    next->state = process_info_t::running;
    next->uncovered = uncovered;
    if(next == launcher && (next->mode & 0x0100)) /* SIZE acceptAppDiedEvents */
    {
        next->died_pending = true;
        next->died = me->serial_number;
    }
    publish_front_name();
    hand_baton(next);
}

static void threads_shutdown(process_info_t *p);

// One automation session, one active hybrid. Its UNIX CPU remains owned
// by the session. The Process Manager owns its Mac partition and stack.
constexpr unsigned coff_above_a5 = 32;
static process_info_t *coff_process;

bool Executor::process_is_coff()
{
    return coff_process && current_process_info == coff_process;
}

static void bring_to_front(process_info_t *);
static bool front_window_modal();

void Executor::process_coff_request_front()
{
    if(process_is_coff()) coff_process->coff_raise = true;
}

void Executor::process_coff_step(const std::string &name, std::function<bool()> step)
{
    process_bootstrap();
    if(!coff_process)
    {
        if(!step) return;
        auto p = new_process();
        p->own_thread = true;
        p->name[0] = std::min<size_t>(31, name.size());
        memcpy(p->name + 1, name.data(), p->name[0]);
        p->type = "COFF"_4;
        p->launcher = system_process;
        p->mode = 0x0400; // background during startup
        layer_order.push_back(p);
        coff_process = p;
    }
    auto p = coff_process;
    p->coff_step = step ? std::move(step) : [] { return false; };
    p->coff_caller = current_process_info;
    switch_to(p);
    // ShowWindow stopped before advancing the guest PC. Raise the layer
    // from its caller's world, after the UNIX CPU and trap have yielded.
    if(coff_process == p && p->coff_raise && current_process_info == front_process
       && !front_hold && !switch_hold && !front_window_modal())
    {
        p->coff_raise = false;
        p->mode &= ~0x0400;
        bring_to_front(p);
    }
}

/* A process's life, on its coroutine. */
static void process_body(process_info_t *p)
{
    wait_turn();
    traps::served_entry = nullptr; /* its own code runs, serving nothing */
    fresh_world(p);
    if(p->appl_scratch_set)
        memcpy(LMGetApplScratch(), p->appl_scratch, sizeof p->appl_scratch);
    p->state = process_info_t::running;
    try
    {
        if(p->coff_step)
        {
            memcpy(LMGetCurApName(), p->name, p->name[0] + 1);
            process_layout_partition(p->name);
            p->size = p->partition_size;
            EM_A5 = US_TO_SYN68K(LMGetCurrentA5());
            EM_A7 = US_TO_SYN68K(LMGetCurStackBase());
            LM(TheZone) = LM(ApplZone);
            memset(SYN68K_TO_US(EM_A5 - sizeof(QDGlobals)), 0, sizeof(QDGlobals) + coff_above_a5);
            while(p->coff_step())
                switch_to(p->coff_caller);
        }
        else if(p->desk_accessory)
            ROMlib_run_desk_accessory(&p->app, p->da_name[0] ? p->da_name : nullptr);
        else if(p->control_panel)
            ROMlib_run_control_panel(&p->app);
        else
            ROMlib_launch_process(&p->app);
    }
    catch(const ExitToShellException &)
    {
    }
    if(p == coff_process) coff_process = nullptr;
    threads_shutdown(p);
    exit_current();
}

bool Executor::ROMlib_process_open_event_posted()
{
    return current_process_info && current_process_info->posted_open_event;
}

bool Executor::ROMlib_process_has_thread()
{
    return current_process_info && current_process_info->own_thread;
}

/* The front process steps back: its front window is unhilited (7.5.5's
   Process Manager does this itself), a deactivate event follows unless the
   application handles that on suspend (SIZE doesActivateOnFGSwitch), and
   it gets a suspend event (SIZE acceptSuspendResumeEvents). */
static void step_back(process_info_t *p)
{
    if(WindowPtr w = FrontWindow())
    {
        HiliteWindow(w, false);
        if(!(p->mode & 0x0800))
            LM(CurDeactive) = w;
    }
    if(p->mode & 0x4000)
    {
        p->os_event_pending = true;
        p->os_event_message = 1 << 24; /* suspend */
    }
}

/* Major switch, from the front process: q comes to the front. */
static void bring_to_front(process_info_t *q)
{
    step_back(current_process_info);
    RgnHandle covered;
    {
        TheZoneGuard guard(LM(SysZone));
        covered = NewRgn();
    }
    for(Layer l : layers_in_front_of(Layer{ q, nullptr }))
        for(WindowPeek w = chain_of(l); w; w = WINDOW_NEXT_WINDOW(w))
            if(WINDOW_VISIBLE(w))
                UnionRgn(WINDOW_STRUCT_REGION(w), covered, covered);
    raise_layer(q);
    front_process = q;
    publish_front_name();
    q->modal_front = false;
    q->raised = covered;
    q->activate_pending = true;
    switch_to(q);
}

static void quit_all_step();

/* The process whose window (or the desktop, Finder's) is under a click at
   pt, if it is another one that is parked; null otherwise. */
static process_info_t *click_elsewhere(process_info_t *me, Point pt)
{
    if(pt.v < LM(MBarHeight))
        return nullptr;
    process_info_t *hit = layer_at(pt);
    if(!hit)
        hit = desktop_process();
    if(hit && hit != me && hit->state == process_info_t::parked)
        return hit;
    return nullptr;
}

/* The current process's front window is a modal dialog (DialogDispatch
   1's class dBoxProc); movable modal ones let the user switch. Asked in
   the process's own world: a window's variant is in its auxiliary record,
   and those are per process. */
static bool front_window_modal()
{
    GUEST<INTEGER> modal_class;
    C_GetWindowModalClass(FrontWindow(), &modal_class);
    return modal_class == dBoxProc;
}

/* Every event call: where processes switch, as 7.5.5's Process Manager
   does in GetNextEvent/WaitNextEvent/EventAvail. */
void Executor::ROMlib_process_event_hook(INTEGER mask)
{
    process_info_t *me = current_process_info;
    if(!me)
        return;
    me->event_mask = mask;
    publish_front_name();
    if(switch_hold > 0)
        return;
    quit_all_step();
    if(me == front_process && (mask & (mDownMask | keyDownMask)))
        ROMlib_notify_poll();

    /* As a 7.6.1 Quadra: no process comes to the front over a modal
       dialog (dBoxProc: an alert, SimpleText's "Save changes?"); one
       launched meanwhile starts behind the front process and comes
       forward once the dialog is gone. */
    if(me == front_process)
        me->modal_front = front_window_modal();
    bool modal = front_process && front_process->modal_front;

    if(pending_launch && !front_hold)
    {
        /* A process just launched comes to the front. */
        process_info_t *p = pending_launch;
        pending_launch = nullptr;
        if(p->mode & 0x0400) /* SIZE onlyBackground */
        {
            /* A background-only application (the Microsoft OLE
               Extension) never comes to the front: it starts behind. */
            layer_order.push_back(p);
            switch_to(p);
            return;
        }
        if(modal)
        {
            auto it = std::find(layer_order.begin(), layer_order.end(), me);
            layer_order.insert(it == layer_order.end() ? it : it + 1, p);
            pending_front = p;
            switch_to(p);
            return;
        }
        step_back(me);
        raise_layer(p);
        front_process = p;
        publish_front_name();
        switch_to(p);
        return;
    }

    if(me != front_process)
    {
        /* Background time: back to the front once we are up to date, or
           after a few event calls whatever is left: an event the process
           never takes (an update for a window its modal dialog ignores)
           must not keep it running for good. */
        if(!wants_event(me, true) || ++me->background_calls > 4)
        {
            me->background_calls = 0;
            // The host poll supplies the COFF turn and its return target.
            if(!front_process->coff_step) switch_to(front_process);
        }
        return;
    }

    /* ... and at a call with nothing waiting for the front process, a few
       calls at most (an update its modal loop never takes): SimpleText,
       its "Save changes?" cancelled, takes the Quit waiting for it and
       asks again before the process launched behind it comes forward. */
    if(pending_front && !front_hold && !modal
       && (!wants_event(me, true) || ++me->front_waits > 4))
    {
        me->front_waits = 0;
        process_info_t *q = pending_front;
        pending_front = nullptr;
        if(q != me)
        {
            bring_to_front(q);
            return;
        }
    }

    /* A puppet-string Quit: the click in the menu bar, once the process
       asks for mouse downs; its MenuSelect answers File > Quit. */
    if(me->puppet_quit && (mask & mDownMask))
    {
        me->puppet_quit = false;
        me->puppet_menu = true;
        GUEST<EvQElPtr> qp;
        if(PPostEvent(mouseDown, 0, &qp) == noErr && qp)
        {
            qp.get()->evtQWhere.v = 1;
            qp.get()->evtQWhere.h = 2;
        }
        return;
    }

    /* A click in another process's window (or on the desktop, which is
       Finder's) brings that process to the front.  It keeps the click if
       its SIZE says getFrontClicks. */
    EventRecord evt;
    if(!front_hold && !modal && OSEventAvail(mDownMask, &evt))
    {
        if(process_info_t *hit = click_elsewhere(me, evt.where.get()))
        {
            if(!(hit->mode & 0x0200))
                GetOSEvent(mDownMask, &evt);
            bring_to_front(hit);
            return;
        }
    }

    /* Minor switch: a process behind with something waiting gets time,
       the one that had it least recently first, so one that always wants
       time (an event it never takes) cannot starve the others. */
    process_info_t *next = nullptr;
    for(process_info_t *p : layer_order)
        if(p != me && p->state == process_info_t::parked && wants_time(p)
           && (!next || p->last_slice < next->last_slice))
            next = p;
    if(next)
    {
        static uint32_t slices;
        next->last_slice = ++slices;
        switch_to(next);
    }
}

/* GetNextEvent took a mouse-down for the front process: the click may have
   reached the queue after ROMlib_process_event_hook looked (the host posts
   input while the call runs), so it is checked again here. A click in
   another process's window brings that process to the front, which gets
   the click only if its SIZE says getFrontClicks; true: the caller's
   event is no longer its own. A click in the Finder's background alert
   went to BridgeAgent, which ignored it, and the Finder stayed blocked. */
bool Executor::ROMlib_process_click_taken(EventRecord *evt)
{
    process_info_t *me = current_process_info;
    if(!me || me != front_process || front_hold || switch_hold > 0 || evt->what != mouseDown)
        return false;
    process_info_t *hit = click_elsewhere(me, evt->where.get());
    if(!hit)
        return false;
    if(hit->mode & 0x0200)
    {
        GUEST<EvQElPtr> qp;
        if(PPostEvent(mouseDown, evt->message, &qp) == noErr && qp)
        {
            qp.get()->evtQWhere = evt->where;
            qp.get()->evtQModifiers = evt->modifiers;
        }
    }
    bring_to_front(hit);
    return true;
}

/* MacPhoenix (status: stand-in). On 7.5.5 Finder opens the items in Startup
   Items once it is up, from an Apple event handler of its own. Under
   Executor it gets its 'oapp' but never opens them, and what it checks is
   not found yet; so when Finder is front and idle in its event loop, the
   applications there (or that aliases there resolve to) are launched for
   it, one per call, with Finder as their launcher. Documents are left. */
static bool startup_items_listed;
static std::vector<FSSpec> startup_items;

static void list_startup_items()
{
    startup_items_listed = true;
    GUEST<INTEGER> vref;
    GUEST<LONGINT> dirid;
    if(FindFolder(-32768 /* kOnSystemDisk */, kStartupFolderType, false, &vref, &dirid) != noErr)
        return;
    for(INTEGER i = 1;; i++)
    {
        Str255 name;
        CInfoPBRec pb = {};
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vref;
        pb.hFileInfo.ioDirID = dirid;
        pb.hFileInfo.ioFDirIndex = i;
        if(PBGetCatInfo(&pb, false) != noErr)
            break;
        if(pb.hFileInfo.ioFlAttrib & 0x10 /* a folder */)
            continue;
        FSSpec spec;
        if(FSMakeFSSpec(vref, dirid, name, &spec) != noErr)
            continue;
        Boolean folder, alias;
        if(ResolveAliasFile(&spec, true, &folder, &alias) != noErr || folder)
            continue;
        FInfo fi;
        if(FSpGetFInfo(&spec, &fi) == noErr && fi.fdType == "APPL"_4)
            startup_items.push_back(spec);
    }
}

/* MacPhoenix (status: stand-in for the order). The Process Manager starts
   the Extensions folder's background-only applications ('appe') after the
   INITs, before the Finder: on the G3's 8.6 GetNextProcess lists Control
   Strip Extension and Folder Actions first, launched by the system
   (tests/guest/difftest proc). The Finder is Executor's first process, so
   they are launched at its first idle event calls, one per call, and put
   ahead of it in the list with the system as their launcher. The
   extension policy decides which: a disabled one is not in Extensions. */
static bool background_apps_listed;
static std::vector<FSSpec> background_apps;

static void list_background_apps()
{
    background_apps_listed = true;
    GUEST<INTEGER> vref;
    GUEST<LONGINT> dirid;
    if(FindFolder(-32768 /* kOnSystemDisk */, kExtensionFolderType, false, &vref, &dirid) != noErr)
        return;
    for(INTEGER i = 1;; i++)
    {
        Str255 name;
        CInfoPBRec pb = {};
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vref;
        pb.hFileInfo.ioDirID = dirid;
        pb.hFileInfo.ioFDirIndex = i;
        if(PBGetCatInfo(&pb, false) != noErr)
            break;
        if(pb.hFileInfo.ioFlAttrib & 0x10 /* a folder */
           || pb.hFileInfo.ioFlFndrInfo.fdType != "appe"_4)
            continue;
        FSSpec spec;
        if(FSMakeFSSpec(vref, dirid, name, &spec) == noErr)
            background_apps.push_back(spec);
    }
}

static bool launch_background_app()
{
    if(!background_apps_listed)
        list_background_apps();
    if(background_apps.empty())
        return false;
    FSSpec spec = background_apps.front();
    background_apps.erase(background_apps.begin());
    LaunchParamBlockRec lpb = {};
    lpb.launchBlockID = extendedBlock;
    lpb.launchEPBLength = extendedBlockLen;
    lpb.launchControlFlags = launchContinue | launchNoFileFlags | launchDontSwitch;
    lpb.launchAppSpec = &spec;
    OSErr err = LaunchApplication(&lpb);
    fprintf(stderr, "[Executor] background application %.*s: %s (%d)\n",
            spec.name[0], (const char *)spec.name + 1, err == noErr ? "launched" : "not launched", err);
    if(err != noErr)
        return true;
    ProcessSerialNumber psn = lpb.launchProcessSN;
    for(process_info_t **pp = &process_info_list; *pp; pp = &(*pp)->next)
        if(PSN_EQ_P((*pp)->serial_number, psn))
        {
            process_info_t *p = *pp;
            p->launcher = system_process;
            /* after the others launched so, ahead of the Finder */
            *pp = p->next;
            process_info_t **at = &process_info_list;
            while(*at && PSN_EQ_P((*at)->launcher, system_process) && *at != p)
                at = &(*at)->next;
            p->next = *at;
            *at = p;
            break;
        }
    return true;
}

void Executor::ROMlib_process_idle_hook(int32_t sleep)
{
    process_info_t *me = current_process_info;
    if(!me)
        return;
    me->wake_tick = TickCount() + std::max<int32_t>(sleep, 0);
    if(sleep <= 0 || me != front_process || me->signature != "MACS"_4 || pending_launch)
        return;
    if(launch_background_app())
        return;
    if(!startup_items_listed)
        list_startup_items();
    if(startup_items.empty())
        return;
    FSSpec spec = startup_items.front();
    LaunchParamBlockRec lpb = {};
    lpb.launchBlockID = extendedBlock;
    lpb.launchEPBLength = extendedBlockLen;
    lpb.launchControlFlags = launchContinue | launchNoFileFlags;
    lpb.launchAppSpec = &spec;
    OSErr err = LaunchApplication(&lpb);
    /* a failed launch is said and tried again at the next idle call, a
       few times: BridgeAgent, there, is how the host reaches the guest */
    static int failures;
    if(err != noErr)
    {
        ++failures;
        fprintf(stderr, "[Executor] startup item %.*s: LaunchApplication answered %d%s\n",
                spec.name[0], (const char *)spec.name + 1, err,
                failures < 5 ? ", trying again" : ", giving up");
        if(failures < 5)
            return;
    }
    failures = 0;
    startup_items.erase(startup_items.begin());
}

/* PostHighLevelEvent: a Quit Apple event for a process that is not
   high-level-event aware becomes a puppet string, as on 7.5.5. */
bool Executor::ROMlib_process_puppet_quit(const ProcessSerialNumber *psn)
{
    for(process_info_t *q = process_info_list; q; q = q->next)
        if(PSN_EQ_P(q->serial_number, *psn))
        {
            if(q->state == process_info_t::dead || q->desk_accessory
               || (q->mode & 0x0040) /* SIZE isHighLevelEventAware */)
                return false;
            q->puppet_quit = true;
            if(q != front_process)
                pending_front = q;
            return true;
        }
    return false;
}

/* MacPhoenix: Quit All, as 7.5.5's Process Manager does it for Finder's
   Restart and Shut Down ('aevt'/'quia' to the system process, refcon
   'rest' or 'shut'): every other process gets a Quit Apple event in turn,
   brought to the front so it can ask about unsaved documents, and once it
   is gone the next one does. An answer with an error (Cancel in a save
   dialog: userCanceledErr) ends it; when only the asker is left, the
   machine restarts or powers off. */
namespace
{
struct QuitAll
{
    bool active;
    bool restart;
    process_info_t *asker;
    bool waiting; /* for target to go */
    bool answered; /* target answered its Quit without an error */
    ProcessSerialNumber target;
    int32_t return_id;
};
QuitAll quit_all;
}

static bool live_process(const ProcessSerialNumber &psn)
{
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(PSN_EQ_P(p->serial_number, psn) && p->state != process_info_t::dead)
            return true;
    return false;
}

void Executor::ROMlib_process_quit_all(int32_t refcon)
{
    if(quit_all.active)
        return;
    quit_all = {};
    quit_all.active = true;
    quit_all.restart = refcon == "rest"_4;
    quit_all.asker = current_process_info;
    fprintf(stderr, "[Executor] Quit All, then %s\n",
            quit_all.restart ? "restart" : "shut down");
}

/* At every event call: the next process to quit, or the end. */
static void quit_all_step()
{
    if(!quit_all.active)
        return;
    if(quit_all.waiting)
    {
        if(live_process(quit_all.target))
        {
            /* An application that took its Quit and asked about unsaved
               documents, and is back taking clicks and keys outside a
               dialog, was cancelled (SimpleText answers noErr at once and
               asks afterwards, from its event loop). */
            process_info_t *me = current_process_info;
            EventRecord evt;
            if(quit_all.answered && me && me == front_process
               && PSN_EQ_P(me->serial_number, quit_all.target)
               && !ROMlib_in_modal_dialog()
               && OSEventAvail(mDownMask | keyDownMask, &evt))
            {
                fprintf(stderr, "[Executor] Quit All cancelled in %.*s\n",
                        LM(CurApName)[0], (char *)LM(CurApName) + 1);
                quit_all.active = false;
            }
            return;
        }
        quit_all.waiting = false;
    }

    process_info_t *next = nullptr;
    if(front_process && front_process != quit_all.asker
       && front_process->state != process_info_t::dead)
        next = front_process;
    for(process_info_t *p = process_info_list; !next && p; p = p->next)
        if(p != quit_all.asker && p->state != process_info_t::dead)
            next = p;
    if(!next)
    {
        quit_all.active = false;
        if(quit_all.restart)
            C_ShutDwnStart();
        else
            C_ShutDwnPower();
        return;
    }

    /* The Apple event stream: header, the attributes up to ';;;;' (it may
       interact with the user; a timeout, which makes the receiver's Apple
       Event Manager answer), no parameters. */
    struct
    {
        GUEST<OSType> signature;
        GUEST<int16_t> major, minor;
        GUEST<OSType> inte_key, inte_type;
        GUEST<int32_t> inte_size;
        GUEST<OSType> inte;
        GUEST<OSType> timo_key, timo_type;
        GUEST<int32_t> timo_size, timo;
        GUEST<OSType> marker;
    } msg = { "aevt"_4, 1, 1, "inte"_4, "enum"_4, 4, "alwi"_4,
              "timo"_4, "long"_4, 4, 60 * 60, ";;;;"_4 };
    static_assert(sizeof msg == 44);
    static int32_t return_ids = 0x51A0000;
    quit_all.return_id = ++return_ids;
    quit_all.target = next->serial_number;
    quit_all.waiting = true;
    quit_all.answered = false;
    ROMlib_hle_post_from_system(&next->serial_number, "aevt"_4, "quit"_4,
                                quit_all.return_id, (Ptr)&msg, sizeof msg);
    if(next != front_process)
        pending_front = next;
}

/* An answer to one of Quit All's Quit events: an 'errn' parameter that
   isn't 0 means the application stays. */
void Executor::ROMlib_process_system_reply(int32_t return_id, Ptr msg, int32_t len)
{
    if(!quit_all.active || !quit_all.waiting || return_id != quit_all.return_id)
        return;
    const uint8_t *p = (const uint8_t *)msg, *end = p + std::max<int32_t>(len, 0);
    auto be32 = [](const uint8_t *q) {
        return (uint32_t)q[0] << 24 | q[1] << 16 | q[2] << 8 | q[3];
    };
    const uint8_t *q = p + 8;
    while(q + 4 <= end && be32(q) != ";;;;"_4)
        q += 2;
    int32_t err = 0;
    for(q += 4; q + 12 <= end;)
    {
        uint32_t key = be32(q), type = be32(q + 4), size = be32(q + 8);
        const uint8_t *data = q + 12;
        if(data + size > end)
            break;
        if(key == "errn"_4)
        {
            if(type == "shor"_4 && size == 2)
                err = (int16_t)(data[0] << 8 | data[1]);
            else if(type == "long"_4 && size == 4)
                err = (int32_t)be32(data);
        }
        q = data + ((size + 1) & ~1u);
    }
    if(err)
    {
        fprintf(stderr, "[Executor] Quit All cancelled (%d)\n", (int)err);
        quit_all.active = false;
    }
    else
        quit_all.answered = true;
}

/* MenuSelect: the puppet string's choice is pending for this process. */
bool Executor::ROMlib_process_take_puppet_menu()
{
    process_info_t *me = current_process_info;
    if(!me || !me->puppet_menu)
        return false;
    me->puppet_menu = false;
    return true;
}

bool Executor::ROMlib_process_is_front()
{
    return !current_process_info || current_process_info == front_process;
}

bool Executor::ROMlib_process_os_event(EventRecord *evt, bool remove)
{
    process_info_t *me = current_process_info;
    if(!me || !me->os_event_pending)
        return false;
    evt->what = osEvt;
    evt->message = me->os_event_message;
    if(remove)
        me->os_event_pending = false;
    return true;
}

/* The running process of this application file, if any. */
static process_info_t *running_process_of(const FSSpec &app)
{
    for(process_info_t *q = process_info_list; q; q = q->next)
        if(q->state != process_info_t::dead && !q->desk_accessory
           && q->app.vRefNum == app.vRefNum && q->app.parID == app.parID
           && EqualString(q->app.name, app.name, false, true))
            return q;
    return nullptr;
}

/* A launch's AppParameters {EventRecord, refcon.l, length.l, message},
   posted to the process as its high-level event. The event's what isn't
   looked at, as on 7.6.1: Mac OS Easy Open launches the application it
   picked for a document with an 'aevt'/'odoc' whose what is 0. */
static bool post_app_parameters(Ptr ap, ProcessSerialNumber to)
{
    EventRecord evt = *(EventRecord *)ap;
    if(!evt.message)
        return false;
    evt.what = kHighLevelEvent;
    int32_t refcon = *(GUEST<int32_t> *)(ap + 16);
    int32_t length = *(GUEST<int32_t> *)(ap + 20);
    PostHighLevelEvent(&evt, (Ptr)&to, refcon, ap + 24, length,
                       0x8000 /* receiverIDisPSN */);
    return true;
}

OSErr Executor::process_launch(LaunchParamBlockRec *lpbp)
{
    /* As 7.5.5's Process Manager: launching an application that is
       already running launches nothing; it comes to the front (unless
       launchDontSwitch) and gets the AppParameters event, if any.
       AppleScript and BridgeAgent launch their targets this way. */
    if(process_info_t *q = running_process_of(*lpbp->launchAppSpec))
    {
        lpbp->launchProcessSN = q->serial_number;
        if(!(lpbp->launchControlFlags & launchDontSwitch) && q != front_process
           && !(q->mode & 0x0400)) /* SIZE onlyBackground */
            pending_front = q;
        if(Ptr ap = (Ptr)lpbp->launchAppParameters)
            post_app_parameters(ap, q->serial_number);
        return noErr;
    }

    process_info_t *p = new_process();
    p->own_thread = true;
    p->app = *lpbp->launchAppSpec;
    p->launcher = current_process_info->serial_number;
    p->mode = launch_size_flags(lpbp->launchAppSpec);
    memcpy(p->appl_scratch, LMGetApplScratch(), sizeof p->appl_scratch);
    p->appl_scratch_set = true;
    /* Known as soon as LaunchApplication returns, as on 7.5.5, though the
       process first runs at our next event call: BridgeAgent looks a
       launched application up by its creator straight away. */
    {
        FInfo fi;
        if(FSpGetFInfo(lpbp->launchAppSpec, &fi) == noErr)
        {
            p->type = fi.fdType;
            p->signature = fi.fdCreator;
        }
        int len = std::min<int>(p->app.name[0], 31);
        p->name[0] = len;
        memcpy(&p->name[1], &p->app.name[1], len);
    }
    pending_launch = p;
    /* It comes to the front after any SetFrontProcess asked for before:
       BridgeAgent, started in front, hands it to the Finder, then launches
       what it is asked to; the older request, left pending, took the front
       back to the Finder at the new process's first idle event call
       (text_hilite_executor typed into the Finder). */
    pending_front = nullptr;
    lpbp->launchProcessSN = p->serial_number;

    /* As 7.5.5's Process Manager: the launcher's AppParameters (Finder's
       'oapp'/'odoc', in Apple event wire format) become the new process's
       first high-level event: {EventRecord, refcon.l, length.l, message}. */
    if(lpbp->launchAppParameters
       && post_app_parameters((Ptr)lpbp->launchAppParameters, p->serial_number))
        p->posted_open_event = true;
    else
    {
        /* No AppParameters: an 'oapp' (Apple event wire format, as
           osevent.cpp builds it), queued now so that it comes before
           anything sent to the new process later; BridgeAgent sends its
           'dosc' while MacPerl is still starting. From the system process,
           not the launcher (8.6, difftest aevt: the 'oapp' of an
           application BridgeAgent launches comes from "MacOS"). */
        struct
        {
            GUEST<OSType> signature;
            GUEST<int16_t> major, minor;
            GUEST<OSType> marker;
        } msg = { "aevt"_4, 1, 1, ";;;;"_4 };
        ProcessSerialNumber to = p->serial_number;
        ROMlib_hle_post_from_system(&to, "aevt"_4, "oapp"_4, 0, (Ptr)&msg, sizeof msg);
        p->posted_open_event = true;
    }
    return noErr;
}

/* 7.5.5: a desk accessory opened from its file gets a process of its own
   (the DA Handler, desk.cpp), created like a launchContinue launch. */
/* MacPhoenix. System mode (OSDispatch $40/$41, names are guesses): on
   7.5.5 the system becomes the current process, so a resource file opened
   in it is the system's. Here HOpenResFile puts its map in the System
   heap (res/resOpen.cpp); the functions below move it just above the
   System file in the opener's chain and give every other process's chain
   and the new-process template the same system part, so all processes
   share it and it outlives the opener. AppleScript opens scripting
   additions this way; the Shared Library Manager opens libraries in it. */
static int system_mode_depth;
static std::vector<INTEGER> system_files;

OSErr Executor::C_BeginSystemMode()
{
    system_mode_depth++;
    return noErr;
}

OSErr Executor::C_EndSystemMode()
{
    if(system_mode_depth == 0)
        return paramErr;
    system_mode_depth--;
    return noErr;
}

bool Executor::ROMlib_in_system_mode()
{
    return system_mode_depth > 0;
}

bool Executor::ROMlib_system_resource_file_p(INTEGER rn)
{
    return std::find(system_files.begin(), system_files.end(), rn) != system_files.end();
}

/* The TopMapHndl slot of a saved low-memory image, if it is switched. */
static uint8_t *lowmem_slot(std::vector<uint8_t> &buf, uint32_t addr, size_t len)
{
    size_t off = 0;
    for(const lm_range &r : lm_ranges)
    {
        if(addr >= r.addr && addr + len <= r.addr + r.len && buf.size() >= off + r.len)
            return &buf[off + (addr - r.addr)];
        off += r.len;
    }
    return nullptr;
}

/* The slot in a chain (its head, or a map's nextmap) holding the first map
   that belongs to the system: a file opened in system mode, or the System
   file. Every map above it is the process's own. */
static GUEST<Handle> *system_part(GUEST<Handle> *slot, resmaphand sysmap)
{
    for(int n = 0; slot && *slot && n < 1024; n++)
    {
        resmaphand m = (resmaphand)(Handle)*slot;
        if(m == sysmap || ROMlib_system_resource_file_p((*m)->resfn))
            return slot;
        slot = &(*m)->nextmap;
    }
    return nullptr;
}

/* The current chain's system-mode maps, wherever they are above the
   System file (a file opened in system mode starts on top), go just above
   it in the order they are in; the process's own maps stay above them. */
static void gather_system_maps(resmaphand sysmap)
{
    std::vector<resmaphand> own, sys;
    resmaphand m = (resmaphand)(Handle)LM(TopMapHndl);
    for(int n = 0; m && m != sysmap && n < 1024; m = (resmaphand)(*m)->nextmap, n++)
        (ROMlib_system_resource_file_p((*m)->resfn) ? sys : own).push_back(m);
    if(m != sysmap || sys.empty())
        return;
    own.insert(own.end(), sys.begin(), sys.end());
    LM(TopMapHndl) = (Handle)own.front();
    for(size_t i = 0; i + 1 < own.size(); i++)
        (*own[i])->nextmap = (Handle)own[i + 1];
    (*own.back())->nextmap = (Handle)sysmap;
}

/* Every chain gets the current one's system part: one list of maps that
   all processes and the new-process template share. Done when a process
   is switched out and when a system-mode file closes, so what code did to
   the current chain in between is what every process sees: the Shared
   Library Manager takes a library's map out of the chain right after
   opening it, and links it in above the System file while it reads it. */
static void share_system_part()
{
    resmaphand sysmap = ROMlib_rntohandl(LM(SysMap), nullptr);
    if(!sysmap)
        return;
    gather_system_maps(sysmap);
    GUEST<Handle> *cur = system_part(&LM(TopMapHndl), sysmap);
    if(!cur)
        return;
    Handle top = *cur;
    auto share = [&](std::vector<uint8_t> &lowmem) {
        if(GUEST<Handle> *slot = system_part((GUEST<Handle> *)lowmem_slot(lowmem, 0xA50 /* TopMapHndl */, 4), sysmap))
            *slot = top;
    };
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(p != current_process_info && p->state != process_info_t::dead)
            share(p->lowmem);
    share(lowmem_template);
}

/* MacPhoenix: at ShutDwnPower/ShutDwnStart every process ends, and an
   application's end closes its resource files, writing changed maps
   (ExitToShell's CloseResFile(0)). The other processes' chains are in
   their saved low memory: each in turn is made the current chain for
   UpdateResFile on its own files (those above the shared system part). */
void Executor::ROMlib_update_other_processes_resource_files()
{
    resmaphand sysmap = ROMlib_rntohandl(LM(SysMap), nullptr);
    GUEST<Handle> save_top = LM(TopMapHndl);
    for(process_info_t *p = process_info_list; p; p = p->next)
    {
        if(p == current_process_info || p->state == process_info_t::dead)
            continue;
        auto *slot = (GUEST<Handle> *)lowmem_slot(p->lowmem, 0xA50 /* TopMapHndl */, 4);
        if(!slot)
            continue;
        LM(TopMapHndl) = *slot;
        std::vector<INTEGER> own;
        resmaphand m = (resmaphand)(Handle)LM(TopMapHndl);
        for(int n = 0; m && m != sysmap && n < 1024; m = (resmaphand)(*m)->nextmap, n++)
            if(!ROMlib_system_resource_file_p((*m)->resfn))
                own.push_back((*m)->resfn);
        for(INTEGER rn : own)
            UpdateResFile(rn);
    }
    LM(TopMapHndl) = save_top;
}

void Executor::ROMlib_system_resource_file_opened(INTEGER rn)
{
    if(!ROMlib_system_resource_file_p(rn))
    {
        system_files.push_back(rn);
        FCBPBRec fcb = {};
        Str255 name = { 0 };
        fcb.ioNamePtr = name;
        fcb.ioRefNum = rn;
        PBGetFCBInfo(&fcb, false);
        fprintf(stderr, "[Executor] system mode: resource file %d (%.*s) shared\n",
                rn, name[0], (const char *)name + 1);
    }
}

/* After CloseResFile has taken the map out of the current chain. */
void Executor::ROMlib_system_resource_file_closed(INTEGER rn)
{
    share_system_part();
    system_files.erase(std::remove(system_files.begin(), system_files.end(), rn),
                       system_files.end());
}

OSErr Executor::C_LaunchDeskAccessory(const FSSpec *spec, ConstStringPtr name)
{
    process_bootstrap();
    process_info_t *p = new_process();
    p->own_thread = true;
    p->desk_accessory = true;
    if(spec)
        p->app = *spec;
    if(name)
        memcpy(p->da_name, name, name[0] + 1);
    if(!spec && !name)
        return paramErr;
    p->launcher = current_process_info->serial_number;
    memcpy(p->appl_scratch, LMGetApplScratch(), sizeof p->appl_scratch);
    p->appl_scratch_set = true;
    pending_launch = p;
    return noErr;
}

/* MacPhoenix: LaunchControlPanel (9.0): the control panel in a process of
   its own, the shell (cdevshell.cpp). One already open comes to the front. */
OSErr Executor::C_LaunchControlPanel(const FSSpec *spec)
{
    if(!spec)
        return paramErr;
    process_bootstrap();
    for(process_info_t *q = process_info_list; q; q = q->next)
        if(q->control_panel && q->state != process_info_t::dead
           && q->app.vRefNum == spec->vRefNum && q->app.parID == spec->parID
           && EqualString(q->app.name, spec->name, false, true))
        {
            if(q != front_process)
                pending_front = q;
            return noErr;
        }
    FInfo fi;
    FSSpec spec_copy = *spec;
    OSErr err = FSpGetFInfo(&spec_copy, &fi);
    if(err != noErr)
        return err;
    process_info_t *p = new_process();
    p->own_thread = true;
    p->control_panel = true;
    p->app = *spec;
    p->type = fi.fdType;
    p->signature = fi.fdCreator;
    int len = std::min<int>(spec->name[0], 31);
    p->name[0] = len;
    memcpy(&p->name[1], &spec->name[1], len);
    p->launcher = current_process_info->serial_number;
    memcpy(p->appl_scratch, LMGetApplScratch(), sizeof p->appl_scratch);
    p->appl_scratch_set = true;
    pending_launch = p;
    pending_front = nullptr;
    return noErr;
}

/* ── Partitions ─────────────────────────────────────────────────────────
 * Laid out the way 7.5.5 lays out each application (measured on a real
 * boot, see docs/executor/MEMORY_MAP.md):
 *
 *   Process Manager heap: SysZone end .. BufPtr
 *     partition: a locked handle, SIZE preferred size + partition_extra()
 *       ApplZone          at the partition start, bkLim = ApplLimit - 24
 *       ApplLimit         = CurStackBase - DefltStack - stack_extra()
 *       stack             grows down from CurStackBase
 *       A5 globals        belowA5 bytes, from CurStackBase up to CurrentA5
 *       A5 world above A5 abovea5 bytes, to the partition top
 *
 *   MemTop reads as SysZone's bkLim + the partition size: an
 *   application sees a machine as big as its partition.
 */
THz Executor::ROMlib_pm_zone;

/* What the Process Manager adds to the SIZE preferred size, and to
   DefltStack for the stack, measured with a 100K application
   (tests/guest/partprobe): 16K and nothing on 7.5.5 (Quadra), 56K and 16K
   on 8.6, 68K and 16K on 9.0.4 (G3). 8.x before 8.6 is taken to be 8.6's. */
static uint32_t partition_extra()
{
    if(system_version >= 0x900)
        return 68 * 1024;
    if(system_version >= 0x800)
        return 56 * 1024;
    return 16 * 1024;
}

static uint32_t stack_extra()
{
    return system_version >= 0x800 ? 16 * 1024 + 8 : 0;
}

/* A PowerPC application's fragment: with virtual memory off the Code
   Fragment Manager loads its code and data into the application heap, and
   the Process Manager adds the fragment's length to the partition, and
   28K (7.6.1) or 50K (8.6, 9.0.4) more on top of partition_extra()
   (tests/guest/partprobe's PartProbePPC on the G3, fragments of 60K and
   584K). The fragment's length is its 'cfrg' entry's, or the data fork's
   from its offset. */
static uint32_t powerpc_fragment_extra(ConstStringPtr app_name)
{
    Handle cfrg0 = Get1Resource("cfrg"_4, 0);
    if(!cfrg0 || ROMlib_cfm_launch_arch(cfrg0, Get1Resource("CODE"_4, 0) != nullptr) != "pwpc"_4)
        return 0;
    cfir_t *cfirp = ROMlib_find_cfrg(cfrg0, "pwpc"_4, kApplicationCFrag, (StringPtr) "");
    if(!cfirp || CFIR_LOCATION(cfirp) != kOnDiskFlat)
        return 0;
    uint32_t length = CFIR_FRAGMENT_LENGTH(cfirp);
    if(length == 0)
    {
        ParamBlockRec pb = {};
        pb.fileParam.ioNamePtr = (StringPtr)app_name;
        if(PBGetFInfo(&pb, false) == noErr
           && (uint32_t)pb.fileParam.ioFlLgLen > (uint32_t)CFIR_OFFSET_TO_FRAGMENT(cfirp))
            length = pb.fileParam.ioFlLgLen - CFIR_OFFSET_TO_FRAGMENT(cfirp);
    }
    /* Rounded up: the G3 gives a 584347-byte fragment 584348. */
    return ((length + 3) & ~3u) + (system_version >= 0x800 ? 50 * 1024 : 28 * 1024);
}
/* No SIZE resource: Process Manager's default. */
static const uint32_t default_partition = 512 * 1024;

void Executor::process_reset_heap(THz pm_zone)
{
    ROMlib_pm_zone = pm_zone;
    if(current_process_info)
    {
        current_process_info->partition = nullptr;
        current_process_info->partition_size = 0;
    }
}

void Executor::process_layout_partition(ConstStringPtr app_name)
{
    uint32_t preferred = default_partition;
    uint32_t minimum = default_partition;
    int32_t abovea5 = 4, belowa5 = 0; /* no CODE 0 (PowerPC): A5 at the top */
    uint32_t fragment = 0;

    process_bootstrap();
    process_info_t *me = current_process_info;

    SetZone(ROMlib_pm_zone);
    if(me->partition)
    {
        /* Chain: the old partition goes, the heap stays. */
        HUnlock(me->partition);
        DisposeHandle(me->partition);
        me->partition = nullptr;
    }

    /* Peek at SIZE and CODE 0 before the partition exists, so the
       application's resource map can be opened inside it afterwards. */
    // COFF has a private UNIX resource fork, no HFS CODE 0. Do not
    // accidentally open an unrelated Finder file with the same leaf name.
    if(me->coff_step)
    {
        abovea5 = coff_above_a5;
        belowa5 = sizeof(QDGlobals);
    }
    INTEGER rn = me->coff_step ? -1 : OpenResFile(app_name);
    if(rn != -1)
    {
        if(size_resource_handle size = get_size_resource())
        {
            preferred = (*size)->pref_size;
            minimum = (*size)->min_size;
        }
        /* A fat application started as PowerPC gets no A5 world from its
           CODE 0, as on 8.6 (difftest sys partition: Exile III's 411K
           of 68k globals left its heap too small for a GWorld). */
        Handle code0 = Get1Resource("CODE"_4, 0);
        if(code0 && ROMlib_cfm_launch_arch(Get1Resource("cfrg"_4, 0), true) == "pwpc"_4)
            code0 = nullptr;
        if(code0)
        {
            auto lp = (GUEST<int32_t> *)*code0;
            abovea5 = lp[0];
            belowa5 = lp[1];
        }
        fragment = powerpc_fragment_extra(app_name);
        CloseResFile(rn);
    }
    SetZone(ROMlib_pm_zone);

    GUEST<Size> grow;
    Size avail = MaxMem(&grow);
    uint32_t want = preferred + partition_extra() + fragment;
    if(want > (uint32_t)avail)
        want = minimum + partition_extra() + fragment;
    if(want > (uint32_t)avail)
    {
        warning_unexpected("partition: %u wanted, %d available", want, (int)avail);
        want = avail & ~3;
    }

    /* The Process Manager hands out partitions from the top of its heap.
       Claim the space below first, so the partition lands at the top. */
    Ptr below = nullptr;
    if((uint32_t)avail > want + 64)
        below = NewPtr(avail - want - 64);
    me->partition = NewHandle(want);
    if(below)
        DisposePtr(below);
    if(!me->partition)
        gui_fatal("unable to allocate a %u byte application partition", want);
    HLock(me->partition);
    me->partition_size = want;

    Ptr p = *me->partition;
    Ptr top = p + want;
    LM(CurrentA5) = top - abovea5;
    LM(CurStackBase) = LM(CurrentA5) - belowa5;
    LM(ApplLimit) = LM(CurStackBase) - (int32_t)LM(DefltStack) - (int32_t)stack_extra();
    LM(ApplZone) = (THz)p;
    /* Executor keeps HeapEnd 8 above bkLim; this puts bkLim at
       ApplLimit - 24, as 7.5.5 does (up to 12 lower: InitZone makes the
       zone a multiple of 16 long, BLOCK_ALIGN). */
    LM(HeapEnd) = LM(ApplLimit) - 16;
    InitZone(nullptr, 64, LM(HeapEnd) + 12, (THz)p);
    LM(MemTop) = (Ptr)LM(SysZone)->bkLim + want;
    if(ERROR_ENABLED_P(ERROR_ALLOC_LOG))
        fprintf(stderr, "[alloc] partition $%08X, %u bytes (SIZE %u/%u): heap %d, stack %d, "
                        "below A5 %d, above A5 %d\n",
                (unsigned)US_TO_SYN68K(p), want, preferred, minimum,
                (int)((Ptr)LM(ApplLimit) - p), (int)(LM(CurStackBase) - LM(ApplLimit)), belowa5,
                abovea5);
}

#define PROCESS_INFO_SERIAL_NUMBER(info) ((info)->processNumber)
#define PROCESS_INFO_LAUNCHER(info) ((info)->processLauncher)

#define PROCESS_INFO_LENGTH(info) ((info)->processInfoLength)
#define PROCESS_INFO_NAME(info) ((info)->processName)
#define PROCESS_INFO_TYPE(info) ((info)->processType)
#define PROCESS_INFO_SIGNATURE(info) ((info)->processSignature)
#define PROCESS_INFO_MODE(info) ((info)->processMode)
#define PROCESS_INFO_LOCATION(info) ((info)->processLocation)
#define PROCESS_INFO_SIZE(info) ((info)->processSize)
#define PROCESS_INFO_FREE_MEM(info) ((info)->processFreeMem)
#define PROCESS_INFO_LAUNCH_DATE(info) ((info)->processLaunchDate)
#define PROCESS_INFO_ACTIVE_TIME(info) ((info)->processActiveTime)

/* The current process is launching: record what it is. */
void Executor::process_create(bool desk_accessory_p,
                              uint32_t type, uint32_t signature)
{
    size_resource_handle size;
    process_info_t *info;

    process_bootstrap();
    info = current_process_info;
    size = get_size_resource();

    info->mode = ((size
                       ? toHost(SIZE_FLAGS(size))
                       : default_process_mode_flags)
                  | (desk_accessory_p
                         ? modeDeskAccessory
                         : 0));
    info->type = type;
    info->signature = signature;
    info->size = info->partition_size ? info->partition_size : zone_size(LM(ApplZone));
    info->launch_ticks = TickCount();
    memcpy(info->name, LM(CurApName), std::min<int>(LM(CurApName)[0], 31) + 1);
    info->name[0] = std::min<int>(info->name[0], 31);
    if(!info->icon)
        info->icon = ROMlib_app_icon_suite();
    /* The first process was not launched through us: its file is the
       application's resource file. */
    if(!info->app.name[0])
    {
        FCBPBRec fcb = {};
        Str255 fname;
        fcb.ioNamePtr = fname;
        fcb.ioRefNum = LM(CurApRefNum);
        if(PBGetFCBInfo(&fcb, false) == noErr)
        {
            info->app.vRefNum = fcb.ioFCBVRefNum;
            info->app.parID = fcb.ioFCBParID;
            memcpy(info->app.name, fname, std::min<int>(fname[0], 63) + 1);
            info->app.name[0] = std::min<int>(fname[0], 63);
        }
    }

    /* MacPhoenix: the Process Manager hands every application an initialised
       desk scrap (Finder 7.5.5 dereferences ScrapHandle without checking
       ScrapState). */
    if(LM(ScrapState) < 0)
        ZeroScrap();
}

process_info_t *
get_process_info(ProcessSerialNumber *serial_number)
{
    process_info_t *t;

    if(PSN_EQ_P(*serial_number, current_process))
        return current_process_info;

    for(t = process_info_list; t; t = t->next)
    {
        if(PSN_EQ_P(*serial_number, t->serial_number))
            return t;
    }
    return nullptr;
}

OSErr Executor::C_GetCurrentProcess(ProcessSerialNumber *serial_number)
{
    /* Before the first process (extensions loading at startup), the
     * system is current, as under 7.5.5's Process Manager at INIT time. */
    *serial_number = current_process_info ? current_process_info->serial_number : system_process;
    return noErr;
}

OSErr Executor::C_GetNextProcess(ProcessSerialNumber *serial_number)
{
    process_info_t *t;

    if(PSN_EQ_P(*serial_number, no_process))
    {
        if(!process_info_list)
            return procNotFound;
        else
        {
            *serial_number = process_info_list->serial_number;
            return noErr;
        }
    }

    t = get_process_info(serial_number);
    if(t == nullptr)
        return paramErr;
    else if(t->next == nullptr)
    {
        memset(serial_number, 0, sizeof *serial_number);
        return procNotFound;
    }
    else
    {
        *serial_number = t->next->serial_number;
        return noErr;
    }
}

OSErr Executor::C_GetProcessInformation(ProcessSerialNumber *serial_number,
                                        ProcessInfoPtr process_info)
{
    process_info_t *info;
    int32_t current_ticks;

    info = get_process_info(serial_number);
    if(info == nullptr
       || PROCESS_INFO_LENGTH(process_info) != sizeof *process_info)
        return paramErr;

    PROCESS_INFO_SERIAL_NUMBER(process_info) = info->serial_number;
    PROCESS_INFO_TYPE(process_info) = info->type;
    PROCESS_INFO_SIGNATURE(process_info) = info->signature;
    PROCESS_INFO_MODE(process_info) = info->mode;
    PROCESS_INFO_LOCATION(process_info) = guest_cast<Ptr>(LM(ApplZone));
    PROCESS_INFO_SIZE(process_info) = info->size;

    /* ### set current zone to applzone? */
    PROCESS_INFO_FREE_MEM(process_info) = FreeMem();

    PROCESS_INFO_LAUNCHER(process_info) = info->launcher;
    /* MacPhoenix: the name and the application's file, when asked for
       (AppleScript makes an alias to its client application). */
    if(StringPtr name = PROCESS_INFO_NAME(process_info))
    {
        ConstStringPtr from = info == current_process_info || !info->name[0]
            ? (ConstStringPtr)LM(CurApName) : info->name;
        int len = std::min<int>(from[0], 31);
        memcpy(name + 1, from + 1, len);
        name[0] = len;
    }
    if(FSSpecPtr spec = process_info->processAppSpec)
        *spec = info->app;

    PROCESS_INFO_LAUNCH_DATE(process_info) = info->launch_ticks;
    current_ticks = TickCount();
    PROCESS_INFO_ACTIVE_TIME(process_info)
        = current_ticks - info->launch_ticks;

    return noErr;
}

OSErr Executor::C_SameProcess(ProcessSerialNumber *serial_number0,
                              ProcessSerialNumber *serial_number1,
                              Boolean *same_out)
{
    process_info_t *info0, *info1;

    info0 = get_process_info(serial_number0);
    info1 = get_process_info(serial_number1);

    if(info0 == nullptr
       || info1 == nullptr)
        return paramErr;

    *same_out = (info0 == info1);
    return noErr;
}

OSErr Executor::C_GetFrontProcess(ProcessSerialNumber *serial_number, int32_t dummy)
{
    if(!serial_number || !dummy)
        return paramErr;
    if(dummy == -1)
    {
        *serial_number = front_process->serial_number;
        return noErr;
    }
    /* Apple's: anything else is a layer or a window, and the answer is
       the process owning it. */
    process_info_t *p = process_of_layer_or_window((Ptr)SYN68K_TO_US((uint32_t)dummy));
    if(!p)
    {
        *serial_number = no_process;
        return procNotFound;
    }
    *serial_number = p->serial_number;
    return noErr;
}

/* InterfaceLib's GetFrontProcess, for PowerPC and CFM-68K code: the PSN
   pointer alone, the front process. */
OSErr Executor::glue_GetFrontProcess(ProcessSerialNumber *serial_number)
{
    return C_GetFrontProcess(serial_number, -1);
}

/* Takes effect at the front process's next event call, as on 7.5.5. */
OSErr Executor::C_SetFrontProcess(ProcessSerialNumber *serial_number)
{
    process_info_t *p = get_process_info(serial_number);
    if(!p)
        return procNotFound;
    if(p != front_process)
        pending_front = p;
    return noErr;
}

/* MacPhoenix: ends the process's WaitNextEvent sleep (it was a no-op):
   a process behind wants time now (wants_time), and the call it sleeps
   in returns a null event (ROMlib_process_take_wake). Interrupt-safe:
   two stores. */
OSErr Executor::C_WakeUpProcess(ProcessSerialNumber *serial_number)
{
    process_info_t *p = get_process_info(serial_number);
    if(!p)
        return procNotFound;
    p->wake_tick = TickCount();
    p->wake_requested = true;
    return noErr;
}

bool Executor::ROMlib_process_take_wake()
{
    process_info_t *me = current_process_info;
    if(!me || !me->wake_requested)
        return false;
    me->wake_requested = false;
    return true;
}

/* MacPhoenix: a process's PPC port, as the Process Manager registers it:
   named after the process, by creator and type ('ep01'). */
/* A process's PPC port: its name, by creator and type 'ep01'. */
static void port_name_of(process_info_t *p, PPCPortRec *port)
{
    memset(port, 0, sizeof *port);
    port->nameScript = 0; /* smRoman */
    ConstStringPtr name = p == current_process_info || !p->name[0] ? (ConstStringPtr)LM(CurApName) : p->name;
    int len = std::min<int>(name[0], 32);
    port->name[0] = len;
    memcpy(&port->name[1], &name[1], len);
    port->portKindsSelector = 1; /* ppcByCreatorAndType */
    port->u.port.creator = p->signature;
    port->u.port.type = "ep01"_4;
}

void Executor::ROMlib_process_port_name(PPCPortRec *port)
{
    process_bootstrap();
    port_name_of(current_process_info, port);
}

/* MacPhoenix: the system process (the Process Manager itself) has a port
   too, so what it sends ('oapp' at launch, Quit All's Quits) is seen as
   coming from it, not from the receiver (the receiver's name was given
   for it, and the Apple Event Manager took such an event as the
   application's own). Its name is "MacOS", as an 8.6 'oapp''s sender
   (difftest aevt). */
static const unsigned char system_port_name[] = "\x05MacOS";

static void system_port(PPCPortRec *port)
{
    memset(port, 0, sizeof *port);
    memcpy(port->name, system_port_name, system_port_name[0] + 1);
    port->portKindsSelector = 1; /* ppcByCreatorAndType */
    port->u.port.creator = "MACS"_4;
    port->u.port.type = "ep01"_4;
}

bool Executor::ROMlib_process_port_name_of(const ProcessSerialNumber *psn, PPCPortRec *port)
{
    if(psn->highLongOfPSN == 0 && psn->lowLongOfPSN == kSystemProcess)
    {
        system_port(port);
        return true;
    }
    for(process_info_t *p = process_info_list; p; p = p->next)
        if(PSN_EQ_P(*psn, p->serial_number))
        {
            port_name_of(p, port);
            return true;
        }
    return false;
}

OSErr Executor::C_GetProcessSerialNumberFromPortName(
    PPCPortPtr port_name, ProcessSerialNumber *serial_number)
{
    if(EqualString(port_name->name, system_port_name, true, true))
    {
        *serial_number = { 0, kSystemProcess };
        return noErr;
    }
    for(process_info_t *p = process_info_list; p; p = p->next)
    {
        PPCPortRec theirs;
        port_name_of(p, &theirs);
        if(EqualString(port_name->name, theirs.name, true, true))
        {
            *serial_number = p->serial_number;
            return noErr;
        }
    }
    return procNotFound;
}

OSErr Executor::C_GetPortNameFromProcessSerialNumber(
    PPCPortPtr port_name, ProcessSerialNumber *serial_number)
{
    ProcessSerialNumber psn = *serial_number;
    if(psn.highLongOfPSN == 0 && psn.lowLongOfPSN == kCurrentProcess)
        GetCurrentProcess(&psn);
    return ROMlib_process_port_name_of(&psn, port_name) ? noErr : procNotFound;
}

/* ### temp memory spew; these go elsewhere */

/* ### launch/da spew; these go elsewhere */

/* ── Private OSDispatch selectors Finder 7.5.5 uses ─────────────────────
 * Single process for now: per-process state lives here until the Process
 * Manager keeps real records (slice 2). Names are guesses (learned.yaml). */

OSErr Executor::C_NewDesktopLayerOwner(GUEST<WindowPtr> *layer)
{
    return C_TakeDesktopLayer(layer);
}

OSErr Executor::C_TakeDesktopLayer(GUEST<WindowPtr> *layer)
{
    if(desktop_layer)
        return -603; /* protocolErr; not in multiversal */

    /* Like the real one: a GrafPort over the whole screen in a window record,
       visRgn the desktop, clipRgn wide open, updateRgn empty, no strucRgn or
       contRgn. Finder takes visRgn as its desktop window's visRgn and contRgn,
       and updateRgn as its updateRgn. */
    GUEST<GrafPtr> save_port = qdGlobals().thePort;
    {
        TheZoneGuard guard(LM(SysZone));
        desktop_layer = (WindowPtr)NewPtrClear(sizeof(WindowRecord));
        OpenPort(desktop_layer);
        CopyRgn(LM(GrayRgn), PORT_VIS_REGION(desktop_layer));
        WINDOW_UPDATE_REGION(desktop_layer) = NewRgn();
    }
    qdGlobals().thePort = save_port;
    desktop_owner = current_process_info;
    LM(DeskPort) = (GrafPtr)desktop_layer; /* the drop target for the desktop */
    if(layer)
        *layer = desktop_layer;
    return noErr;
}

bool Executor::ROMlib_desktop_layer_region_p(RgnHandle rgn)
{
    return desktop_layer && rgn && rgn == PORT_VIS_REGION(desktop_layer);
}

RgnHandle Executor::ROMlib_desktop_layer_vis_region()
{
    return desktop_layer ? PORT_VIS_REGION(desktop_layer) : nullptr;
}

void Executor::ROMlib_desktop_layer_invalidate(RgnHandle rgn)
{
    if(desktop_layer && WINDOW_UPDATE_REGION(desktop_layer))
        UnionRgn(rgn, WINDOW_UPDATE_REGION(desktop_layer), WINDOW_UPDATE_REGION(desktop_layer));
}

struct ProcessCallback
{
    Ptr proc;
    int32_t refCon;
};
static std::vector<ProcessCallback> process_callbacks;

OSErr Executor::C_AddProcessCallback(Ptr proc, int32_t refCon)
{
    process_callbacks.push_back({ proc, refCon });
    return noErr;
}

OSErr Executor::C_RemoveProcessCallback(Ptr proc, int32_t refCon)
{
    process_callbacks.erase(
        std::remove_if(process_callbacks.begin(), process_callbacks.end(),
                       [&](const ProcessCallback &cb) {
                           return cb.proc == proc && cb.refCon == refCon;
                       }),
        process_callbacks.end());
    return noErr;
}

/* MacPhoenix: measures the Process Manager heap without disturbing it,
   as Apple's does (HeapDispatch). TempMaxMem goes through MaxMem, which
   purges every purgeable block in the heap first, and Finder calls this
   over and over at idle. */
OSErr Executor::C_GetTempMemInfo(GUEST<int32_t> *freeBytes, GUEST<int32_t> *maxBlock)
{
    if(ROMlib_pm_zone)
    {
        TheZoneGuard guard(ROMlib_pm_zone);
        if(freeBytes)
            *freeBytes = FreeMem();
        if(maxBlock)
            *maxBlock = MaxBlock();
        return noErr;
    }
    if(freeBytes)
        *freeBytes = TempFreeMem();
    if(maxBlock)
    {
        GUEST<Size> grow;
        *maxBlock = TempMaxMem(&grow);
    }
    return noErr;
}

static int32_t process_drag_hooks;

OSErr Executor::C_SetProcessDragHooks(int32_t hooks)
{
    process_drag_hooks = hooks;
    return noErr;
}

/* OSDispatch $53: a Pascal routine run in another process, with its
   world switched in. Apple's (scod -16463, $2A78C and $2B582 on the
   reference boot) runs it on that process's stack with its A5, pushing
   paramSize bytes as a stack image: with 4 bytes or fewer the params long
   is the image itself, otherwise it points at the image. The routine's
   word result comes back; the process's registers stay as they were when
   it parked. The Drag Manager's tracking loop runs a drop target's
   handlers this way. */
OSErr Executor::C_CallProcessRoutine(ProcessSerialNumber *psn, ProcPtr routine,
                                     int32_t params, int16_t paramSize)
{
    process_info_t *me = current_process_info;
    process_info_t *to = psn ? get_process_info(psn) : nullptr;
    if(!to || to == me || to->state != process_info_t::parked || !routine)
        return procNotFound;
    if(paramSize < 0 || paramSize > 64 || (paramSize & 1))
        return paramErr;

    uint8_t image[64];
    size_t n = paramSize;
    if(n <= 4)
    {
        GUEST<int32_t> v = params;
        memcpy(image, &v, n);
    }
    else
        memcpy(image, SYN68K_TO_US((uint32_t)params), n);

    bool saved_root = root_current;
    process_info_t *saved_foreign = foreign_current;
    root_current = false;
    foreign_current = nullptr;

    save_world(me);
    me->state = process_info_t::parked;
    std::vector<uint8_t> parked_cpu = to->cpu;
    current_process_info = to;
    restore_world(to);
    to->state = process_info_t::running;

    EM_A7 -= 2;
    WRITEUW(EM_A7, 0); /* the result, if the routine leaves one */
    EM_A7 -= n;
    memcpy(SYN68K_TO_US(EM_A7), image, n);
    execute68K(US_TO_SYN68K(routine));
    OSErr result = READUW(EM_A7);
    EM_A7 += 2;

    save_world(to); /* what the routine changed in its world */
    to->cpu = parked_cpu;
    to->state = process_info_t::parked;
    current_process_info = me;
    restore_world(me);
    me->state = process_info_t::running;

    root_current = saved_root;
    foreign_current = saved_foreign;
    return result;
}

/* OSDispatch $2: the 8 bytes Apple's 7.6.1 gives (measured: a probe
   calling it on the Quadra), and 0. Excel 4.0 asks at start-up. */
int32_t Executor::C_GetProcessManagerID(Ptr id)
{
    if(id)
        memcpy(id, "TWIT1889", 8);
    return 0;
}

/* General Controls' "Show Desktop when in background", stored inverted as
   Apple's does (scod -16463 +28d2c).  Hiding the desk owner's layer when
   another process comes to the front is not done yet. */
static Boolean hide_desktop_in_background;

OSErr Executor::C_SetHideDesktopInBackground(Boolean hide)
{
    if(hide != hide_desktop_in_background)
        fprintf(stderr, "[Executor] hide desktop in background: %s\n", hide ? "on" : "off");
    hide_desktop_in_background = hide;
    return noErr;
}

/* The Apple menu's items as Finder hands them over (menu/sysmenu.cpp
   keeps them and builds the Apple menu). */
OSErr Executor::C_AddAppleMenuItem(StringPtr name, int16_t sortGroup, int16_t flagA,
                                   Handle iconSuite, int16_t flagB, StringPtr info,
                                   int32_t key)
{
    (void)flagA;
    (void)flagB;
    (void)info;
    if(!name || !name[0] || !key)
        return paramErr;
    ROMlib_apple_menu_add(name, sortGroup, iconSuite, key);
    return noErr;
}

OSErr Executor::C_RemoveAppleMenuItems(int32_t key)
{
    return ROMlib_apple_menu_remove(key) ? noErr : paramErr;
}

OSErr Executor::C_DeleteAppleMenuItem(int32_t key)
{
    return C_RemoveAppleMenuItems(key);
}

/* ── Thread Manager (Threads.h, ThreadMgr.yaml) ──
 * System 7.5's cooperative threads, inside a process. Each thread but the
 * main one runs on a coroutine of its own, as the processes do, and the
 * baton says who runs: a coroutine runs when its process has the baton and
 * its thread is the process's running one (turn, wait_turn). So a thread
 * may yield from any depth, even from a dialog filter that C++ ModalDialog
 * called, and a process switch carries whichever thread was running. A thread's 68k context is its own: its
 * registers (saved here when it yields) and a stack in the application
 * heap. Preemptive threads are scheduled as cooperative ones. Disposing a
 * parked thread, or the application's quitting, wakes it to unwind with
 * an exception, as ExitToShell unwinds a process. */

struct pm_thread
{
    uint32_t id = 0;
    process_info_t *proc = nullptr;
    bool main = false;
    INTEGER state = kReadyThreadState;
    uint32_t style = kCooperativeThread;
    uint32_t entry = 0;       /* ThreadEntryProc, guest */
    uint32_t param = 0;
    uint32_t result_addr = 0; /* where NewThread's caller wants the result */
    Ptr stack = nullptr;      /* its 68k stack, application heap */
    uint32_t stack_size = 0;
    std::vector<uint8_t> cpu; /* its 68k context while parked */
    bool started = false;
    bool finished = false;
    bool kill = false;        /* wake up only to unwind */
    uint32_t exit_result = 0;
    pm_thread *return_to = nullptr; /* who disposed of it, runs next */
    mco_coro *co = nullptr;
    uint32_t switch_in = 0, switch_in_param = 0;
    uint32_t switch_out = 0, switch_out_param = 0;
    uint32_t terminator = 0, terminator_param = 0;
    /* MacPhoenix: routines a PowerPC caller gave (transition vectors, not
       68k code or routine descriptors), and the thread's CPU state while
       parked (PowerPC registers, mode, depth). */
    bool ppc_entry = false, ppc_switch_in = false, ppc_switch_out = false, ppc_terminator = false;
    std::vector<uint8_t> cpu_state;
};

namespace
{
/* Unwinds a thread's host stack to its body: DisposeThread of itself, or
   of a parked thread woken for it. */
struct ThreadExit
{
};
}

static uint32_t next_thread_id = 0x00000101;
static std::vector<pm_thread *> thread_reap_list;
static const uint32_t default_thread_stack = 32 * 1024;

static void reap_threads()
{
    for(pm_thread *t : thread_reap_list)
    {
        if(t->co)
            free_coro(t->co);
        delete t;
    }
    thread_reap_list.clear();
}

static mco_coro *running_thread_coro(pm_thread *t)
{
    return t->co;
}


/* The main thread's record, made at the process's first Thread Manager
   call (by its main thread: that one is running). */
static pm_thread *main_thread_of(process_info_t *p)
{
    if(!p->main_thread)
    {
        pm_thread *m = new pm_thread;
        m->id = next_thread_id++;
        m->proc = p;
        m->main = true;
        m->state = kRunningThreadState;
        m->started = true;
        p->threads.insert(p->threads.begin(), m);
        p->main_thread = m;
        p->running_thread = m;
    }
    return p->main_thread;
}

static pm_thread *current_thread()
{
    process_info_t *p = current_process_info;
    if(!p)
        return nullptr;
    main_thread_of(p);
    return p->running_thread;
}

static pm_thread *find_thread(process_info_t *p, uint32_t id)
{
    if(!p)
        return nullptr;
    main_thread_of(p);
    if(id == kCurrentThreadID)
        return p->running_thread;
    if(id == kApplicationThreadID)
        return p->main_thread;
    for(pm_thread *t : p->threads)
        if(t->id == id && !t->finished)
            return t;
    return nullptr;
}

/* A Pascal procedure (ThreadID, long), the switcher and terminator kind. */
/* A routine a PowerPC caller gave: a transition vector, whose first word
   is in a loaded PowerPC fragment's code (a routine descriptor, $AAFE, is
   for Mixed Mode; anything else 68k code). Not the CPU mode at the call:
   a PowerPC call can reach Executor through a 68k patch of the trap. */
static bool ppc_routine(uint32_t proc)
{
    bool r = proc && READUW(proc) != 0xAAFE && ROMlib_cfm_ppc_code(READUL(proc));
    return r;
}

static void call_thread_proc(uint32_t proc, uint32_t id, uint32_t param, bool ppc = false)
{
    if(ppc)
    {
        callPPC(proc, { id, param });
        return;
    }
    EM_A7 -= 4;
    WRITEUL(EM_A7, id);
    EM_A7 -= 4;
    WRITEUL(EM_A7, param);
    execute68K(proc);
}

/* The next ready thread after from, round-robin, the main one included. */
static pm_thread *next_ready(process_info_t *p, pm_thread *from)
{
    auto &v = p->threads;
    size_t n = v.size();
    size_t at = std::find(v.begin(), v.end(), from) - v.begin();
    for(size_t k = 1; k <= n; k++)
    {
        pm_thread *t = v[(at + k) % n];
        if(t != from && !t->finished && t->state == kReadyThreadState)
            return t;
    }
    return nullptr;
}

/* The application's scheduler (SetThreadScheduler), if any: a thread ID
   to run, or kNoThreadID for ours to choose. */
static pm_thread *ask_scheduler(process_info_t *p, pm_thread *me, uint32_t suggested)
{
    if(!p->thread_scheduler)
        return nullptr;
    uint32_t saved = EM_A7;
    EM_A7 -= 16; /* SchedulerInfoRec */
    uint32_t rec = EM_A7;
    WRITEUL(rec, 16);
    WRITEUL(rec + 4, me->id);
    WRITEUL(rec + 8, suggested);
    WRITEUL(rec + 12, kNoThreadID);
    EM_A7 -= 4;
    WRITEUL(EM_A7, 0);
    EM_A7 -= 4;
    WRITEUL(EM_A7, rec);
    execute68K(US_TO_SYN68K(p->thread_scheduler));
    uint32_t chosen = READUL(EM_A7);
    EM_A7 = saved;
    pm_thread *t = chosen ? find_thread(p, chosen) : nullptr;
    return t && t->state == kReadyThreadState ? t : nullptr;
}

static void thread_body(pm_thread *t);

/* Run thread to instead of the running one (ours) and wait for our turn. */
static void thread_switch_to(process_info_t *p, pm_thread *to)
{
    pm_thread *me = p->running_thread;
    if(to == me)
        return;
    if(me->switch_out)
        call_thread_proc(me->switch_out, me->id, me->switch_out_param, me->ppc_switch_out);
    if(me->state == kRunningThreadState)
        me->state = kReadyThreadState;
    me->cpu.resize(syn68k_context_size());
    syn68k_save_context(me->cpu.data());
    me->cpu_state.resize(cpu_thread_state_size());
    cpu_save_thread_state(me->cpu_state.data());
    to->state = kRunningThreadState;
    if(!to->started)
    {
        /* Its first context is ours; the body moves it to its stack. */
        to->started = true;
        to->cpu = me->cpu;
        p->running_thread = to;
        to->co = new_coro(new std::function<void()>([to]() { thread_body(to); }));
    }
    else
    {
        syn68k_restore_context(to->cpu.data());
        p->running_thread = to;
    }

    wait_turn();
    /* Back: whoever switched to us restored our context. */
    cpu_restore_thread_state(me->cpu_state.data());
    reap_threads();
    me->state = kRunningThreadState;
    if(me->kill)
    {
        me->kill = false;
        if(me->main)
            throw ExitToShellException(); /* another thread quit the application */
        throw ThreadExit();
    }
    if(me->switch_in)
        call_thread_proc(me->switch_in, me->id, me->switch_in_param, me->ppc_switch_in);
}

/* A thread is done (its entry returned, it was disposed of, or it quit
   the application): tell who asked, and hand on. Runs on its coroutine,
   which ends after. */
static void thread_finish(pm_thread *t, uint32_t result, bool quit_app)
{
    process_info_t *p = t->proc;
    if(t->result_addr)
        WRITEUL(t->result_addr, result);
    if(t->terminator)
        call_thread_proc(t->terminator, t->id, t->terminator_param, t->ppc_terminator);
    t->finished = true;
    t->state = kStoppedThreadState;
    p->threads.erase(std::remove(p->threads.begin(), p->threads.end(), t), p->threads.end());
    if(t->stack)
        DisposePtr(t->stack);
    t->stack = nullptr;

    pm_thread *next;
    if(quit_app)
    {
        next = p->main_thread;
        next->kill = true;
    }
    else if(t->return_to && !t->return_to->finished)
        next = t->return_to;
    else
    {
        next = next_ready(p, t);
        if(!next)
            next = p->main_thread; /* the main thread runs, stopped or not */
    }
    next->state = kRunningThreadState;
    syn68k_restore_context(next->cpu.data());
    thread_reap_list.push_back(t);
    p->running_thread = next;
}

/* A thread's life, on its coroutine. */
static void thread_body(pm_thread *t)
{
    wait_turn();
    traps::served_entry = nullptr; /* its entry is guest code */
    syn68k_restore_context(t->cpu.data());
    uint32_t result = 0;
    bool quit_app = false;
    try
    {
        if(t->kill)
            throw ThreadExit();
        if(t->switch_in)
            call_thread_proc(t->switch_in, t->id, t->switch_in_param, t->ppc_switch_in);
        EM_A6 = 0;
        uint32_t top = (US_TO_SYN68K(t->stack) + t->stack_size) & ~15u;
        if(t->ppc_entry)
            result = callPPCOnStack(t->entry, top, { t->param });
        else
        {
            EM_A7 = top;
            EM_A7 -= 4;
            WRITEUL(EM_A7, 0); /* the result */
            EM_A7 -= 4;
            WRITEUL(EM_A7, t->param);
            execute68K(t->entry);
            result = READUL(EM_A7);
        }
    }
    catch(const ThreadExit &)
    {
        result = t->exit_result;
    }
    catch(const ExitToShellException &)
    {
        quit_app = true;
    }
    thread_finish(t, result, quit_app);
}

/* The application quits: its threads are disposed of, each unwinding on
   its own coroutine (termination procs run), before the process goes. */
static void threads_shutdown(process_info_t *p)
{
    if(!p->main_thread)
        return;
    /* One at a time, from the live list: while one unwinds, its
       termination and switcher procedures run 68k code that may yield, so
       others can finish (and be reaped) meanwhile. */
    for(;;)
    {
        pm_thread *t = nullptr;
        for(pm_thread *u : p->threads)
            if(!u->main && !u->finished)
            {
                t = u;
                break;
            }
        if(!t)
            break;
        if(t->started)
        {
            t->kill = true;
            t->return_to = p->main_thread;
            try
            {
                thread_switch_to(p, t);
            }
            catch(const ExitToShellException &)
            {
            }
        }
        else
        {
            if(t->stack)
                DisposePtr(t->stack);
            p->threads.erase(std::remove(p->threads.begin(), p->threads.end(), t), p->threads.end());
            delete t;
        }
    }
    reap_threads();
    p->threads.clear();
    delete p->main_thread;
    p->main_thread = nullptr;
    p->running_thread = nullptr;
}

/* StackSpace in a thread other than the main one: down to its stack's
   bottom. 0: the main thread's (the application's) stack. */
uint32_t Executor::ROMlib_thread_stack_low()
{
    process_info_t *p = current_process_info;
    if(!p || !p->running_thread || p->running_thread->main || !p->running_thread->stack)
        return 0;
    return US_TO_SYN68K(p->running_thread->stack);
}

OSErr Executor::C_NewThread(LONGINT threadStyle, ProcPtr threadEntry, LONGINT threadParam,
                            LONGINT stackSize, LONGINT options, GUEST<LONGINT> *threadResult,
                            GUEST<LONGINT> *threadMade)
{
    process_info_t *p = current_process_info;
    if(!p || !threadEntry)
        return paramErr;
    main_thread_of(p);
    if(options & kUsePremadeThread)
    {
        if(p->thread_pool > 0)
            p->thread_pool--;
        else if(!(options & kCreateIfNeeded))
            return threadTooManyReqsErr;
    }
    uint32_t size = stackSize > 0 ? stackSize : default_thread_stack;
    Ptr stack;
    {
        TheZoneGuard guard(LM(ApplZone));
        stack = NewPtr(size);
    }
    if(!stack)
        return memFullErr;
    pm_thread *t = new pm_thread;
    t->id = next_thread_id++;
    t->proc = p;
    t->style = threadStyle;
    t->entry = US_TO_SYN68K(threadEntry);
    t->ppc_entry = ppc_routine(t->entry);
    t->param = threadParam;
    t->result_addr = threadResult ? US_TO_SYN68K(threadResult) : 0;
    t->stack = stack;
    t->stack_size = size;
    t->state = (options & kNewSuspend) ? kStoppedThreadState : kReadyThreadState;
    p->threads.push_back(t);
    if(threadMade)
        *threadMade = t->id;
    return noErr;
}

OSErr Executor::C_DisposeThread(LONGINT threadToDump, LONGINT threadResult, Boolean recycleThread)
{
    process_info_t *p = current_process_info;
    pm_thread *t = find_thread(p, threadToDump);
    if(!t)
        return threadNotFoundErr;
    if(t->main)
        return threadProtocolErr;
    if(recycleThread)
        p->thread_pool++;
    pm_thread *me = p->running_thread;
    t->exit_result = threadResult;
    if(t == me)
        throw ThreadExit(); /* to its body, which finishes it */
    if(!t->started)
    {
        if(t->result_addr)
            WRITEUL(t->result_addr, threadResult);
        if(t->terminator)
            call_thread_proc(t->terminator, t->id, t->terminator_param, t->ppc_terminator);
        if(t->stack)
            DisposePtr(t->stack);
        p->threads.erase(std::remove(p->threads.begin(), p->threads.end(), t), p->threads.end());
        delete t;
        return noErr;
    }
    /* Parked: it wakes to unwind, then hands back to us. */
    t->kill = true;
    t->return_to = me;
    thread_switch_to(p, t);
    return noErr;
}

OSErr Executor::C_YieldToThread(LONGINT suggestedThread)
{
    process_info_t *p = current_process_info;
    if(!p || !p->main_thread || p->threads.size() < 2)
        return noErr; /* nobody else to run */
    pm_thread *me = p->running_thread;
    pm_thread *to = nullptr;
    if(suggestedThread)
    {
        to = find_thread(p, suggestedThread);
        if(to && to->state != kReadyThreadState)
            to = nullptr;
    }
    if(!to)
        to = ask_scheduler(p, me, suggestedThread);
    if(!to)
        to = next_ready(p, me);
    if(to && to != me)
        thread_switch_to(p, to);
    return noErr;
}

OSErr Executor::C_GetCurrentThread(GUEST<LONGINT> *currentThreadID)
{
    pm_thread *me = current_thread();
    if(!me)
        return threadProtocolErr;
    *currentThreadID = me->id;
    return noErr;
}

OSErr Executor::C_GetThreadState(LONGINT threadToGet, GUEST<INTEGER> *threadState)
{
    pm_thread *t = find_thread(current_process_info, threadToGet);
    if(!t)
        return threadNotFoundErr;
    *threadState = t->state;
    return noErr;
}

static OSErr set_thread_state(LONGINT threadToSet, INTEGER newState, LONGINT suggestedThread)
{
    process_info_t *p = current_process_info;
    pm_thread *t = find_thread(p, threadToSet);
    if(!t)
        return threadNotFoundErr;
    pm_thread *me = p->running_thread;
    if(t != me)
    {
        if(newState == kRunningThreadState)
            return threadProtocolErr;
        t->state = newState;
        return noErr;
    }
    if(newState == kRunningThreadState)
        return noErr;
    /* The running thread steps aside: the suggested one, else the next. */
    pm_thread *to = nullptr;
    if(suggestedThread)
    {
        to = find_thread(p, suggestedThread);
        if(to && (to == me || to->state != kReadyThreadState))
            to = nullptr;
    }
    if(!to)
        to = ask_scheduler(p, me, suggestedThread);
    if(!to)
        to = next_ready(p, me);
    if(!to)
        return noErr; /* nobody to run instead: it keeps running */
    me->state = newState;
    pm_thread *saved = me;
    thread_switch_to(p, to);
    (void)saved;
    return noErr;
}

OSErr Executor::C_SetThreadState(LONGINT threadToSet, INTEGER newState, LONGINT suggestedThread)
{
    return set_thread_state(threadToSet, newState, suggestedThread);
}

OSErr Executor::C_SetThreadStateEndCritical(LONGINT threadToSet, INTEGER newState,
                                            LONGINT suggestedThread)
{
    if(current_process_info && current_process_info->thread_critical > 0)
        current_process_info->thread_critical--;
    return set_thread_state(threadToSet, newState, suggestedThread);
}

OSErr Executor::C_ThreadBeginCritical()
{
    if(current_process_info)
        current_process_info->thread_critical++;
    return noErr;
}

OSErr Executor::C_ThreadEndCritical()
{
    if(current_process_info && current_process_info->thread_critical > 0)
        current_process_info->thread_critical--;
    return noErr;
}

OSErr Executor::C_SetThreadScheduler(ProcPtr threadScheduler)
{
    if(!current_process_info)
        return threadProtocolErr;
    main_thread_of(current_process_info);
    current_process_info->thread_scheduler = (Ptr)threadScheduler;
    return noErr;
}

OSErr Executor::C_SetThreadSwitcher(LONGINT thread, ProcPtr threadSwitcher,
                                    LONGINT switchProcParam, Boolean inOrOut)
{
    pm_thread *t = find_thread(current_process_info, thread);
    if(!t)
        return threadNotFoundErr;
    uint32_t proc = threadSwitcher ? US_TO_SYN68K(threadSwitcher) : 0;
    if(inOrOut)
    {
        t->switch_in = proc;
        t->switch_in_param = switchProcParam;
        t->ppc_switch_in = ppc_routine(proc);
    }
    else
    {
        t->switch_out = proc;
        t->switch_out_param = switchProcParam;
        t->ppc_switch_out = ppc_routine(proc);
    }
    return noErr;
}

OSErr Executor::C_SetThreadTerminator(LONGINT thread, ProcPtr threadTerminator,
                                      LONGINT terminationProcParam)
{
    pm_thread *t = find_thread(current_process_info, thread);
    if(!t)
        return threadNotFoundErr;
    t->terminator = threadTerminator ? US_TO_SYN68K(threadTerminator) : 0;
    t->terminator_param = terminationProcParam;
    t->ppc_terminator = ppc_routine(t->terminator);
    return noErr;
}

OSErr Executor::C_SetDebuggerNotificationProcs(ProcPtr, ProcPtr, ProcPtr)
{
    return noErr;
}

OSErr Executor::C_CreateThreadPool(LONGINT, INTEGER numToCreate, LONGINT)
{
    if(!current_process_info)
        return threadProtocolErr;
    current_process_info->thread_pool += std::max<INTEGER>(numToCreate, 0);
    return noErr;
}

OSErr Executor::C_GetFreeThreadCount(LONGINT, GUEST<INTEGER> *freeCount)
{
    *freeCount = current_process_info ? current_process_info->thread_pool : 0;
    return noErr;
}

OSErr Executor::C_GetSpecificFreeThreadCount(LONGINT, LONGINT, GUEST<INTEGER> *freeCount)
{
    *freeCount = current_process_info ? current_process_info->thread_pool : 0;
    return noErr;
}

OSErr Executor::C_GetDefaultThreadStackSize(LONGINT, GUEST<LONGINT> *stackSize)
{
    *stackSize = default_thread_stack;
    return noErr;
}

OSErr Executor::C_ThreadCurrentStackSpace(LONGINT thread, GUEST<LONGINT> *freeStack)
{
    process_info_t *p = current_process_info;
    pm_thread *t = find_thread(p, thread);
    if(!t)
        return threadNotFoundErr;
    if(t->main)
        *freeStack = t == p->running_thread ? StackSpace() : 0;
    else if(t == p->running_thread)
        *freeStack = EM_A7 - US_TO_SYN68K(t->stack);
    else
        *freeStack = t->stack_size; /* parked: an estimate */
    return noErr;
}

/* A task reference is the process (its serial number's low long). */
static process_info_t *process_of_task_ref(LONGINT ref)
{
    for(process_info_t *q = process_info_list; q; q = q->next)
        if(q->state != process_info_t::dead && (LONGINT)q->serial_number.lowLongOfPSN == ref)
            return q;
    return nullptr;
}

OSErr Executor::C_GetThreadCurrentTaskRef(GUEST<LONGINT> *threadTRef)
{
    if(!current_process_info)
        return threadProtocolErr;
    *threadTRef = current_process_info->serial_number.lowLongOfPSN;
    return noErr;
}

/* MacPhoenix: a task reference no process has is threadProtocolErr, before
   the thread is looked for, as Mac OS 9.0.4 answers (a probe on the G3:
   task reference 0, any thread). The 8.6 Finder polls its main thread
   with 0 and quits on threadNotFoundErr. */
OSErr Executor::C_GetThreadStateGivenTaskRef(LONGINT threadTRef, LONGINT threadToGet,
                                             GUEST<INTEGER> *threadState)
{
    process_info_t *p = process_of_task_ref(threadTRef);
    if(!p)
        return threadProtocolErr;
    pm_thread *t = find_thread(p, threadToGet);
    if(!t)
        return threadNotFoundErr;
    *threadState = t->state;
    return noErr;
}

OSErr Executor::C_SetThreadReadyGivenTaskRef(LONGINT threadTRef, LONGINT threadToSet)
{
    process_info_t *p = process_of_task_ref(threadTRef);
    if(!p)
        return threadProtocolErr;
    pm_thread *t = find_thread(p, threadToSet);
    if(!t)
        return threadNotFoundErr;
    if(t->state == kStoppedThreadState)
        t->state = kReadyThreadState;
    return noErr;
}
