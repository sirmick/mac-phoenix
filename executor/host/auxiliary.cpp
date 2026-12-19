/* A/UX programs in the running session. Only the front end can import a
 * file. A guest pathname is never passed to the host filesystem. */
#include "../core/aux68k/runtime.h"
#include "../core/aux68k/terminal.h"
#include "internal.h"
#include <Gestalt.h>
#include <QuickDraw.h>
#include <OSUtil.h>
#include <OSEvent.h>
#include <ToolboxUtil.h>
#include <quickdraw/cquick.h>
#include <DialogMgr.h>
#include <FontMgr.h>
#include <MenuMgr.h>
#include <TextEdit.h>
#include <WindowMgr.h>
#include <rsys/process.h>
#include <MemoryMgr.h>
#include <ToolboxEvent.h>
#include <mman/mman.h>
#include <osevent/osevent.h>
#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>
#include <memory>
#include <syn68k_public.h>
#include <time/syncint.h>

namespace executor_host::session
{
namespace
{
// Allocate outside the foreground application's zone. Dispose only the
// original ROMlib pointer, never a value supplied by the UNIX process.
std::shared_ptr<uint8_t> mac_new_ptr(uint32_t size)
{
    using namespace Executor;
    auto err = int16_t(LM(MemErr));
    Ptr ptr = NewPtrSysClear(size);
    LM(MemErr) = err;
    if (!ptr) return {};
    return {reinterpret_cast<uint8_t *>(ptr), [](uint8_t *p) {
        auto saved = int16_t(LM(MemErr));
        DisposePtr(reinterpret_cast<Ptr>(p));
        LM(MemErr) = saved;
    }};
}

// Sample global coordinates without polling or removing Finder events.
aux68k::Runtime::EventState mac_event_state()
{
    using namespace Executor;
    auto point = LMGetMouseLocation2();
    return {C_TickCount(), point.v, point.h, uint16_t(ROMlib_GetModifiers())};
}

bool mac_init_manager(uint16_t op, uint8_t (&globals)[aux68k::Runtime::qdSize])
{
    using namespace Executor;
    static_assert(sizeof(QDGlobals) == sizeof globals);
    static_assert(offsetof(QDGlobals, thePort) == sizeof globals - 4);
    if (!process_is_coff() || EM_A5 != US_TO_SYN68K(LMGetCurrentA5())) return false;
    if (op == 0xa090)
    {
        SysEnvRec env{};
        if (SysEnvirons(1, &env) != noErr) return false;
        env.sysVRefNum = -1; // the hybrid sees a single volume
        memcpy(globals, &env, sizeof env);
        return true;
    }
    if (op == 0xa9b9)
    {
        auto cursor = C_GetCursor((globals[0] << 8) | globals[1]);
        if (!cursor || !*cursor || GetHandleSize((Handle)cursor) < int(sizeof(Cursor))) return false;
        memcpy(globals, *cursor, sizeof(Cursor));
        return true;
    }
    if (op == 0xa88c || op == 0xa88b || op == 0xa9d2)
    {
        static_assert(offsetof(GrafPort, txFont) == 68 && offsetof(GrafPort, txSize) == 74);
        GrafPort metrics = *LMGetWMgrPort();
        ThePortGuard guard(&metrics);
        metrics.txFont = (globals[0] << 8) | globals[1];
        metrics.txSize = (globals[2] << 8) | globals[3];
        if (op == 0xa9d2)
        {
            // Keep the nested pointers and ROMlib's private TE state
            // local. The guest installs its own text handle and port.
            static_assert(offsetof(TERec, hText) == 62 && offsetof(TERec, inPort) == 82);
            Rect dest, view;
            memcpy(&dest, globals + 4, sizeof dest);
            memcpy(&view, globals + 12, sizeof view);
            auto te = C_TENew(&dest, &view);
            if (!te) return false;
            TERec copy = **te;
            copy.wordBreak = copy.clikLoop = copy.highHook = copy.caretHook = nullptr;
            copy.hText = nullptr;
            copy.inPort = nullptr;
            copy.recalBack = copy.recalLines = 0;
            C_TEDispose(te);
            memset(globals, 0, sizeof globals);
            memcpy(globals, &copy, sizeof copy);
            return true;
        }
        if (op == 0xa88b)
        {
            FontInfo info{};
            C_GetFontInfo(&info);
            memcpy(globals, &info, sizeof info);
            return true;
        }
        auto width = C_StringWidth(globals + 4);
        globals[0] = width >> 8;
        globals[1] = width;
        return true;
    }
    if (op == 0xa063 || op == 0xa036)
    {
        if (op == 0xa063) MaxApplZone();
        else MoreMasters();
        return LMGetMemErr() == 0;
    }
    if (op == 0xa8fe)
    {
        C_InitFonts();
        return true;
    }
    if (op == 0xa912 || op == 0xa86f)
    {
        static_assert(sizeof(GrafPort) == aux68k::Runtime::portSize);
        GrafPort copy{};
        if (op == 0xa912)
        {
            auto port = LMGetWMgrPort();
            if (!port) return false;
            C_SetPort(port);
            C_InitWindows();
            if (!LMGetMenuList() || qdGlobals().thePort != port) return false;
            copy = *port;
        }
        else
        {
            // The real port is temporary. Only copy value fields and
            // rectangular regions. The UNIX machine supplies its own handles.
            static_assert(sizeof(GrafPort) + 2 * sizeof(Region) <= sizeof globals);
            ThePortGuard guard;
            C_OpenPort(&copy);
            auto vis = copy.visRgn.get(), clip = copy.clipRgn.get();
            bool ok = vis && *vis && clip && *clip && (*vis)->rgnSize == 10 && (*clip)->rgnSize == 10;
            if (ok)
            {
                memcpy(globals + sizeof copy, *vis, sizeof(Region));
                memcpy(globals + sizeof copy + sizeof(Region), *clip, sizeof(Region));
            }
            C_ClosePort(&copy);
            if (!ok) return false;
        }
        copy.portBits.baseAddr = nullptr;
        copy.visRgn = copy.clipRgn = nullptr;
        copy.picSave = copy.rgnSave = copy.polySave = nullptr;
        copy.grafProcs = nullptr;
        memcpy(globals, &copy, sizeof copy);
        return true;
    }
    // ROMlib InitWindows already ran InitMenus for this process.
    if (op == 0xa930) return LMGetMenuList() != nullptr;
    if (op == 0xa9cc)
    {
        C_TEInit();
        return LMGetTEScrpHandle() != nullptr;
    }
    if (op == 0xa97b)
    {
        C_InitDialogs(nullptr);
        return true;
    }
    if (op != 0xa86e) return false;
    auto qd = reinterpret_cast<QDGlobals *>(LMGetCurrentA5() - sizeof(QDGlobals));
    C_InitGraf(&qd->thePort);
    if (&qdGlobals() != qd || qd->thePort) return false;
    // Copy the value fields only. Direct framebuffer access needs a
    // guest mapping and cannot use the Mac screen's raw base address.
    QDGlobals copy = *qd;
    memset(copy.privates, 0, sizeof copy.privates);
    copy.screenBits.baseAddr = nullptr;
    memcpy(globals, &copy, sizeof copy);
    return true;
}

std::unique_ptr<aux68k::Runtime> runtime;
// Terminal has its own guest-only files. It cannot access the automation
// session or pass a path to the native file importer.
std::unique_ptr<aux68k::Runtime> terminal;
// Publish the callback once the guest CPU is initialised (first event).
bool installed = false;

int32_t terminal_call(unsigned op, uint32_t buf, unsigned len, uint32_t name)
{
    if (op == termOpen)
    {
        terminal = std::make_unique<aux68k::Runtime>();
        return 0;
    }
    if (!terminal) return -1;
    auto &r = *terminal;
    if (op == termClose)
    {
        terminal.reset();
        return 0;
    }
    if (op == termStart)
    {
        r.stop();
        if (!r.start({"/bin/sh", "-i"}).empty()) return -1;
        Executor::background_slice = aux_tick;
        return 0;
    }
    if (op == termStatus) return r.running() ? -1 : r.status();
    if (!buf || len > (1u << 20) || uint64_t(buf) + len > ROMlib_sizes[0]) return -1;
    char *bytes = reinterpret_cast<char *>(SYN68K_TO_US(buf));
    if (op == termLoad)
    {
        if (!name || uint64_t(name) + 256 > ROMlib_sizes[0]) return -1;
        auto path = reinterpret_cast<const char *>(SYN68K_TO_US(name));
        return r.put(std::string(path + 1, uint8_t(path[0])), std::string(bytes, len)) ? 0 : -1;
    }
    if (op == termInput) return r.input(std::string(bytes, len), !len) ? 0 : -1;
    if (op == termRead)
    {
        r.run(32);
        auto output = r.output(len);
        memcpy(bytes, output.data(), output.size());
        return output.size();
    }
    return -1;
}

syn68k_addr_t terminal_entry(syn68k_addr_t, void *)
{
    EM_D0 = terminal_call(EM_D0, EM_A0, EM_D1, EM_A1);
    return POPADDR();
}

std::string failure(const std::string &message)
{
    return "{\"error\":" + json_string(message) + "}";
}
} // namespace

void aux_prepare()
{
    Executor::background_slice = nullptr;
    installed = false;
    terminal.reset();
    runtime.reset();
}

// Only event calls and requests can switch the active process. A CPU
// slice hook may run inside a Toolbox call or a Mac context switch.
static void advance(unsigned rounds, bool event)
{
    if (!runtime || !runtime->running() || Executor::process_is_coff()) return;
    if (runtime->coffName().empty()) runtime->run(rounds);
    if (event && runtime->running() && !runtime->coffName().empty())
        Executor::process_coff_step(runtime->coffName(), [] {
            runtime->run(256);
            return runtime->running() && !runtime->coffName().empty();
        });
}

void aux_tick()
{
    using Clock = std::chrono::steady_clock;
    static Clock::time_point next;
    if (!installed)
    {
        Executor::C_SetGestaltValue(terminalSelector, callback_install(terminal_entry, nullptr));
        installed = true;
    }
    if ((!runtime || !runtime->running()) && (!terminal || !terminal->running()))
    {
        Executor::background_slice = nullptr;
        return;
    }
    if (Clock::now() < next) return;
    advance(2, false);
    if (terminal) terminal->run(2);
    next = Clock::now() + std::chrono::milliseconds(1);
}

void aux_event()
{
    aux_tick();
    // Finder may poll thousands of times a second. Bound automatic
    // session turns to one per tick. Explicit requests still step now.
    if (runtime && runtime->running() && !runtime->coffName().empty())
    {
        static uint32_t lastTick;
        auto now = Executor::C_TickCount();
        if (now == lastTick) return;
        lastTick = now;
        advance(2, true);
    }
}

std::optional<std::string> aux_request(const std::string &op, const std::string &arg)
{
    if (op == "aux-reset" || op == "aux-stop")
    {
        if (!terminal) Executor::background_slice = nullptr;
        if (runtime && runtime->running() && !runtime->coffName().empty())
        {
            Executor::process_coff_step(runtime->coffName(), [] {
                runtime->stop(); // release live Toolbox objects in their owning partition
                return false;
            });
        }
        else if (runtime) runtime->stop();
        if (op == "aux-reset") runtime.reset();
        return "true";
    }
    if (!runtime) runtime = std::make_unique<aux68k::Runtime>(mac_new_ptr, mac_event_state,
                                                             mac_init_manager, aux68k::Runtime::macToolbox);
    auto &r = *runtime;
    if (op == "aux-key" || op == "aux-click")
    {
        using namespace Executor;
        if (!r.running() || r.coffName().empty() || ROMlib_front_process_name() != r.coffName())
            return failure("no foreground hybrid");
        if (op == "aux-click")
        {
            std::istringstream coords(arg);
            int16_t x, y;
            if (!(coords >> x >> y) || !(coords >> std::ws).eof()) return failure("expected x y");
            for (auto what : {mouseDown, mouseUp})
            {
                GUEST<EvQElPtr> event{};
                if (PPostEvent(what, 0, &event) != noErr) return failure("mouse event not queued");
                event->evtQWhere = Point{y, x};
                if (what == mouseDown) event->evtQModifiers &= ~btnState;
                else event->evtQModifiers |= btnState;
            }
            return "true";
        }
        unsigned message = 0;
        if (arg == "return") message = 0x240d;
        else if (arg == "command-period") message = 0x2f2e;
        else
        {
            // ADB key code in the high byte, translated character in the low byte.
            std::istringstream key(arg);
            if (!(key >> std::hex >> message) || !(key >> std::ws).eof() || message > 0x7fff)
                return failure("expected a key name or hex key message");
        }
        GUEST<EvQElPtr> event{};
        if (PPostEvent(keyDown, message, &event) != noErr)
            return failure("key not queued");
        if (arg == "command-period") event->evtQModifiers |= cmdKey;
        return "true";
    }
    if (op == "aux-load")
    {
        auto sep = arg.find(' ');
        if (sep == std::string::npos) return failure("expected /guest/path and source file");
        std::ifstream file(arg.substr(sep + 1), std::ios::binary | std::ios::ate);
        auto size = file.tellg();
        if (!file || size < 0 || size > (1 << 20)) return failure("cannot import file or over 1 MiB");
        std::string bytes(size_t(size), '\0');
        if (!file.seekg(0).read(bytes.data(), size)) return failure("short read");
        if (!r.put(arg.substr(0, sep), std::move(bytes))) return failure("invalid guest path, busy or full");
        return "true";
    }
    if (op == "aux-shell" || op == "aux-exec")
    {
        std::vector<std::string> args;
        if (op == "aux-shell")
        {
            args = {"/bin/sh"};
            if (!arg.empty()) args.insert(args.end(), {"-c", arg});
        }
        else
        {
            size_t start = 0;
            for (;;)
            {
                auto end = arg.find('\n', start);
                args.push_back(arg.substr(start, end - start));
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
        auto err = r.start(args);
        if (!err.empty()) return failure(err);
    }
    else if (op == "aux-input" || op == "aux-eof")
    {
        if (!r.running()) return failure("no active program");
        if (!r.input(arg, op == "aux-eof")) return failure("stdin closed or full");
    }
    else if (op != "aux-poll")
        return std::nullopt;
    advance(256, true);
    if (r.running()) Executor::background_slice = aux_tick;
    return "{\"status\":" + std::to_string(r.status()) + ",\"output\":" + json_string(r.output()) +
           ",\"error\":" + json_string(r.error()) + "}";
}
} // namespace executor_host::session
