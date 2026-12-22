/* A/UX programs in the running session. Only the front end can import a
 * file. A guest pathname is never passed to the host filesystem. */
#include "../core/aux68k/worker.h"
#include <vclock.h>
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
#include <system_error>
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
// Destroy the worker before either session. A deterministic clock runs
// guest hooks on the Mac thread, so it keeps the synchronous path.
std::unique_ptr<aux68k::Worker> worker;
bool workerUnavailable = false;

// Browser file reads proxy to the main thread, which can itself be
// waiting for the UNIX worker to yield. Keep mounted jobs local there.
bool localVolume(const aux68k::Runtime &job)
{
#ifdef __EMSCRIPTEN__
    return job.mounted();
#else
    return false;
#endif
}

void schedule(aux68k::Runtime &job)
{
    if (!job.runnable()) return;
    if (localVolume(job))
    {
        Executor::background_slice = aux_tick;
        return;
    }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    if (!worker && !workerUnavailable && !vclock_enabled)
    {
        try
        {
            worker = std::make_unique<aux68k::Worker>();
        }
        catch (const std::system_error &e)
        {
            // Keep both sessions on the slice hook if thread creation fails.
            workerUnavailable = true;
            fprintf(stderr, "A/UX worker unavailable: %s\n", e.what());
        }
    }
#endif
    if (worker)
        worker->submit(job);
    else
        Executor::background_slice = aux_tick;
}

// The two callers below also replace or discard their session. Withdraw
// it before inspecting it, then lend back only a runnable UNIX job.
struct Access
{
    std::unique_ptr<aux68k::Runtime> &job;
    explicit Access(std::unique_ptr<aux68k::Runtime> &r) : job(r)
    {
        if (worker && job) worker->take(*job);
    }
    ~Access()
    {
        if (job) schedule(*job);
    }
};

// Publish the callback once the guest CPU is initialised (first event).
bool installed = false;

// ROMlib has one COFF process. A second session waits at UI_ATTACHLAYER
// until the current one returns to UNIX. No scheduler lock spans a switch.
aux68k::Runtime *coffOwner = nullptr;

std::unique_ptr<aux68k::Runtime> newSession()
{
    return std::make_unique<aux68k::Runtime>(mac_new_ptr, mac_event_state,
                                             mac_init_manager, aux68k::Runtime::macToolbox);
}

void stopSession(aux68k::Runtime &job)
{
    if (coffOwner == &job)
    {
        Executor::process_coff_step(job.coffName(), [&job] {
            job.stop(); // release live Toolbox objects in their owning partition
            return false;
        });
        coffOwner = nullptr;
    }
    else job.stop();
}

int32_t terminal_call(unsigned op, uint32_t buf, unsigned len, uint32_t name)
{
    Access access(terminal);
    if (op == termOpen)
    {
        if (terminal) stopSession(*terminal);
        terminal = newSession();
        return 0;
    }
    if (!terminal) return -1;
    auto &r = *terminal;
    if (op == termClose)
    {
        stopSession(r);
        terminal.reset();
        return 0;
    }
    if (op == termStart)
    {
        stopSession(r);
        if (!r.start({"/bin/sh", "-i"}, aux68k::Runtime::Stdio::Terminal).empty()) return -1;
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
        if (!worker && r.runnable()) r.run(32);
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
    coffOwner = nullptr;
    worker.reset();
    workerUnavailable = false;
    terminal.reset();
    runtime.reset();
}

// Only event calls and requests can switch the active process.
static void advanceMac(aux68k::Runtime &job)
{
    if (Executor::process_is_coff() || (coffOwner && coffOwner != &job)) return;
    coffOwner = &job;
    Executor::process_coff_step(job.coffName(), [&job] {
        job.run(256, 256);
        return job.running() && !job.coffName().empty();
    });
    if (!job.running() || job.coffName().empty()) coffOwner = nullptr;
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
    bool unixReady = runtime && (!worker || localVolume(*runtime)) && runtime->runnable();
    bool terminalReady = terminal && !worker && terminal->runnable();
    if (!unixReady && !terminalReady)
    {
        Executor::background_slice = nullptr;
        return;
    }
    if (Clock::now() < next) return;
    // A pipe chain can spend most rounds on short traps or parked I/O.
    // Allow more rounds but bound the total guest work on the Mac thread.
    if (unixReady) runtime->run(32);
    if (terminalReady) terminal->run(2);
    next = Clock::now() + std::chrono::milliseconds(1);
}

void aux_event()
{
    aux_tick();
    // Automatic hybrid turns need the Mac world, at most once per
    // tick. The worker can reach attach between event calls.
    for (auto *job : {terminal.get(), runtime.get()})
    {
        if (!job || (coffOwner && coffOwner != job) || (worker && worker->owns(*job))) continue;
#ifndef __EMSCRIPTEN__
        // CommandShell can change files without a host request. Checkpoint
        // only while the worker has relinquished the session.
        if (job->mounted())
        {
            using Clock = std::chrono::steady_clock;
            static Clock::time_point next;
            if (Clock::now() >= next)
            {
                next = Clock::now() + std::chrono::seconds(2);
                if (auto err = job->sync(); !err.empty()) fprintf(stderr, "%s\n", err.c_str());
            }
        }
#endif
        if (!job->running() || job->coffName().empty()) continue;
        static uint32_t lastTick;
        auto now = Executor::C_TickCount();
        if (now == lastTick) return;
        lastTick = now;
        advanceMac(*job);
        schedule(*job);
        return;
    }
}

std::optional<std::string> aux_request(const std::string &op, const std::string &arg)
{
    Access access(runtime);
    if (op == "aux-reset" || op == "aux-stop")
    {
        if (!terminal) Executor::background_slice = nullptr;
        if (runtime)
        {
            if (auto err = runtime->sync(); !err.empty()) return failure(err);
            stopSession(*runtime);
        }
        if (op == "aux-reset") runtime.reset();
        return "true";
    }
    if (!runtime) runtime = newSession();
    auto &r = *runtime;
    if (op == "aux-mount")
    {
        auto sep = arg.find('\n');
        auto err = r.mount(arg.substr(0, sep), sep == arg.npos ? arg + ".aux-overlay" : arg.substr(sep + 1));
        return err.empty() ? "true" : failure(err);
    }
    if (op == "aux-sync")
    {
        auto err = r.sync();
        return err.empty() ? "true" : failure(err);
    }
    if (op == "aux-key" || op == "aux-click" || op == "aux-drag")
    {
        using namespace Executor;
        if (coffOwner != &r || !r.running() || r.coffName().empty() || ROMlib_front_process_name() != r.coffName())
            return failure("no foreground hybrid");
        if (op == "aux-click" || op == "aux-drag")
        {
            std::istringstream coords(arg);
            int16_t x, y, endX, endY;
            if (!(coords >> x >> y)) return failure("expected x y");
            endX = x;
            endY = y;
            if (op == "aux-drag" && !(coords >> endX >> endY)) return failure("expected x y endX endY");
            if (!(coords >> std::ws).eof()) return failure("extra coordinates");
            for (auto what : {mouseDown, mouseUp})
            {
                GUEST<EvQElPtr> event{};
                if (PPostEvent(what, 0, &event) != noErr) return failure("mouse event not queued");
                event->evtQWhere = what == mouseDown ? Point{y, x} : Point{endY, endX};
                if (what == mouseDown) event->evtQModifiers &= ~btnState;
                else event->evtQModifiers |= btnState;
            }
            return "true";
        }
        unsigned message = 0;
        if (arg == "return") message = 0x240d;
        else if (arg == "command-period") message = 0x2f2e;
        else if (arg == "command-n") message = 0x2d6e;
        else if (arg == "command-w") message = 0x0d77;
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
        if (arg == "command-period" || arg == "command-n" || arg == "command-w") event->evtQModifiers |= cmdKey;
        return "true";
    }
    if (op == "aux-load")
    {
        auto sep = arg.find(' ');
        if (sep == std::string::npos) return failure("expected /guest/path and source file");
        std::ifstream file(arg.substr(sep + 1), std::ios::binary);
        if (!file || !r.importFile(arg.substr(0, sep), file))
            return failure("cannot import file, invalid guest path, busy or full");
        if (auto err = r.sync(); !err.empty()) return failure(err);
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
    if (op != "aux-poll" && r.running() && r.coffName().empty()) r.run(256, 512);
    if (r.running() && !r.coffName().empty()) advanceMac(r);
    if (auto err = r.sync(); !err.empty()) return failure(err);
    return "{\"status\":" + std::to_string(r.status()) + ",\"output\":" + json_string(r.output()) +
           ",\"error\":" + json_string(r.error()) + "}";
}
} // namespace executor_host::session
