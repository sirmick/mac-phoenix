/* A/UX programs in the running session. Only the front end can import a
 * file. A guest pathname is never passed to the host filesystem. */
#include "../core/aux68k/runtime.h"
#include "../core/aux68k/terminal.h"
#include "internal.h"
#include <Gestalt.h>
#include <MemoryMgr.h>
#include <ToolboxEvent.h>
#include <mman/mman.h>
#include <osevent/osevent.h>
#include <chrono>
#include <cstring>
#include <fstream>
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
    if (runtime) runtime->run(2);
    if (terminal) terminal->run(2);
    next = Clock::now() + std::chrono::milliseconds(1);
}

std::optional<std::string> aux_request(const std::string &op, const std::string &arg)
{
    if (op == "aux-reset")
    {
        if (!terminal) Executor::background_slice = nullptr;
        runtime.reset();
        return "true";
    }
    if (!runtime) runtime = std::make_unique<aux68k::Runtime>(mac_new_ptr, mac_event_state);
    auto &r = *runtime;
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
    r.run(256);
    if (r.running()) Executor::background_slice = aux_tick;
    return "{\"status\":" + std::to_string(r.status()) + ",\"output\":" + json_string(r.output()) +
           ",\"error\":" + json_string(r.error()) + "}";
}
} // namespace executor_host::session
