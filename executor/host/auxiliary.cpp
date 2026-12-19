/* A/UX programs in the running session. Only the front end can import a
 * file. A guest pathname is never passed to the host filesystem. */
#include "../core/aux68k/runtime.h"
#include "internal.h"
#include <chrono>
#include <fstream>
#include <memory>
#include <time/syncint.h>

namespace executor_host::session
{
namespace
{
std::unique_ptr<aux68k::Runtime> runtime;

std::string failure(const std::string &message)
{
    return "{\"error\":" + json_string(message) + "}";
}
} // namespace

void aux_tick()
{
    using Clock = std::chrono::steady_clock;
    static Clock::time_point next;
    if (!runtime || !runtime->running())
    {
        Executor::background_slice = nullptr;
        return;
    }
    if (Clock::now() < next) return;
    runtime->run(2);
    next = Clock::now() + std::chrono::milliseconds(1);
}

std::optional<std::string> aux_request(const std::string &op, const std::string &arg)
{
    if (op == "aux-reset")
    {
        Executor::background_slice = nullptr;
        runtime.reset();
        return "true";
    }
    if (!runtime) runtime = std::make_unique<aux68k::Runtime>();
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
    Executor::background_slice = r.running() ? aux_tick : nullptr;
    return "{\"status\":" + std::to_string(r.status()) + ",\"output\":" + json_string(r.output()) +
           ",\"error\":" + json_string(r.error()) + "}";
}
} // namespace executor_host::session
