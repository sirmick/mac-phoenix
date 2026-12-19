/*
 * emulator_subprocess.cpp - Emulator subprocess management for webserver mode
 *
 * Parent execs `mac-phoenix --ipc` as a child subprocess, connects
 * via SHM + Unix socket. Video frames are read directly from IPC SHM
 * by the encoder thread (zero-copy — no relay thread needed).
 */

#include "emulator_subprocess.h"
#include "executor_systems.h"
#include "../ipc/ipc_protocol.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <deque>
#include <filesystem>
#include <string>
#include <thread>
#include <unistd.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/wait.h>
#endif

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QStringList>

namespace {
// Locate a repo-relative asset (dev tree first, then /usr/share install).
// Returns "" if the asset isn't present in either location.
std::string resolve_asset(const char* rel) {
    char exe_path[4096];
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (len <= 0) return "";
    exe_path[len] = '\0';
    char* last_slash = strrchr(exe_path, '/');
    if (!last_slash) return "";
    *last_slash = '\0';
    QFileInfo dev{QString::fromLocal8Bit(exe_path) + "/../" + rel};
    if (dev.exists()) return dev.filePath().toStdString();
    QFileInfo installed{QString("/usr/share/mac-phoenix/") + rel};
    if (installed.exists()) return installed.filePath().toStdString();
    return "";
}
}  // namespace

// The last lines the child wrote. Shared with the detached reader thread,
// which ends at EOF (when the child and anything it spawned are gone).
struct EmulatorSubprocess::LogTail {
    static constexpr size_t kMaxLines = 200;
    static constexpr size_t kMaxLineBytes = 1000;
    std::mutex mutex;
    std::deque<std::string> lines;
    std::string partial;

    void add(const char* p, size_t n) {
        std::lock_guard<std::mutex> lk(mutex);
        for (size_t i = 0; i < n; i++) {
            if (p[i] == '\n') {
                push();
            } else if (partial.size() < kMaxLineBytes) {
                partial += p[i];
            }
        }
    }
    void push() {
        if (!partial.empty() && partial.back() == '\r') partial.pop_back();
        lines.push_back(std::move(partial));
        partial.clear();
        if (lines.size() > kMaxLines) lines.pop_front();
    }
    std::vector<std::string> snapshot() {
        std::lock_guard<std::mutex> lk(mutex);
        std::vector<std::string> v(lines.begin(), lines.end());
        if (!partial.empty()) v.push_back(partial);
        return v;
    }
};

EmulatorSubprocess::EmulatorSubprocess(config::EmulatorConfig* config)
    : config_(config)
{
}

EmulatorSubprocess::~EmulatorSubprocess()
{
    stop();
}

std::vector<std::string> EmulatorSubprocess::build_child_args()
{
    // Get path to our own binary
    char exe_path[4096];
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (len <= 0) {
        fail_start("can't read /proc/self/exe");
        return {};
    }
    exe_path[len] = '\0';

    // The child is this binary again. A rebuild while we run replaces the
    // file: the kernel then reports our old path with " (deleted)", and a
    // new binary at the path may not speak this one's IPC layout.
    static const char kDeleted[] = " (deleted)";
    const size_t kDeletedLen = sizeof(kDeleted) - 1;
    if (static_cast<size_t>(len) > kDeletedLen &&
        strcmp(exe_path + len - kDeletedLen, kDeleted) == 0) {
        exe_path[len - kDeletedLen] = '\0';
        fail_start(std::string(exe_path) +
                   " was rebuilt or replaced since this server started; "
                   "restart the server to run the new build");
        return {};
    }

    std::vector<std::string> args;
    args.push_back(exe_path);
    args.push_back("--config");
    args.push_back("/dev/null");
    args.push_back("--ipc");
    args.push_back("--no-webserver");

    // Pass CPU backend (encodes architecture)
    args.push_back("--backend");
    args.push_back(config_->backend_string());

    // Storage root: the Executor backend keeps its System Folder there.
    if (!config_->watch.empty()) {
        args.push_back("--watch");
        args.push_back(config_->watch);
    }
    for (const std::string& spec : config_->executor_ppc_break) {
        args.push_back("--executor-ppc-break");
        args.push_back(spec);
    }
    if (!config_->executor_debug.empty()) {
        args.push_back("--executor-debug");
        args.push_back(config_->executor_debug);
    }
    if (config_->executor_logtraps) {
        args.push_back("--executor-logtraps");
        if (config_->executor_logtraps_nesting > 1) {
            args.push_back("--executor-logtraps-nesting");
            args.push_back(std::to_string(config_->executor_logtraps_nesting));
        }
        if (!config_->executor_logtraps_filter.empty()) {
            args.push_back("--executor-logtraps-filter");
            args.push_back(config_->executor_logtraps_filter);
        }
    }
    if (config_->executor_writable_images) {
        args.push_back("--executor-writable-images");
    }
    if (!config_->executor_ot) {
        args.push_back("--no-executor-ot");
    }
    if (config_->executor_ppc) {
        args.push_back("--executor-ppc");
    }
    if (config_->executor_scale > 1.0) {
        args.push_back("--executor-scale");
        args.push_back(std::to_string(config_->executor_scale));
    }
    args.push_back("--core");
    args.push_back(config_->cpu_core);
    if (config_->backend_string() == "executor") {
        // System, start application and a fresh working copy, resolved
        // here so the child just gets paths (src/core/executor_systems.h).
        std::string data_dir, app;
        executor_systems::resolve(*config_, data_dir, app);
        if (!app.empty()) {
            args.push_back("--executor-app");
            args.push_back(app);
        }
        if (!data_dir.empty()) {
            args.push_back("--executor-data");
            args.push_back(data_dir);
        }
    }
    if (!config_->storage_dir.empty()) {
        args.push_back("--storage-dir");
        args.push_back(config_->storage_dir);
    }

    if (!config_->rom_path.empty()) {
        args.push_back("--rom");
        args.push_back(config_->rom_path);
    }

    // Executor: the System's image is mounted too (its applications),
    // locked: the System Folder runs from a copy, and the image is the
    // shared original even with --executor-writable-images. Named with
    // --disk as well as --executor-writable-images, it is a copy the
    // caller made to be written (the tests' per-run copies: Frontier and
    // MPW Shell save on its volume when they quit), so it is mounted as
    // the other disks are.
    std::string system_img;
    if (config_->backend_string() == "executor")
        system_img = executor_systems::system_image(*config_);
    bool system_img_writable = false;
    for (const auto& d : config_->disk_paths) {
        std::error_code ec;
        if (!system_img.empty() && (d == system_img || std::filesystem::equivalent(d, system_img, ec))) {
            if (!config_->executor_writable_images)
                continue;
            system_img_writable = true;
        }
        args.push_back("--disk");
        args.push_back(d);
    }
    if (!system_img.empty() && !system_img_writable) {
        args.push_back("--executor-locked-disk");
        args.push_back(system_img);
    }
    for (const auto& c : config_->cdrom_paths) {
        args.push_back("--cdrom");
        args.push_back(c);
    }
    for (const auto& e : config_->extfs_paths) {
        args.push_back("--extfs");
        args.push_back(e);
    }

    args.push_back("--ram");
    args.push_back(std::to_string(config_->ram_mb));
    if (config_->zappram) args.push_back("--zap-pram");
    if (config_->model_id) {
        args.push_back("--model-id");
        args.push_back(std::to_string(config_->model_id));
    }

    // Forward Boot From selection (disk reorder already lives in disk_paths;
    // bootdriver carries the -62 CD override). Only forward if non-default.
    if (config_->bootdriver != 0) {
        args.push_back("--bootdriver");
        args.push_back(std::to_string(config_->bootdriver));
    }

    args.push_back("--screen");
    args.push_back(config_->screen_string());

    if (config_->screen_depth != 32 || config_->screen_depth_set) {
        args.push_back("--depth");
        args.push_back(std::to_string(config_->screen_depth));
    }

    if (config_->max_screen_width && config_->max_screen_height) {
        args.push_back("--max-resolution");
        args.push_back(std::to_string(config_->max_screen_width) + "x" +
                       std::to_string(config_->max_screen_height));
    }

    args.push_back("--log-level");
    args.push_back(std::to_string(config_->log_level));

    if (config_->dismiss_shutdown_dialog) {
        args.push_back("--dismiss-shutdown-dialog");
    }

    // The Mac always has its sound hardware (the parent pulls it whether or
    // not sound goes to the browser): games refuse to start without it.
    args.push_back("--audio");

    if (config_->trace_atraps) {
        args.push_back("--trace-atraps");
    }
    if (!config_->text_feed) {
        args.push_back("--no-text-feed");
    }
    if (config_->deterministic) {
        args.push_back("--deterministic");
    }
    if (config_->debug_mame_ppc) {
        args.push_back("--debug-mame-ppc");
    }
    if (config_->quadra_pmmu) {
        args.push_back("--quadra-pmmu");
    } else if (config_->cpu_mmu) {
        args.push_back("--cpu-mmu");
    }
    if (config_->m68k_host) {
        args.push_back("--m68k-host");
        args.push_back(std::to_string(config_->m68k_host));
    }
    if (!config_->snapshot_at.empty()) {
        args.push_back("--snapshot-at");
        args.push_back(config_->snapshot_at);
    }

    if (config_->bridge_enabled) {
        args.push_back("--bridge");
    }

    if (config_->browser_enabled) {
        args.push_back("--browser");
        // Auto-mount the MacBrowser floppy so the guest has the .app
        // available without the user editing disk_paths by hand. Skip
        // if it's already in the list (or if we couldn't find the asset).
        std::string dsk = resolve_asset("MacBrowser/MacBrowser.dsk");
        if (dsk.empty()) {
            // Installed layout drops the floppy directly under /usr/share.
            dsk = resolve_asset("MacBrowser.dsk");
        }
        if (!dsk.empty()) {
            bool already = false;
            for (const auto& d : config_->disk_paths) {
                if (d == dsk || (d.size() >= 16 &&
                    d.substr(d.size() - 16) == "/MacBrowser.dsk")) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                args.push_back("--disk");
                args.push_back(dsk);
                fprintf(stderr, "[EmulatorSubprocess] auto-mounted %s\n",
                        dsk.c_str());
            }
        } else {
            fprintf(stderr, "[EmulatorSubprocess] MacBrowser.dsk not found "
                    "— browser pipeline will run but the guest app won't "
                    "be available\n");
        }
    }

    // Network
    if (config_->network != config::NetworkMode::None) {
        args.push_back("--network");
        std::string net_arg = config_->network_string();
        if (!config_->network_if.empty()) {
            net_arg += ":" + config_->network_if;
        }
        args.push_back(net_arg);
    }

    // Serial — child loads from /dev/null so JSON is unavailable; relay
    // these explicitly via CLI. Only emit when set (empty = port disabled,
    // matching today's "omit from JSON" pattern).
    if (!config_->serial_a.empty()) {
        args.push_back("--serial-a");
        args.push_back(config_->serial_a);
    }
    if (!config_->serial_b.empty()) {
        args.push_back("--serial-b");
        args.push_back(config_->serial_b);
    }

    // CPU feature flags
    args.push_back(config_->jit ? "--jit" : "--no-jit");
    args.push_back(config_->idlewait ? "--idlewait" : "--no-idlewait");

    return args;
}

bool EmulatorSubprocess::fail_start(std::string why)
{
    fprintf(stderr, "[EmulatorSubprocess] Start failed: %s\n", why.c_str());
    start_error_ = std::move(why);
    return false;
}

bool EmulatorSubprocess::start()
{
    std::lock_guard<std::mutex> lifecycle(lifecycle_mutex_);
    reap_if_dead();     // one that exited on its own (a guest shutdown) is gone
    if (child_process_ && child_pid_ > 0 && child_process_->state() != QProcess::NotRunning) {
        return fail_start("already running (pid " + std::to_string(child_pid_) + ")");
    }
    start_error_.clear();

    // Clear stale SHM/eventfd from any previous session so the encoder
    // thread sees nullptr and resets its reconnect state (ipc_was_connected,
    // ipc_last_frame_count) before we publish the new child's SHM.
    clear_ipc_shm();

    auto args = build_child_args();
    if (args.empty()) {
        return false;
    }

    fprintf(stderr, "[EmulatorSubprocess] Launching:");
    for (const auto& a : args) fprintf(stderr, " %s", a.c_str());
    fprintf(stderr, "\n");

    // Build QProcess. ForwardedChannels makes the child's stdout/stderr
    // appear in the parent's terminal — same behavior as the original
    // fork+execv which inherited file descriptors.
    child_process_ = std::make_unique<QProcess>();
    child_process_->setProcessChannelMode(QProcess::ForwardedChannels);
    {
        std::lock_guard<std::mutex> lk(exit_mutex_);
        have_exit_ = false;
        log_tail_.reset();
    }
#ifndef _WIN32
    // Forwarded, but through a pipe we read: the child's fds 1 and 2 are
    // the pipe's write end (set after fork, before exec).
    int log_pipe[2] = {-1, -1};
    if (pipe2(log_pipe, O_CLOEXEC) == 0) {
        const int wfd = log_pipe[1];
        child_process_->setChildProcessModifier([wfd] {
            dup2(wfd, STDOUT_FILENO);
            dup2(wfd, STDERR_FILENO);
        });
        auto tail = std::make_shared<LogTail>();
        {
            std::lock_guard<std::mutex> lk(exit_mutex_);
            log_tail_ = tail;
        }
        const int rfd = log_pipe[0];
        std::thread([tail, rfd] {
            char buf[4096];
            for (;;) {
                ssize_t n = read(rfd, buf, sizeof buf);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                ssize_t off = 0;
                while (off < n) {
                    ssize_t w = write(STDERR_FILENO, buf + off, n - off);
                    if (w < 0 && errno == EINTR) continue;
                    if (w <= 0) break;
                    off += w;
                }
                tail->add(buf, n);
            }
            close(rfd);
        }).detach();
    }
#endif

    const QString program = QString::fromStdString(args.front());
    QStringList qargs;
    for (size_t i = 1; i < args.size(); i++) {
        qargs << QString::fromStdString(args[i]);
    }

    child_process_->start(program, qargs);
#ifndef _WIN32
    // Only the child keeps the write end, so the reader sees EOF when it dies.
    if (log_pipe[1] >= 0) close(log_pipe[1]);
#endif
    if (!child_process_->waitForStarted(5000)) {
        std::string why = child_process_->errorString().toStdString();
        child_process_.reset();
        return fail_start("child failed to start: " + why);
    }

    child_pid_ = static_cast<pid_t>(child_process_->processId());
    fprintf(stderr, "[EmulatorSubprocess] Child started (pid %d)\n", child_pid_);

    // Poll for SHM to appear (child creates it during init).
    bool connected = false;
    for (int attempt = 0; attempt < 400; attempt++) {  // 10 seconds
        std::this_thread::sleep_for(std::chrono::milliseconds(25));

        if (child_process_->state() == QProcess::NotRunning) {
            const int code = child_process_->exitCode();
            record_exit(child_process_->exitStatus() == QProcess::CrashExit, code);
            child_process_.reset();
            child_pid_ = -1;
            return fail_start("child exited before connecting (code " +
                              std::to_string(code) + "); see the server log");
        }

        if (ipc_client_.connect(child_pid_)) {
            connected = true;
            break;
        }
    }

    if (!connected) {
        child_process_->kill();
        child_process_->waitForFinished(2000);
        child_process_.reset();
        child_pid_ = -1;
        return fail_start("no IPC connection from the child after 10 s");
    }

    fprintf(stderr, "[EmulatorSubprocess] Connected to child IPC\n");

    // No monitor thread: QProcess isn't thread-safe, and the IPC heartbeat
    // watchdog (command_bridge.cpp) plus the lazy reap_if_dead() in
    // is_running()/stop() catch async death within one heartbeat tick. The
    // encoder also has a fallback path for stale ipc_shm pointers.

    // Publish IPC SHM to encoder thread (zero-copy video)
    publish_ipc_shm();

    return true;
}

bool EmulatorSubprocess::stop()
{
    std::lock_guard<std::mutex> lifecycle(lifecycle_mutex_);
    std::lock_guard<std::mutex> lk(reap_mutex_);
    if (!child_process_ || child_process_->state() == QProcess::NotRunning) {
        child_process_.reset();
        child_pid_ = -1;
        return true;
    }

    fprintf(stderr, "[EmulatorSubprocess] Stopping child (pid %d)\n", child_pid_);

    // Clear the atomic first so readers that see it go straight to the
    // nullptr fallback path without racing for the lock. Existing readers
    // holding the shared lock will finish their in-flight dereference;
    // disconnect() below takes the exclusive lock, waits for them to
    // drain, then munmaps. After this, no thread can observe an unmapped
    // page.
    clear_ipc_shm();
    ipc_client_.disconnect();

    // QProcess::terminate() sends SIGTERM on Unix, posts WM_CLOSE on Windows.
    child_process_->terminate();
    if (child_process_->waitForFinished(1000)) {
        child_process_.reset();
        child_pid_ = -1;
        fprintf(stderr, "[EmulatorSubprocess] Child stopped gracefully\n");
        return true;
    }

    // Force kill — QProcess::kill() sends SIGKILL on Unix, TerminateProcess
    // on Windows.
    child_process_->kill();
    child_process_->waitForFinished(2000);
    child_process_.reset();
    child_pid_ = -1;

    fprintf(stderr, "[EmulatorSubprocess] Child killed\n");
    return true;
}

bool EmulatorSubprocess::reset()
{
    stop();
    return start();
}

void EmulatorSubprocess::reap_if_dead()
{
    std::lock_guard<std::mutex> lk(reap_mutex_);
    if (!child_process_ || child_pid_ <= 0) return;

    // The parent has no Qt event loop, so QProcess never hears about a
    // child that dies on its own: state() stays Running. Ask the kernel
    // without reaping (WNOWAIT), then let waitForFinished() collect it so
    // QProcess records the exit status. ECHILD: already reaped (Qt's own
    // child handling does that), so it's gone just the same.
    bool gone = false;
#ifndef _WIN32
    if (child_process_->state() != QProcess::NotRunning) {
        siginfo_t si;
        memset(&si, 0, sizeof(si));
        if (waitid(P_PID, child_pid_, &si, WEXITED | WNOHANG | WNOWAIT) == 0) {
            if (si.si_pid == 0)
                return;                         // still running
        } else if (errno != ECHILD) {
            return;
        }
        child_process_->waitForFinished(1000);
        gone = true;
    }
#endif

    if (gone || child_process_->state() == QProcess::NotRunning) {
        const QProcess::ExitStatus es = child_process_->exitStatus();
        const int code = child_process_->exitCode();
        if (es == QProcess::CrashExit) {
            fprintf(stderr, "[EmulatorSubprocess] Child crashed (signal/code %d)\n", code);
            record_exit(true, code);
        } else {
            if (code != 0)
                fprintf(stderr, "[EmulatorSubprocess] Child exited with code %d\n", code);
            record_exit(false, code);   // 0 too: the guest shut down (exit_with_guest)
        }
        clear_ipc_shm();
        // No ipc_client_.disconnect() here: callers of is_running() may
        // hold g_ipc_shm_mutex shared, and disconnect() takes it
        // exclusively. start()/stop() disconnect.
        child_pid_ = -1;
    }
}

void EmulatorSubprocess::record_exit(bool crashed, int code)
{
    static std::atomic<uint64_t> next_id{1};
    std::lock_guard<std::mutex> lk(exit_mutex_);
    exit_.id = next_id++;
    exit_.crashed = crashed;
    exit_.code = code;
    exit_.log.clear();
    have_exit_ = true;
}

bool EmulatorSubprocess::last_exit(ChildExit& out) const
{
    std::lock_guard<std::mutex> lk(exit_mutex_);
    if (!have_exit_) return false;
    out = exit_;
    // Read the tail now rather than at exit: the reader may still have
    // been draining the pipe when the child was reaped.
    if (log_tail_) out.log = log_tail_->snapshot();
    return true;
}

bool EmulatorSubprocess::is_running() const
{
    // Lazy death check — see header for why we don't have a monitor thread.
    const_cast<EmulatorSubprocess*>(this)->reap_if_dead();
    if (child_pid_ <= 0) return false;
    if (!ipc_client_.is_connected()) return false;
    const IPCBuffer* buf = ipc_client_.shm();
    return buf && buf->state == IPC_STATE_RUNNING;
}

void EmulatorSubprocess::set_ipc_shm_atoms(std::atomic<IPCBuffer*>* shm, std::atomic<int>* notify_fd)
{
    ipc_shm_atom_ = shm;
    ipc_notify_fd_atom_ = notify_fd;
}

void EmulatorSubprocess::publish_ipc_shm()
{
    if (ipc_shm_atom_) {
        ipc_shm_atom_->store(ipc_client_.shm(), std::memory_order_release);
    }
    if (ipc_notify_fd_atom_) {
        // Phase 3b: the field name is preserved for binary compat with
        // existing call sites (g_ipc_notify_fd) but now carries the
        // notify-socket fd from QLocalSocket::socketDescriptor().
        ipc_notify_fd_atom_->store(ipc_client_.frame_notify_fd(),
                                 std::memory_order_release);
    }
    fprintf(stderr, "[EmulatorSubprocess] Published IPC SHM to encoder (shm=%p, notify_fd=%d)\n",
            (void*)ipc_client_.shm(), ipc_client_.frame_notify_fd());
}

void EmulatorSubprocess::clear_ipc_shm()
{
    if (ipc_shm_atom_) {
        ipc_shm_atom_->store(nullptr, std::memory_order_release);
    }
    if (ipc_notify_fd_atom_) {
        ipc_notify_fd_atom_->store(-1, std::memory_order_release);
    }
}
