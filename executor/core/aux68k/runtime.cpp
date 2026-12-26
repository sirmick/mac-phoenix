#include "runtime.h"
#include "machine.h"
#include <sstream>
#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <list>
#include <set>
#include <string_view>
#include <utility>

namespace aux68k
{
namespace
{
using namespace cpu::m68k;

// A/UX errno values. A negative internal result becomes positive D0 + carry.
constexpr int noEntry = -2, badFd = -9, badAddress = -14, invalid = -22, notImplemented = -102;
constexpr size_t streamCapacity = 1 << 20;
constexpr unsigned pipeCapacity = 8192; // Q800 fifoinfo and A/UX PIPE_BUF
constexpr uint32_t killBit = 1u << (9 - 1); // SIGKILL cannot be blocked

enum Kind
{
    inputFile,
    outputFile,
    regular,
    directory,
    userInterface,
    console,
    nullDevice,
    ptyMaster,
    ptySlave,
    pipeRead,
    pipeWrite
};

// In-memory A/UX ptyC0..9 and ttyC0..9. Each open description owns
// its read queue. The session and opposite endpoint hold weak references.
struct Pty
{
    std::weak_ptr<std::string> master, slave;
    int foreground = 0;
    bool connected = false, eof = false;
    // A/UX termio is a big-endian 18-byte record. Seed the console with
    // the settings read on the Q800, including canonical mode and echo.
    std::string line;
    std::array<uint8_t, 18> termio{5, 0x26, 0, 5, 0, 0xbd, 0, 0x3b, 0, 3, 28, 127, 21, 4};
    std::array<uint8_t, 6> local{255, 255, 255, 255, 255, 255};
    std::array<uint8_t, 8> winsize{0, 24, 0, 80};

    int send(bool input, Machine &m, uint32_t addr, uint32_t size, bool &interrupt)
    {
        auto to = (input ? slave : master).lock();
        if (!to) return -5;
        auto echo = master.lock();
        auto flags = termio[7];
        bool canon = flags & 2;
        bool crlf = (termio[3] & 5) == 5; // OPOST | ONLCR
        for (uint32_t i = 0; i < size; ++i)
        {
            auto ch = m.mem.read8(addr + i);
            if (input && (flags & 1) && ch == termio[9]) // ISIG, VINTR
            {
                interrupt = true;
                if (!(flags & 0x80)) // NOFLSH
                {
                    line.clear();
                    eof = false;
                    to->clear();
                    if (echo) echo->clear();
                }
                continue;
            }
            if (to->size() + (input ? line.size() : 0) + 3 > streamCapacity ||
                (input && echo && echo->size() + 3 > streamCapacity)) return i ? int(i) : -27;
            if (!input)
            {
                if (ch == '\n' && crlf) *to += '\r';
                *to += ch;
                continue;
            }
            if (ch == '\r' && (termio[0] & 1)) ch = '\n';
            if (canon && (ch == termio[11] || ch == 8))
            {
                if (!line.empty())
                {
                    line.pop_back();
                    if (echo && (flags & 8)) *echo += "\b \b";
                }
                continue;
            }
            if (canon && ch == termio[12])
            {
                line.clear();
                if (echo && (flags & 0x28) == 0x28) *echo += crlf ? "\r\n" : "\n";
                continue;
            }
            if (canon && ch == termio[13])
            {
                if (line.empty()) eof = true;
                else { *to += line; line.clear(); }
                continue;
            }
            if (echo && (flags & 8))
            {
                if (ch == '\n' && crlf) *echo += '\r';
                *echo += ch;
            }
            if (!canon) *to += ch;
            else
            {
                line += ch;
                if (ch == '\n') { *to += line; line.clear(); }
            }
        }
        return int(size);
    }
};

int ptyNumber(std::string_view path)
{
    if (path.size() != 10 || (path.substr(0, 9) != "/dev/ptyC" && path.substr(0, 9) != "/dev/ttyC")
        || path[9] < '0' || path[9] > '9') return -1;
    return path[9] - '0';
}

struct File
{
    Kind kind;
    bool terminalStream = false;
    int flags = 0;
    size_t offset = 0;
    unsigned mode = 0, diskSize = 0, diskMtime = 0;
    unsigned ino = 0;
    std::shared_ptr<std::string> data;
    std::shared_ptr<RegularFile> file;
    std::shared_ptr<WritableVolume::Metadata> removedDir;
    std::weak_ptr<File> peer;
    std::shared_ptr<Pty> pty;

    bool hungUp() const
    {
        return pty && (kind == ptyMaster ? pty->connected && pty->slave.expired() : pty->master.expired());
    }

    File(Kind k, int f = 0) : kind(k), flags(f) {}
};

using Fd = std::shared_ptr<File>;

struct Process
{
    int pid, parent, group = 1;
    std::unique_ptr<Machine> machine;
    std::array<Fd, 64> files{};
    std::bitset<64> cloexec;
    std::string cwd = "/"; // empty after the working directory is unlinked
    int exitStatus = -1;
    unsigned pipeWritten = 0; // prefix already queued by a parked write or writev
    uint32_t mask = 022, compat = 0, blocked = 0, pending = 0;

    struct Disposition
    {
        uint32_t handler, mask, flags;
    };

    std::array<Disposition, 32> signals{};

    Process(int id, int p) : pid(id), parent(p) {}

    int install(Fd file, unsigned first = 0)
    {
        for (unsigned i = first; i < files.size(); ++i)
            if (!files[i])
            {
                files[i] = file;
                cloexec.reset(i);
                return i;
            }
        return -24;
    }

    int interrupted(int error)
    {
        // A guest retry must not duplicate bytes already accepted.
        return pipeWritten ? int(std::exchange(pipeWritten, 0)) : error;
    }

    bool ignored(unsigned number) const
    {
        auto handler = signals[number].handler;
        return handler == 1 || (!handler && number == 18);
    }

    void setSignal(unsigned number, Disposition action)
    {
        signals[number] = action;
        if (ignored(number)) pending &= ~(1u << (number - 1));
    }

    void post(unsigned number)
    {
        if (!ignored(number)) pending |= 1u << (number - 1);
    }
};

bool validPath(std::string_view name)
{
    if (name.empty() || name.size() > 1024 || name.find('\0') != std::string_view::npos) return false;
    while (!name.empty())
    {
        auto slash = name.find('/');
        if (std::min(slash, name.size()) > 255) return false;
        if (slash == std::string_view::npos) break;
        name.remove_prefix(slash + 1);
    }
    return true;
}

std::string normalize(const std::string &cwd, const std::string &path)
{
    if (path.empty()) return {};
    std::string out = path.front() == '/' || cwd == "/" ? "" : cwd;
    size_t start = 0;
    while (start < path.size())
    {
        size_t end = path.find('/', start);
        auto component = path.substr(start, end - start);
        if (component == "..")
        {
            if (!out.empty()) out.resize(out.rfind('/'));
        }
        else if (!component.empty() && component != ".")
            out += "/" + component;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out.empty() ? "/" : out;
}

bool stringAt(Machine &m, uint32_t address, std::string &out)
{
    for (unsigned i = 0; i < 4096 && m.valid(address, 1); ++i)
    {
        auto ch = m.mem.read8(address++);
        if (!ch) return true;
        out.push_back(ch);
    }
    return false;
}

// Resolve each directory before consuming "..". Entry operations leave
// a bare final component alone so dangling links can be read or removed.
int volumePath(WritableVolume &volume, std::string pending, const std::string &cwd,
               std::string &path, bool follow, int loopError = -90, bool renaming = false)
{
    if (pending.empty()) return noEntry;
    if (!validPath(pending)) return -83;
    path = pending.front() == '/' ? "/" : cwd;
    if (path.empty()) return noEntry;
    unsigned hops = 0;
    size_t start = 0;
    while (start < pending.size())
    {
        auto slash = pending.find('/', start);
        auto part = pending.substr(start, slash - start);
        start = slash == pending.npos ? pending.size() : slash + 1;
        // Never rename the target of a final symlink with a trailing
        // slash, or the directory represented by a final . or ..
        bool last = renaming && pending.find_first_not_of('/', start) == pending.npos;
        if (last && (part == "." || part == "..")) return invalid;
        if (part.empty() || part == ".") continue;
        if (part == "..")
        {
            path.resize(std::max<size_t>(1, path.rfind('/')));
            continue;
        }
        auto next = path == "/" ? "/" + part : path + "/" + part;
        if (next == "/.aux-open") return -90;
        if (next.size() > 1024) return -83;
        if (follow || slash != pending.npos)
        {
            auto node = volume.lookup(next);
            if (node.kind == Ufs::missing && slash != pending.npos) return noEntry;
            if (node.kind == Ufs::error) return -5;
            if (node.kind == Ufs::link)
            {
                if (last) return -20;
                if (++hops > 16) return loopError;
                if (node.size > 1024) return -83;
                std::string target(node.size, 0);
                if (!volume.readlink(next, target)) return -5;
                if (target.empty()) return noEntry;
                if (target.front() == '/') path = "/";
                pending = slash == pending.npos ? target : target + pending.substr(slash);
                if (!validPath(pending)) return -83;
                start = 0;
                continue;
            }
            if (slash != pending.npos && node.kind != Ufs::directory) return -20;
        }
        path = std::move(next);
    }
    return 0;
}

bool stringsAt(Machine &m, uint32_t address, Args &out)
{
    if (!address) return true;
    for (unsigned i = 0; i < 256 && m.valid(address, 4); ++i)
    {
        uint32_t p = m.mem.read32(address);
        if (!p) return true;
        out.emplace_back();
        if (!stringAt(m, p, out.back())) return false;
        address += 4;
    }
    return false;
}
} // namespace

// All symlink expansion stays within the session, including absolute links.
std::string FileTree::resolve(std::string path, bool follow) const
{
    if (!base && !volume) return path;
    if (!validPath(path) || path.front() != '/') return {};
    if (volume)
    {
        std::string result;
        if (volumePath(*volume, std::move(path), "/", result, follow)) return {};
        return result;
    }
    path = normalize("/", path);
    for (unsigned hops = 0; hops <= 16; ++hops)
    {
        size_t end = 0;
        for (;;)
        {
            end = path.find('/', end + 1);
            if (end == std::string::npos && !follow) return path;
            auto part = path.substr(0, end);
            auto node = lower(part);
            if (node.kind == Ufs::link)
            {
                if (node.size > 1024) return {};
                std::string target(node.size, 0);
                if (!base->read(node, 0, target.data(), target.size()) || !validPath(target)) return {};
                path = normalize(part.substr(0, part.rfind('/')), target) +
                       (end == std::string::npos ? "" : path.substr(end));
                path = normalize("/", path);
                if (!validPath(path)) return {};
                break;
            }
            if (end == std::string::npos) return path;
        }
    }
    return {};
}

Ufs::Node FileTree::lower(const std::string &path) const
{
    if (volume) return volume->lookup(path);
    if (!base || removed.count(path) || fs.count(path)) return {};
    if (!removed.empty())
        for (auto i = path.find('/', 1); i != path.npos; i = path.find('/', i + 1))
            if (removed.count(path.substr(0, i))) return {};
    return base->lookup(path);
}

bool FileTree::isDir(const std::string &path) const
{
    if (directories.count(path)) return true;
    auto it = fs.lower_bound(path + "/");
    if (it != fs.end() && it->first.compare(0, path.size() + 1, path + "/") == 0) return true;
    return lower(path).kind == Ufs::directory;
}

bool FileTree::hasFile(const std::string &path) const
{
    auto name = resolve(path);
    return fs.count(name) || lower(name).kind == Ufs::regular;
}

std::shared_ptr<RegularFile> FileTree::file(const std::string &path) const
{
    auto name = resolve(path);
    if (auto it = fs.find(name); it != fs.end()) return it->second;
    auto node = lower(name);
    if (node.kind != Ufs::regular || node.size > RegularFile::limit) return {};
    auto key = volume ? std::to_string(node.number) : name;
    if (auto it = readers.find(key); it != readers.end())
        if (auto current = it->second.lock()) return current;
    auto file = std::make_shared<RegularFile>(used, base.get(), node);
    if (readers.size() >= 128) std::erase_if(readers, [](auto &i) { return i.second.expired(); });
    file->volume = volume.get();
    readers[key] = file;
    return file;
}

std::set<std::string> FileTree::children(const std::string &name) const
{
    std::string prefix = name == "/" ? "/" : name + "/";
    std::set<std::string> children;
    if (volume)
    {
        volume->list(name, children);
        return children;
    }
    auto node = lower(name);
    if (node.kind == Ufs::directory)
        if (auto entries = base->entries(node))
            for (auto &[leaf, number] : *entries)
                if (leaf != "." && leaf != ".." && !removed.count(prefix + leaf)) children.insert(leaf);
    for (const auto &dir : directories)
        if (dir != name && dir.compare(0, prefix.size(), prefix) == 0)
            children.insert(dir.substr(prefix.size(), dir.find('/', prefix.size()) - prefix.size()));
    for (auto &[key, contents] : fs)
    {
        if (key.compare(0, prefix.size(), prefix)) continue;
        auto leaf = key.substr(prefix.size());
        children.insert(leaf.substr(0, leaf.find('/')));
    }
    return children;
}

struct Runtime::State : FileTree
{
    Runtime::NewPtr allocatePtr;
    Runtime::Sample sample;
    Runtime::InitManager initManager;
    Runtime::Toolbox toolbox;
    std::string hostName = "executor", domainName = "none";
    std::string coffName;
    const bool trace = std::getenv("EXECUTOR_AUX_TRACE") != nullptr;
    // The front process owns this invocation. Children are reaped by wait,
    // and the entire job is discarded on exit of the front process.
    std::list<Process> tasks;
    int nextPid = 1, lastPid = 0;
    std::string in, out, error;
    bool eof = false, blocked = false;
    // Keep the session on the Mac through the ExitToShell handler.
    // Only exec or exit releases the old Machine's ROMlib allocations.
    int macPid = 0;
    std::array<std::weak_ptr<Pty>, 10> ptys;
    std::weak_ptr<Pty> consolePty;
    Pty consoleDefaults;
    uint32_t uiReadMask = 0;

    void hangup(Pty &tty, bool leaderExit)
    {
        if (!tty.foreground) return;
        for (auto &task : tasks)
            if (task.machine && task.group == tty.foreground)
            {
                task.post(1); // SIGHUP
                if (leaderExit) task.group = 0;
            }
        if (leaderExit) tty.foreground = 0;
    }

    void closeFile(Fd &fd)
    {
        // dup and fork share the open description. Only its last close
        // hangs up the PTY, including dup2, close-on-exec and exit.
        if (fd && fd->kind == ptyMaster && fd.use_count() == 1)
            hangup(*fd->pty, false);
        fd.reset();
    }

    void terminate(Process &p, int status)
    {
        for (auto &fd : p.files) closeFile(fd);
        for (auto &slot : ptys)
            if (auto tty = slot.lock(); tty && tty->foreground == p.pid)
                hangup(*tty, true);
        p.exitStatus = status;
        p.machine.reset();
        if (macPid == p.pid)
        {
            macPid = 0;
            coffName.clear();
        }
        for (auto &other : tasks)
        {
            if (other.pid == p.parent && other.machine) other.post(18);
            // Executor PID 1 is the invoking program, not UNIX init.
            if (other.parent == p.pid) other.parent = 0;
        }
    }

    void deliver(Process &p)
    {
        auto &m = *p.machine;
        unsigned number = p.pending & killBit ? 9 : 1 + std::countr_zero(p.pending & ~p.blocked);
        auto bit = 1u << (number - 1);
        p.pending &= ~bit;
        auto sig = p.signals[number];
        if (trace) fprintf(stderr, "%d signal %u handler=%08x mask=%08x\n", p.pid, number, sig.handler, p.blocked);
        if (p.ignored(number)) return;
        if (m.trap >= 0) m.result(p.interrupted(-4)); // EINTR
        if (!sig.handler) return terminate(p, number);
        m.deliverSignal(number, sig.handler, p.blocked);
        p.blocked |= bit | (sig.mask & ~killBit);
    }

    int ready(Process &p, uint32_t mask, uint32_t &bits)
    {
        bits = 0;
        int count = 0;
        for (unsigned i = 0; i < 32; ++i)
        {
            if (!(mask & (1u << i))) continue;
            auto &fd = p.files[i];
            if (!fd) return badFd;
            if (fd->pty && fd->data->empty() && !fd->hungUp() &&
                !(fd->kind == ptySlave && fd->pty->eof)) continue;
            if (fd->kind == inputFile && in.empty() && !eof) continue;
            if (fd->kind == pipeRead && fd->data->empty() && !fd->peer.expired()) continue;
            if (fd->kind == userInterface || fd->kind == outputFile || fd->kind == pipeWrite) continue;
            bits |= 1u << i;
            ++count;
        }
        return count;
    }

    struct DirectoryRemoval
    {
        std::set<File *> open;
        std::shared_ptr<WritableVolume::Metadata> info;

        void detach(std::list<Process> &tasks, const std::string &path)
        {
            // A reused name must never redirect relative writes to a new tree.
            for (auto &task : tasks)
                if (task.cwd == path) task.cwd.clear();
            for (auto f : open)
            {
                f->removedDir = info;
                f->data->clear();
            }
        }
    };

    // Independent opens share metadata. Skip prior removals of a reused inode.
    bool snapshotDirectory(uint32_t ino, DirectoryRemoval &removal)
    {
        for (auto &task : tasks)
            for (auto &f : task.files)
                if (f && f->kind == directory && !f->removedDir && f->ino == ino)
                    removal.open.insert(f.get());
        if (removal.open.empty()) return true;
        auto &info = removal.info;
        info = std::make_shared<WritableVolume::Metadata>();
        if (!volume->metadata(ino, *info)) return false;
        info->links = 0;
        info->atime = info->mtime = info->ctime = std::time(nullptr);
        return true;
    }

    void directoryMoved(const std::string &from, const std::string &to, WritableVolume::DirectoryMove moved)
    {
        auto prefix = from + "/";
        for (auto &task : tasks)
        {
            if (task.cwd == from || task.cwd.starts_with(prefix))
                task.cwd.replace(0, from.size(), to);
            // Open directories snapshot the listing. Keep offsets and all
            // other records intact. The 12-byte "." record precedes "..".
            for (auto &f : task.files)
                if (f && f->kind == directory && !f->removedDir && f->ino == moved.ino)
                {
                    (*f->data)[14] = moved.parent >> 8;
                    (*f->data)[15] = moved.parent;
                }
        }
    }

    // A/UX getdirentries uses BSD variable-length records and 512-byte blocks.
    std::string directoryData(const std::string &name)
    {
        std::string result;
        size_t last = 0;
        auto be16 = [&](size_t off, unsigned value)
        {
            result[off] = value >> 8;
            result[off + 1] = value;
        };
        auto finish = [&]
        {
            result.resize((result.size() + 511) & ~size_t(511));
            be16(last + 4, result.size() - last);
        };
        auto entry = [&](const std::string &leaf)
        {
            unsigned bytes = (8 + leaf.size() + 1 + 3) & ~3u;
            if ((result.size() & 511) + bytes > 512) finish();
            last = result.size();
            result.resize(last + bytes);
            auto path = normalize(name, leaf);
            auto number = volume ? lower(path).number : ino(path);
            if (!number) return false;
            be16(last + 2, number);
            be16(last + 4, bytes);
            be16(last + 6, leaf.size());
            result.replace(last + 8, leaf.size(), leaf);
            return true;
        };
        if (!entry(".") || !entry("..")) return {};
        std::set<std::string> names;
        if (volume)
        {
            if (!volume->list(name, names)) return {};
        }
        else names = children(name);
        for (const auto &leaf : names)
            if (!entry(leaf)) return {};
        finish();
        return result;
    }

    uint16_t rootDevice() const { return base ? 0x1f00 : 1; }

    int statfs(Machine &m, uint32_t addr)
    {
        if (!base && !volume) return notImplemented;
        if (!m.valid(addr, 64)) return badAddress;
        Space s;
        if (volume)
            s = volume->space();
        else
        {
            if (!base->space(s)) return -5;
            // The overlay owns private 8 KiB blocks, including copies of
            // base data. Removing a base path cannot free its backing store.
            s.free -= std::min<uint64_t>(s.free, *used * (RegularFile::block / s.unit));
            // The initial /, /tmp and /dev entries cost no overlay inodes.
            s.freeFiles -= std::min<size_t>(s.freeFiles, fs.size() + directories.size() - 3);
        }
        // A/UX sys/vfs.h: seven longs, fsid, four spares and two names.
        // The ext2 driver presents the same single UNIX root to A/UX.
        uint32_t fields[16] = {0, s.unit, s.blocks, s.free, s.free - std::min(s.free, s.reserved),
                               s.files, s.freeFiles, rootDevice(), 3};
        for (auto word : fields)
        {
            m.mem.write32(addr, word);
            addr += 4;
        }
        return 0;
    }

    int stat(Machine &m, uint32_t addr, const Fd &fd, bool extended)
    {
        if (!fd) return badFd;
        // 2-byte alignment in sys/stat.h. xstat adds st_xerror and nine longs.
        const unsigned length = extended ? 98 : 58;
        if (!m.valid(addr, length)) return badAddress;
        WritableVolume::Metadata info;
        info.mode = fd->mode;
        info.mtime = fd->file ? fd->file->mtime : fd->diskMtime;
        if (fd->removedDir)
            info = *fd->removedDir;
        else if (volume && fd->mode)
        {
            if (!fd->ino || !volume->metadata(fd->ino, info)) return -5;
            // Hide the private link retaining an unlinked file until close.
            if (fd->file && !fd->file->held.empty()) info.links = 0;
        }
        auto &mem = m.mem;
        for (unsigned i = 0; i < length; i++)
            mem.write8(addr + i, 0);
        unsigned mode = fd->kind == directory                           ? 0040755
                        : fd->kind == regular                           ? 0100755
                        : fd->kind == pipeRead || fd->kind == pipeWrite ? 0010600
                                                                        : 0020600;
        mem.write16(addr, rootDevice());
        mem.write16(addr + 2, fd->ino);
        mem.write16(addr + 4, info.mode ? info.mode : mode);
        mem.write16(addr + 6, info.links);
        // sys/stat.h puts IDs in different spare fields depending on
        // _POSIX_SOURCE. The same selectors serve both layouts.
        mem.write16(addr + 8, info.uid);
        mem.write16(addr + 10, info.gid);
        mem.write32(addr + 34, info.ctime);
        mem.write32(addr + 50, info.uid);
        mem.write32(addr + 54, info.gid);
        unsigned size = fd->file ? fd->file->size : fd->data ? fd->data->size() : fd->diskSize;
        mem.write32(addr + 14, size);
        mem.write32(addr + 18, info.atime);
        mem.write32(addr + 22, fd->ino);
        // A/UX make treats st_mtime == 0 as a missing prerequisite.
        mem.write32(addr + 26, info.mtime);
        mem.write32(addr + 42, 4096);
        mem.write32(addr + 46, (size + 511) / 512);
        return 0;
    }

    bool parentExists(const std::string &path) const
    {
        auto pos = path.rfind('/');
        return pos == 0 || (pos != std::string::npos && isDir(path.substr(0, pos)));
    }

    int openFile(const std::string &name, int flags, Fd &fd, uint16_t mode = 0644)
    {
        if ((flags & 3) == 3) return invalid;
        // Commando's Console and Null Device are guest endpoints. Neither
        // creates a regular file in /dev or opens a host descriptor.
        if (name == "/dev/null" || name == "/dev/console")
        {
            fd = std::make_shared<File>(name == "/dev/null" ? nullDevice : console, flags);
            fd->ino = ino(name);
            return 0;
        }
        if (int n = ptyNumber(name); n >= 0)
        {
            bool master = name[5] == 'p';
            auto pair = ptys[n].lock();
            if (master)
            {
                if (pair) return -16;
                pair = std::make_shared<Pty>();
                ptys[n] = pair;
            }
            else if (!pair || pair->master.expired()) return -6;
            fd = std::make_shared<File>(master ? ptyMaster : ptySlave, flags);
            fd->pty = pair;
            auto &queue = master ? pair->master : pair->slave;
            fd->data = queue.lock();
            if (!fd->data) queue = fd->data = std::make_shared<std::string>();
            if (!master) pair->connected = true;
            fd->ino = ino(name);
            return 0;
        }
        auto node = lower(name);
        // Older developer images have no mount table. The guest df
        // reads it even with an explicit path. Prefer any real entry.
        if (volume && node.kind == Ufs::missing && name == "/etc/mtab" && flags == 0)
        {
            fd = std::make_shared<File>(regular, flags);
            fd->data = std::make_shared<std::string>("/dev/aux / 4.2 rw,dev=0001 1 1\n");
            return 0;
        }
        bool dir = volume ? node.kind == Ufs::directory : isDir(name);
        if (!dir && node.kind == Ufs::error) return -5;
        if (volume && (flags & 0x500) == 0x500 && node.kind != Ufs::missing) return -17;
        fd = std::make_shared<File>(dir ? directory : regular, flags);
        if (dir)
        {
            if (flags & 3) return -21;
            if (volume)
            {
                fd->mode = node.mode;
                fd->ino = node.number;
            }
            if (base && node.kind == Ufs::directory && !base->entries(node)) return -5;
            fd->data = std::make_shared<std::string>(directoryData(name));
            if (fd->data->empty()) return -5; // even an empty directory has . and ..
        }
        else
        {
            if (node.kind == Ufs::special) return -6;
            bool exists = fs.count(name) || node.kind == Ufs::regular;
            if (exists && (flags & 0x500) == 0x500) return -17;
            if (!exists && (!(flags & 0x100) || name.empty() || !parentExists(name))) return noEntry;
            if (node.size > RegularFile::limit) return -27;
            if (volume && !exists)
            {
                if (int e = volume->create(name, false, mode)) return e;
                exists = true;
            }
            fd->file = exists ? file(name) : std::make_shared<RegularFile>(used, base.get(), Ufs::Node{});
            if (!fd->file) return -5;
            fd->mode = fd->file->original.mode;
            if (volume) fd->ino = fd->file->original.number;
            if (!volume && (!exists || (flags & 3)))
            {
                if (fs.size() >= maxEntries() && !fs.count(name)) return -28;
                fs[name] = fd->file;
                dirty = true;
            }
            if ((flags & 0x200) && (flags & 3) && !fd->file->truncate()) return -5;
        }
        // Synthetic numbers are never valid targets for ext2 metadata.
        if (!volume) fd->ino = ino(name);
        return 0;
    }

    int open(Process &p, const std::string &name, int flags, uint32_t mode)
    {
        if (std::find(p.files.begin(), p.files.end(), nullptr) == p.files.end()) return -24;
        Fd fd;
        int err = openFile(name, flags, fd, mode & ~p.mask & 07777);
        if (err) return err;
        if (fd->kind == ptySlave && !fd->pty->foreground)
            fd->pty->foreground = p.group;
        return p.install(fd);
    }

    int write(Machine &m, const Fd &fd, uint32_t addr, uint32_t size)
    {
        if (fd->kind == userInterface) return badFd;
        if (!size) return 0;
        if (!m.valid(addr, size)) return badAddress;
        if (fd->kind == nullDevice) return size;
        auto pair = fd->kind == console ? consolePty.lock() : fd->pty;
        if (pair)
        {
            bool interrupt = false;
            int n = pair->send(fd->kind == ptyMaster, m, addr, size, interrupt);
            if (interrupt)
                for (auto &task : tasks)
                    if (task.machine && task.group == pair->foreground) task.post(2);
            return n;
        }
        if (fd->file)
        {
            auto pos = fd->flags & 8 ? fd->file->size : uint32_t(fd->offset);
            if (size > RegularFile::limit - pos) return -27;
            char buffer[Ufs::block];
            uint32_t done = 0;
            while (done < size)
            {
                auto n = std::min(size - done, Ufs::block - pos % Ufs::block);
                for (unsigned i = 0; i < n; ++i) buffer[i] = m.mem.read8(addr + done + i);
                int written = fd->file->write(pos, buffer, n);
                if (written < 0) return done ? int(done) : written;
                done += written;
                pos += written;
                fd->offset = pos;
                dirty = true;
            }
            return done;
        }
        auto &bytes = (fd->kind == outputFile || fd->kind == console) ? out : *fd->data;
        if (bytes.size() + uint64_t(size) > streamCapacity) return -27;
        for (unsigned i = 0; i < size; ++i) bytes.push_back(m.mem.read8(addr + i));
        return size;
    }

    // Leave the guest parked on its exception frame when a pipe, stdin or
    // wait cannot complete. A later scheduling round retries that call.
    bool syscall(Process &p)
    {
        auto &m = *p.machine;
        auto &mem = m.mem;
        // Selectors from the installed 3.1.1 sysent. In particular 162,
        // 163 and 166 are live here despite the older syscall.h labels.
        unsigned nr = m.core->reg(D0);
        uint32_t a = m.arg(0), b = m.arg(1), c = m.arg(2);
        if (trace)
            fprintf(stderr, "%d %08x trap%d #%u %08x %08x %08x\n", p.pid, mem.read32(m.core->reg(A7) + 2),
                    m.trap, nr, a, b, c);
        const Fd noFile;
        const Fd &fd = a < p.files.size() ? p.files[a] : noFile;
        auto done = [&](int value, int other = 0)
        {
            m.result(value, other);
            return true;
        };
        auto entryPath = [&](uint32_t address, std::string &path) {
            std::string raw;
            if (!stringAt(m, address, raw)) return badAddress;
            return volumePath(*volume, std::move(raw), p.cwd, path, false, -90, nr == 123);
        };
        std::string path;
        switch (nr)
        {
            case 15:
            case 16:
            case 145:
                if (!volume) return done(notImplemented);
                [[fallthrough]];
            case 5:
            case 8:
            case 10:
            case 11:
            case 12:
            case 30:
            case 33:
            case 59:
            case 108:
            case 109:
            case 111:
            case 117:
            case 125:
            case 163:
            case 166:
            {
                // A/UX copies the time buffer before looking up the pathname.
                bool times = nr == 30 || nr == 145;
                if (volume && times && b && !m.valid(b, nr == 145 ? 16 : 8)) return done(badAddress);
                std::string raw;
                if (!stringAt(m, a, raw)) return done(badAddress);
                if (raw.empty()) return done(noEntry);
                bool follow = nr != 10 && nr != 16 && nr != 108 && nr != 109 && nr != 111 && nr != 166;
                if (volume)
                {
                    // mkdir permits a trailing slash. rmdir must never remove
                    // the directory referenced by a final symlink.
                    if (nr == 108 || nr == 109)
                        while (raw.size() > 1 && raw.back() == '/') raw.pop_back();
                    if (nr == 109)
                    {
                        auto leaf = raw.substr(raw.rfind('/') + 1);
                        if (leaf == "." || leaf == "..") return done(invalid);
                    }
                    bool exclusive = nr == 5 && (b & 0x500) == 0x500;
                    if (int err = volumePath(*volume, std::move(raw), p.cwd, path, follow && !exclusive,
                                             times ? -82 : -90))
                        return done(err);
                }
                else
                {
                    path = normalize(p.cwd, raw);
                    if (!validPath(path)) return done(-83);
                    path = resolve(path, follow);
                    if (path.empty()) return done(-90);
                }
                if (trace) fprintf(stderr, "  path %s\n", path.c_str());
            }
        }
        switch (nr)
        {
            case 1: // exit
                terminate(p, (a & 255) << 8);
                return true;
            case 2:
            { // fork
                if (m.ui >= Machine::UI::attached && macPid != p.pid) return done(notImplemented);
                if (tasks.size() >= 16) return done(-11);
                auto copy = m.fork();
                if (!copy) return done(-12);
                auto &child = tasks.emplace_back(++nextPid, p.pid);
                child.machine = std::move(copy);
                child.cwd = p.cwd;
                child.group = p.group;
                if (trace) fprintf(stderr, "%d forked %d\n", p.pid, child.pid);
                child.signals = p.signals;
                child.mask = p.mask;
                child.compat = p.compat;
                child.blocked = p.blocked;
                child.files = p.files;
                child.cloexec = p.cloexec;
                child.machine->result(p.pid, 1);
                return done(child.pid);
            }
            case 110: // getdirentries
                if (!fd) return done(badFd);
                if (fd->kind != directory) return done(-20);
                if (volume)
                {
                    // A/UX rejects less than one directory block before access.
                    if (c < 512) return done(invalid);
                    // Q800 returns whole blocks from aligned positions.
                    if (fd->offset % 512 == 0) c -= c % 512;
                }
                else
                {
                    if (!m.valid(m.arg(3), 4)) return done(badAddress);
                    mem.write32(m.arg(3), fd->offset);
                }
                [[fallthrough]];
            case 3:
            { // read
                if (!fd || (fd->flags & 3) == 1) return done(badFd);
                if (fd->kind == userInterface || fd->kind == console) return done(badFd);
                if (!c || fd->kind == nullDevice) return done(0);
                // Count EOF and EFAULT, including reads after rmdir.
                if (fd->removedDir)
                    fd->removedDir->atime = std::time(nullptr);
                else if (volume && (fd->file || fd->kind == directory) &&
                         !volume->accessed(fd->ino, std::time(nullptr))) return done(-5);
                if (fd->file)
                {
                    if (fd->offset >= fd->file->size) return done(0);
                    auto length = std::min(c, fd->file->size - uint32_t(fd->offset));
                    if (!m.valid(b, length)) return done(badAddress);
                    char buffer[Ufs::block];
                    unsigned copied = 0;
                    while (copied < length)
                    {
                        auto n = std::min(length - copied, Ufs::block - uint32_t(fd->offset) % Ufs::block);
                        if (!fd->file->read(fd->offset, buffer, n)) return done(copied ? int(copied) : -5);
                        for (unsigned i = 0; i < n; ++i) m.mem.write8(b + copied + i, buffer[i]);
                        fd->offset += n;
                        copied += n;
                    }
                    return done(copied);
                }
                auto &bytes = fd->kind == inputFile ? in : *fd->data;
                if (fd->kind == ptyMaster && bytes.empty() && fd->hungUp()) return done(-5);
                bool stream = fd->kind == inputFile || fd->kind == pipeRead || fd->pty;
                if (fd->pty && bytes.empty() && !fd->hungUp())
                {
                    if (fd->kind == ptySlave && fd->pty->eof)
                    {
                        fd->pty->eof = false;
                        return done(0);
                    }
                    if (fd->flags & 4) return done(0);
                    return false;
                }
                if (bytes.empty() &&
                    ((fd->kind == inputFile && !eof) || (fd->kind == pipeRead && !fd->peer.expired())))
                    return false;
                size_t n = std::min<size_t>(c, bytes.size() - std::min(fd->offset, bytes.size()));
                if (fd->kind == ptySlave && (fd->pty->termio[7] & 2))
                {
                    auto newline = bytes.find('\n');
                    if (newline != std::string::npos) n = std::min(n, newline + 1);
                }
                if (!m.valid(b, n)) return done(badAddress);
                bool copyBase = volume && nr == 110;
                auto baseAddress = copyBase ? m.arg(3) : 0;
                for (size_t i = 0; i < n; ++i)
                    mem.write8(b + i, bytes[fd->offset + i]);
                if (stream)
                    bytes.erase(0, n);
                else
                    fd->offset += n;
                if (copyBase)
                {
                    // A bad base pointer fails after the entries have been consumed.
                    if (!m.valid(baseAddress, 4)) return done(badAddress);
                    mem.write32(baseAddress, fd->offset - n);
                }
                return done(n);
            }
            case 107: // writev
            case 4:
            { // write
                if (!fd || !(fd->flags & 3)) return done(badFd);
                if (nr == 107 && c > 16) return done(invalid);
                if (nr == 107 && !m.valid(b, 8 * c)) return done(badAddress);
                unsigned count = nr == 4 ? 1 : c;
                auto part = [&](unsigned i) {
                    return nr == 4 ? std::pair{b, c}
                        : std::pair{mem.read32(b + 8 * i), mem.read32(b + 8 * i + 4)};
                };
                if (fd->kind == pipeWrite)
                {
                    // Keep the original arguments on the exception frame.
                    // The process cannot change its buffers while parked.
                    unsigned length = 0;
                    for (unsigned i = 0; i < count; ++i)
                    {
                        auto [addr, size] = part(i);
                        if (!m.valid(addr, size)) return done(badAddress);
                        length += size;
                    }
                    if (!length) return done(0);
                    if (fd->peer.expired()) return done(p.interrupted(-32)); // EPIPE

                    auto &queue = *fd->data;
                    unsigned room = pipeCapacity - queue.size();
                    unsigned remaining = length - p.pipeWritten;
                    // Small writes (including the entire iovec) stay atomic.
                    if (!room || (remaining <= pipeCapacity && remaining > room)) return false;
                    unsigned skip = p.pipeWritten;
                    for (unsigned i = 0; i < count && room; ++i)
                    {
                        auto [addr, size] = part(i);
                        if (skip >= size) { skip -= size; continue; }
                        unsigned n = std::min(room, size - skip);
                        for (unsigned j = 0; j < n; ++j)
                            queue.push_back(mem.read8(addr + skip + j));
                        p.pipeWritten += n;
                        room -= n;
                        skip = 0;
                    }
                    if (p.pipeWritten < length) return true; // progress, still parked
                    return done(std::exchange(p.pipeWritten, 0));
                }
                int total = 0;
                for (unsigned i = 0; i < count; ++i)
                {
                    auto [addr, size] = part(i);
                    int written = write(m, fd, addr, size);
                    if (written < 0) return done(total ? total : written);
                    total += written;
                    if (unsigned(written) < size) break;
                }
                return done(total);
            }
            case 5:
                if (allocatePtr && path == "/dev/uinter0")
                    return done(p.install(std::make_shared<File>(userInterface, b)));
                return done(open(p, path, b, c));
            case 6:
                if (!fd) return done(badFd);
                closeFile(p.files[a]);
                return done(0);
            case 7:
            { // wait
                bool children = false;
                for (auto it = tasks.begin(); it != tasks.end(); ++it)
                {
                    if (it->parent != p.pid) continue;
                    children = true;
                    if (it->exitStatus < 0) continue;
                    if (trace) fprintf(stderr, "%d reaped %d status=%d\n", p.pid, it->pid, it->exitStatus);
                    done(it->pid, it->exitStatus);
                    tasks.erase(it);
                    return true;
                }
                return children ? false : done(-10);
            }
            case 8: return done(open(p, path, 0x301, b));
            case 112: // symlink: the first argument is literal data
            {
                if (!volume) return done(notImplemented);
                std::string target;
                if (!stringAt(m, a, target)) return done(badAddress);
                if (target.empty()) return done(noEntry);
                if (target.size() > 1024) return done(-83);
                if (int err = entryPath(b, path)) return done(err);
                // A bare name skips the intermediate walk. The cwd may
                // have been removed, and lwext4 would recreate it.
                if (!parentExists(path)) return done(noEntry);
                return done(volume->symlink(target, path));
            }
            case 113: // readlink
            {
                if (!volume) return done(notImplemented);
                if (int32_t(c) < 0) return done(invalid);
                if (int err = entryPath(a, path)) return done(err);
                auto node = lower(path);
                if (node.kind == Ufs::missing) return done(noEntry);
                if (node.kind == Ufs::error) return done(-5);
                if (node.kind != Ufs::link) return done(invalid);
                if (node.size > 1024) return done(-83);
                auto count = std::min(c, node.size);
                if (!m.valid(b, count)) return done(badAddress);
                if (!count) return done(0);
                std::string target(count, 0);
                if (!volume->readlink(path, target)) return done(-5);
                for (unsigned i = 0; i < count; ++i) mem.write8(b + i, target[i]);
                return done(count);
            }
            case 9: // link
            case 123: // rename
            {
                if (!volume) return done(notImplemented);
                std::string to;
                if (int err = entryPath(a, path)) return done(err);
                if (int err = entryPath(b, to)) return done(err);
                if (trace) fprintf(stderr, "  path %s\n", path.c_str());
                if (nr == 9) return done(parentExists(to) ? volume->link(path, to) : noEntry);
                auto dst = lower(to);
                if (dst.kind == Ufs::error) return done(-5);
                auto it = readers.find(std::to_string(dst.number));
                auto open = it == readers.end() ? nullptr : it->second.lock();
                WritableVolume::DirectoryMove moved;
                DirectoryRemoval removal;
                if (dst.kind == Ufs::directory && path != to && !snapshotDirectory(dst.number, removal))
                    return done(-5);
                int err = volume->rename(path, to, dst, open ? &open->held : nullptr, moved);
                if (!err && moved.ino)
                {
                    removal.detach(tasks, to);
                    directoryMoved(path, to, moved);
                }
                return done(err);
            }
            case 10:
                if (volume)
                {
                    auto node = lower(path);
                    if (node.kind == Ufs::error) return done(-5);
                    if (node.kind == Ufs::directory) return done(-21);
                    if (node.kind != Ufs::regular && node.kind != Ufs::link) return done(noEntry);
                    auto it = readers.find(std::to_string(node.number));
                    auto open = it == readers.end() ? nullptr : it->second.lock();
                    return done(volume->remove(path, false, open ? &open->held : nullptr));
                }
                if (isDir(path)) return done(-21);
                if (!fs.count(path) && lower(path).kind != Ufs::regular && lower(path).kind != Ufs::link)
                    return done(noEntry);
                if (base && !removed.count(path) && base->lookup(path).kind != Ufs::missing)
                {
                    if (removed.size() >= maxDeletions()) return done(-28);
                    removed.insert(path);
                }
                readers.erase(path);
                fs.erase(path);
                dirty = true;
                numbers.erase(path);
                return done(0);
            case 108:
                if (volume)
                {
                    auto node = lower(path);
                    if (node.kind == Ufs::error) return done(-5);
                    if (node.kind != Ufs::missing) return done(-17);
                    return done(volume->create(path, true, b & ~p.mask & 07777));
                }
                if (isDir(path) || fs.count(path) || lower(path).kind != Ufs::missing) return done(-17);
                if (!parentExists(path)) return done(noEntry);
                if (directories.size() >= maxEntries()) return done(-28);
                directories.insert(path);
                dirty = true;
                return done(0);
            case 109:
            {
                auto node = lower(path);
                if (volume && node.kind == Ufs::error) return done(-5);
                if (volume ? node.kind != Ufs::directory : !isDir(path)) return done(noEntry);
                if (path == "/" || path == "/dev" || path == "/tmp") return done(-16);
                if (volume)
                {
                    std::set<std::string> contents;
                    if (!volume->list(path, contents)) return done(-5);
                    if (!contents.empty()) return done(-86);
                    DirectoryRemoval removal;
                    if (!snapshotDirectory(node.number, removal)) return done(-5);
                    if (int err = volume->remove(path, true, nullptr)) return done(err);
                    removal.detach(tasks, path);
                    return done(0);
                }
                if (node.kind == Ufs::directory && !base->entries(node)) return done(-5);
                if (!children(path).empty()) return done(-86);
                if (base && !removed.count(path) && base->lookup(path).kind == Ufs::directory)
                {
                    if (removed.size() >= maxDeletions()) return done(-28);
                    removed.insert(path);
                }
                dirty = true;
                directories.erase(path);
                numbers.erase(path);
                return done(0);
            }
            case 11:
            case 59:
            { // exec / execve
                if (!hasFile(path)) return done(noEntry);
                Args args, env;
                if (!stringsAt(m, b, args) || (nr == 59 && !stringsAt(m, c, env))) return done(badAddress);
                if (args.empty()) args.push_back(path);
                auto image = std::make_unique<Machine>();
                std::string err = image->load(*this, path, args, env);
                if (!err.empty()) return done(-8);
                for (unsigned i = 0; i < p.files.size(); ++i)
                    if (p.cloexec[i]) closeFile(p.files[i]);
                for (auto &sig : p.signals)
                    if (sig.handler != 1) sig = {};
                if (trace) fprintf(stderr, "%d exec %s\n", p.pid, path.c_str());
                p.machine = std::move(image);
                if (macPid == p.pid)
                {
                    macPid = 0;
                    coffName.clear();
                }
                return true;
            }
            case 12:
                if (!isDir(path)) return done(hasFile(path) ? -20 : noEntry);
                p.cwd = path;
                return done(0);
            case 13: return done(std::time(nullptr));
            case 15:  // chmod follows the final link
            case 16:  // A/UX chown changes the link itself
            case 143: // fchmod
            case 144: // fchown
            {
                if (!volume) return done(notImplemented);
                uint32_t number;
                if (nr == 15 || nr == 16)
                {
                    auto node = lower(path);
                    if (node.kind == Ufs::error) return done(-5);
                    if (node.kind == Ufs::missing) return done(noEntry);
                    number = node.number;
                }
                else
                {
                    if (!fd) return done(badFd);
                    if (!fd->mode || !fd->ino) return done(invalid);
                    if (fd->removedDir)
                    {
                        auto &info = *fd->removedDir;
                        if (nr == 143)
                            info.mode = 0040000 | (b & 07777);
                        else
                        {
                            if (uint16_t(b) != UINT16_MAX) info.uid = uint16_t(b);
                            if (uint16_t(c) != UINT16_MAX) info.gid = uint16_t(c);
                        }
                        info.ctime = std::time(nullptr);
                        return done(0);
                    }
                    number = fd->ino;
                }
                // Q800 truncates both IDs to words, including the -1 sentinel.
                bool ok = nr == 15 || nr == 143
                    ? volume->setMetadata(number, b & 07777, UINT16_MAX, UINT16_MAX)
                    : volume->setMetadata(number, -1, uint16_t(b), uint16_t(c));
                return done(ok ? 0 : -5);
            }
            case 17: return done(m.resize(a) ? 0 : -12);
            case 111:
            case 125:
            case 163:
            case 166:
            {
                Fd object;
                if (ptyNumber(path) >= 0)
                {
                    object = std::make_shared<File>(console);
                    object->ino = ino(path);
                    return done(stat(m, b, object, nr >= 162));
                }
                auto node = lower(path);
                if (node.kind == Ufs::error) return done(-5);
                if (node.kind != Ufs::missing)
                {
                    object = std::make_shared<File>(regular);
                    object->mode = node.mode;
                    object->diskSize = node.size;
                    object->diskMtime = node.mtime;
                    object->ino = volume ? node.number : ino(path);
                    return done(stat(m, b, object, nr >= 162));
                }
                int err = openFile(path, 0, object);
                return done(err ? err : stat(m, b, object, nr >= 162));
            }
            case 118: // fstatfs
                return done(fd ? statfs(m, b) : badFd);
            case 124:
            case 162: return done(stat(m, b, fd, nr == 162));
            case 19:
            {
                if (!fd) return done(badFd);
                if (fd->kind != regular && fd->kind != directory) return done(-29);
                if (c > 2) return done(invalid);
                int64_t pos = int32_t(b);
                if (c == 1) pos += int64_t(fd->offset);
                if (c == 2) pos += fd->file ? fd->file->size : fd->data->size();
                if (pos < 0 || pos > 0x7fffffff) return done(invalid);
                fd->offset = pos;
                return done(pos);
            }
            case 20: return done(p.pid, p.parent);
            case 24:
            case 47: return done(0, 0);
            case 30:  // utime
            case 145: // utimes
            {
                if (volume)
                {
                    auto node = lower(path);
                    if (node.kind == Ufs::error) return done(-5);
                    if (node.kind == Ufs::missing) return done(noEntry);
                    // A/UX copies two timevals but ignores both microsecond fields.
                    uint32_t atime = b ? mem.read32(b) : std::time(nullptr);
                    uint32_t mtime = b ? mem.read32(b + (nr == 145 ? 8 : 4)) : atime;
                    return done(volume->touch(node.number, mtime, atime) ? 0 : -5);
                }
                if (b && !m.valid(b, 8)) return done(badAddress);
                auto target = file(path);
                if (!target) return done(isDir(path) ? notImplemented : noEntry);
                if (fs.size() >= maxEntries() && !fs.count(path)) return done(-28);
                uint32_t time = b ? mem.read32(b + 4) : std::time(nullptr);
                target->mtime = time;
                fs[path] = target;
                return done(0);
            }
            case 33: // access
            case 117: // statfs
            {
                auto node = lower(path);
                if (node.kind == Ufs::error) return done(-5);
                if (node.kind == Ufs::missing && !fs.count(path) && !isDir(path) &&
                    ptyNumber(path) < 0 && path != "/dev/null" && path != "/dev/console" &&
                    !(volume && path == "/etc/mtab")) return done(noEntry);
                return done(nr == 33 ? 0 : statfs(m, b));
            }
            case 37: // kill, confined to guest tasks in this invocation
            {
                if (b >= p.signals.size() || (a == 1 && b == 9)) return done(invalid);
                if (a == UINT32_MAX || (b && b != 1 && b != 2 && b != 9 && b != 15))
                    return done(notImplemented);
                // Zero selects the caller's group. Other negative values
                // select a group by ID. Signal zero probes without posting.
                bool group = int32_t(a) <= 0;
                uint32_t id = !a ? uint32_t(p.group) : group ? 0u - a : a;
                bool found = false;
                for (auto &target : tasks)
                {
                    if (!target.machine || !id || uint32_t(group ? target.group : target.pid) != id) continue;
                    found = true;
                    if (b) target.post(b);
                }
                return done(found ? 0 : -3); // ESRCH
            }
            case 39: return a == 0 ? done(p.group) : done(notImplemented);
            case 41:
            {
                if (a >= 128) return done(badFd);
                if (a & 64)
                {
                    if (!p.files[a & 63] || b >= 64) return done(badFd);
                    if (b != (a & 63))
                    {
                        closeFile(p.files[b]);
                        p.files[b] = p.files[a & 63];
                    }
                    p.cloexec.reset(b);
                    return done(b);
                }
                return done(fd ? p.install(fd) : badFd);
            }
            case 42:
            { // pipe
                auto r = std::make_shared<File>(pipeRead);
                auto w = std::make_shared<File>(pipeWrite, 1);
                r->ino = w->ino = nextIno++;
                r->peer = w;
                w->peer = r;
                r->data = w->data = std::make_shared<std::string>();
                int rd = p.install(r), wr = p.install(w);
                if (wr < 0 && rd >= 0) p.files[rd].reset();
                return done(wr < 0 ? wr : rd, wr);
            }
            case 48:
            { // signal
                if (!a || a >= p.signals.size() || (a == 9 && b)) return done(invalid);
                auto old = p.signals[a].handler;
                p.setSignal(a, {b, 0, 0});
                return done(old);
            }
            case 52: // shmsys: only the Macintosh low memory segment
                if (!allocatePtr || !m.lowFree) return done(invalid);
                if (a == 3 && b == 0x744c4f57 && !c && m.ui == Machine::UI::synced)
                {
                    m.ui = Machine::UI::located;
                    return done(1); // shmget("tLOW")
                }
                if (a != 0 || b != 1 || c != 1 || m.arg(3) != 0x2000 || m.ui != Machine::UI::located)
                    return done(invalid);
                m.ui = Machine::UI::attached;
                mem.write32(0x904, 0x8000); // private A5 world within the low page
                mem.write16(0xb22, 0x0200); // HWCfgFlags: A/UX Toolbox environment
                return done(0);
            case 54:
                if (!fd) return done(badFd);
                // Packaged Terminal handles editing and echo itself. Only expose
                // TCGETA on its streams, including inherited and duplicated fds.
                if (fd->pty || fd->kind == console || (fd->terminalStream && b == 0x40125401))
                {
                    auto &tty = fd->pty ? *fd->pty : consoleDefaults;
                    auto transfer = [&](auto &data, bool set) {
                        if (!m.valid(c, data.size())) return done(badAddress);
                        for (unsigned i = 0; i < data.size(); ++i)
                            if (set) data[i] = mem.read8(c + i);
                            else mem.write8(c + i, data[i]);
                        return done(0);
                    };
                    switch (b)
                    {
                        case 0x40125401: return transfer(tty.termio, false); // TCGETA
                        case 0x80125402: case 0x80125403: case 0x80125404: return transfer(tty.termio, true);
                        case 0x40067474: return transfer(tty.local, false);
                        case 0x80067475: return transfer(tty.local, true);
                        case 0x80087467: return transfer(tty.winsize, true);
                        case 0x40087468: return transfer(tty.winsize, false);
                        case 0x80047469: // TIOCSETCONS, confined to this session
                            if (fd->kind != ptySlave || !m.valid(c, 4)) return done(invalid);
                            consolePty = fd->pty;
                            return done(0);
                        case 0x2000746a: // Console setup accepts TIOCSETRDSIG.
                            // Readiness is polled. No asynchronous signal delivery yet.
                            return done(fd->pty && consolePty.lock() == fd->pty ? 0 : -25);
                        default: return done(-25);
                    }
                }
                if (fd->kind != userInterface || (macPid && macPid != p.pid)) return done(-25);
                switch (b)
                {
                    case 0x20005100: return done(5); // UI_GETVERSION
                    case 0x80045132: // UI_SYNC
                        if (!m.valid(c, 4)) return done(badAddress);
                        if (mem.read32(c) || m.ui != Machine::UI::inactive) return done(invalid);
                        m.ui = Machine::UI::synced;
                        return done(0);
                    case 0xc00a513f: // UI_SETCOFFNAME
                        if (!m.valid(c, 10)) return done(badAddress);
                        if (mem.read32(c) != unsigned(p.pid)) return done(invalid);
                        if (!stringAt(m, mem.read32(c + 4), path)) return done(badAddress);
                        if (path.size() != mem.read16(c + 8)) return done(invalid);
                        if (m.ui != Machine::UI::attached) return done(invalid);
                        if (volume)
                        {
                            std::string resolved;
                            if (int err = volumePath(*volume, path, p.cwd, resolved, true)) return done(err);
                            m.setApplication(*this, std::move(resolved));
                        }
                        else m.setApplication(*this, normalize(p.cwd, path));
                        if (trace) fprintf(stderr, "  UI_SETCOFFNAME %s length %u\n", path.c_str(), mem.read16(c + 8));
                        return done(0);
                    case 0x800a5125: // UI_ATTACHLAYER
                        if (!m.valid(c, 10)) return done(badAddress);
                        if (macPid) return done(-16);
                        if (m.ui != Machine::UI::attached || mem.read32(c) != 0) return done(invalid);
                        mem.write32(0x118, 0x8800); // TheZone, guest application heap
                        mem.write32(0x2aa, 0x8800); // ApplZone
                        mem.write16(0xa5a, m.hasApplicationFork() ? 2 : 0);
                        // One local resource file refnum. Zero leaves libmac1_s
                        // on its OpenRFPerm fallback when no fork was supplied.
                        mem.write16(0x900, !m.hasApplicationFork() ? 0 : 2);
                        if (trace) fprintf(stderr, "  UI_ATTACHLAYER CurApRefNum=%u fork=%zu\n",
                                           mem.read16(0x900), m.applicationSize());
                        // A worker can reach attach. Defer sampling Mac low
                        // memory until the Process Manager owns this task.
                        if (sample && !initManager) mem.write32(0x16a, sample().ticks);
                        if (initManager)
                        {
                            for (unsigned i = 0; i < mem.read8(0x910); ++i)
                                coffName += char(mem.read8(0x911 + i));
                            if (coffName.empty()) coffName = "COFF";
                            macPid = p.pid;
                        }
                        m.ui = Machine::UI::layer;
                        return done(0);
                    case 0x80105128: // UI_SELECT, 32-bit read mask
                        if (!m.valid(c, 16)) return done(badAddress);
                        if (mem.read32(c) != 32 || mem.read32(c + 8) || mem.read32(c + 12)) return done(invalid);
                        uiReadMask = mem.read32(c + 4);
                        return done(0);
                    case 0x20005101: // UI_SET
                        if (m.ui != Machine::UI::layer || c != 1) return done(invalid);
                        m.ui = Machine::UI::enabled;
                        return done(0);
                    default: return done(-25);
                }
            case 82: // select, read side
            {
                if (a > 32 || !b || c || m.arg(3)) return done(invalid);
                auto timeout = m.arg(4);
                if (!m.valid(b, 4) || (timeout && !m.valid(timeout, 8))) return done(badAddress);
                // A null timeout parks on the syscall. CommandShell polls
                // with a zero timeval after returning from WaitNextEvent.
                if (timeout && (mem.read32(timeout) || mem.read32(timeout + 4))) return done(notImplemented);
                uint32_t mask = mem.read32(b), bits;
                if (a < 32) mask &= (1u << a) - 1;
                int n = ready(p, mask, bits);
                if (n < 0) return done(n);
                if (!n && !timeout) return false;
                mem.write32(b, bits);
                return done(n);
            }
            case 73: return done(0); // gethostid on the standalone Q800
            case 74: // gethostname
            case 100: // getdomainname
            {
                // The NUL is part of the copy, only when it fits.
                const auto &name = nr == 74 ? hostName : domainName;
                auto n = std::min<size_t>(b, name.size() + 1);
                if (!m.valid(a, n)) return done(badAddress);
                for (size_t i = 0; i < n; ++i) mem.write8(a + i, name.data()[i]);
                return done(0);
            }
            case 102: // getgroups: the fixed root session has one group
                if (int32_t(a) < 1) return done(invalid);
                if (!m.valid(b, 4)) return done(badAddress);
                mem.write32(b, 0);
                return done(1);
            case 136: // _gettimeofday takes only the timeval
            case 168: // gettimeofday accepts two optional outputs
            {
                if (nr == 136 || a)
                {
                    if (!m.valid(a, 8)) return done(badAddress);
                    using namespace std::chrono;
                    auto us = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
                    mem.write32(a, us / 1000000);
                    mem.write32(a + 4, us % 1000000);
                }
                if (nr == 168 && b)
                {
                    if (!m.valid(b, 8)) return done(badAddress);
                    mem.write32(b, 0); // minutes west of UTC
                    mem.write32(b + 4, 0); // no daylight saving
                }
                return done(0);
            }
            case 57:
            { // utssys: uname, five 9-byte fields
                if (c) return done(notImplemented);
                if (!m.valid(a, 45)) return done(badAddress);
                char fields[5][9] = {"A/UX", "", "3.1.1", "SVR2", "mc68040"};
                hostName.copy(fields[1], 8);
                for (auto &field : fields)
                    for (auto ch : field)
                        mem.write8(a++, ch);
                return done(0);
            }
            case 60:
            {
                int old = p.mask;
                p.mask = a & 0777;
                return done(old);
            }
            case 62:
                if (!fd) return done(badFd);
                if (b == 0) return done(p.install(fd, c));
                if (b == 1) return done(p.cloexec[a]);
                if (b == 2)
                {
                    p.cloexec.set(a, c & 1);
                    return done(0);
                }
                if (b == 3) return done(fd->flags);
                if (b == 4 && fd->pty)
                {
                    fd->flags = (fd->flags & 3) | (c & ~3u);
                    return done(0);
                }
                return done(invalid);
            case 104: return done(p.files.size());
            case 63: // ulimit: file size (512-byte units) or maximum break
                if (a == 1) return done(RegularFile::limit / 512);
                if (a == 3) return done(m.heap + (2 << 20));
                return done(invalid);
            case 129:
            {
                if (!a || a >= p.signals.size() || (a == 9 && b)) return done(invalid);
                if ((b && !m.valid(b, 12)) || (c && !m.valid(c, 12))) return done(badAddress);
                auto old = p.signals[a];
                if (b) p.setSignal(a, {mem.read32(b), mem.read32(b + 4), mem.read32(b + 8)});
                if (c)
                {
                    mem.write32(c, old.handler);
                    mem.write32(c + 4, old.mask);
                    mem.write32(c + 8, old.flags);
                }
                return done(0);
            }
            case 130:
            case 131:
            {
                auto old = p.blocked;
                p.blocked = (nr == 130 ? old | a : a) & ~killBit;
                return done(old);
            }
            case 146: // setsid before opening the controlling PTY slave
                if (p.group == p.pid) return done(-1);
                p.group = p.pid;
                return done(p.group);
            case 150: // sigcleanup restores D0 and carry itself
                if (!m.signalCleanup(p.blocked)) return done(badAddress);
                p.blocked &= ~killBit;
                return true;
            case 127: return done(p.compat);
            case 128: p.compat = a; return done(0);
            default:
                if (trace) fprintf(stderr, "  unsupported %u\n", nr);
                return done(notImplemented);
        }
    }
};

Runtime::Runtime(NewPtr allocate, Sample sample, InitManager initManager, Toolbox toolbox) : state(new State)
{
    state->allocatePtr = allocate;
    state->sample = sample;
    state->initManager = initManager;
    state->toolbox = toolbox;
}

Runtime::~Runtime() = default;

bool Runtime::mounted() const { return state->base || state->volume; }

std::string Runtime::mount(const std::string &image, const std::string &overlay)
{
    if (running() || mounted() || !state->fs.empty() || state->directories.size() != 3)
        return "mount before loading files or starting a job, or use aux-reset";
    FileTree tree;
    auto err = tree.mount(image, overlay);
    if (!err.empty()) return err;
    // /etc/sysinitrc reads host and domain once at startup. Never use
    // the host OS name or consult the guest filesystem on each syscall.
    if (auto f = tree.file("/etc/HOSTNAME"); f && f->size && f->size <= 1024)
    {
        std::string line(f->size, 0);
        if (f->read(0, line.data(), line.size()) && line.find('\0') == line.npos)
        {
            std::istringstream names(line.substr(0, line.find('\n')));
            names >> state->hostName >> state->domainName;
        }
    }
    static_cast<FileTree &>(*state) = std::move(tree);
    return {};
}

std::string Runtime::sync() { return state->sync(); }

bool Runtime::put(const std::string &path, std::string bytes)
{
    std::istringstream input(std::move(bytes));
    return importFile(path, input);
}

bool Runtime::importFile(const std::string &path, std::istream &input)
{
    if (running() || !validPath(path) || path[0] != '/' || normalize("/", path) != path) return false;
    auto name = state->resolve(path);
    if (name.empty() || state->isDir(name) ||
        (state->fs.size() >= state->maxEntries() && !state->fs.count(name))) return false;
    std::shared_ptr<RegularFile> file;
    if (state->volume)
    {
        Fd fd;
        if (state->openFile(name, 0x301, fd) || !fd->file) return false;
        file = fd->file;
    }
    else file = std::make_shared<RegularFile>(state->used, state->base.get(), Ufs::Node{});
    char bytes[Ufs::block];
    do
    {
        input.read(bytes, sizeof bytes);
        auto n = input.gcount();
        if (input.bad() || (!input.eof() && input.fail()) || file->write(file->size, bytes, n) != n)
            return false;
    } while (!input.eof());
    state->dirty = true;
    if (!state->volume) state->fs[name] = std::move(file);
    return true;
}

std::string Runtime::start(const Args &args, Stdio stdio)
{
    if (running()) return "already running";
    if (args.empty()) return "missing program";
    auto &s = *state;
    s.tasks.clear();
    s.uiReadMask = 0;
    s.consoleDefaults = {};
    s.consolePty.reset();
    s.coffName.clear();
    s.in.clear();
    s.out.clear();
    s.error.clear();
    s.macPid = 0;
    s.blocked = false;
    s.eof = false;
    auto m = std::make_unique<Machine>();
    auto err = m->load(s, args.front(), args, {"PATH=/bin:/usr/bin:/mac/bin", "HOME=/", "TERM=dumb", "SHELL=/bin/sh"});
    if (!err.empty()) return err;
    auto &p = s.tasks.emplace_back(1, 0);
    s.nextPid = 1;
    s.lastPid = 0;
    p.machine = std::move(m);
    p.install(std::make_shared<File>(inputFile));
    p.install(std::make_shared<File>(outputFile, 1));
    p.files[2] = p.files[1];
    p.files[0]->terminalStream = p.files[1]->terminalStream = stdio == Stdio::Terminal;
    p.files[0]->ino = 1;
    p.files[1]->ino = 2;
    return {};
}

void Runtime::stop()
{
    state->tasks.clear();
    state->coffName.clear();
    state->macPid = 0;
}

bool Runtime::input(const std::string &bytes, bool eof)
{
    if (state->eof || bytes.size() > streamCapacity - state->in.size()) return false;
    state->blocked = false;
    state->in += bytes;
    state->eof = eof;
    return true;
}

const std::string &Runtime::coffName() const
{
    return state->coffName;
}

bool Runtime::runnable() const
{
    return running() && !state->blocked && !state->macPid;
}

void Runtime::run(unsigned rounds, unsigned budget)
{
    auto &s = *state;
    const int owner = s.macPid;
    int parked = 0;
    // One budget across all tasks, including slices ending in traps.
    // PIDs increase in list order. Save a PID, not an iterator that
    // wait() can invalidate, when stopping part way through a round.
    s.blocked = false;
    while (rounds-- && running())
    {
        bool progress = s.lastPid != 0;
        for (auto &p : s.tasks)
        {
            if (!p.machine || p.pid <= s.lastPid || p.pid == parked) continue;
            if (!budget) return;
            s.lastPid = p.pid;
            // Do not replace a suspended Toolbox callback's exception frame.
            if (p.machine->trap != 10 && (p.pending & ~p.blocked))
            {
                s.deliver(p);
                progress = true;
                if (!p.machine)
                {
                    if (!running()) break;
                    if (owner != s.macPid) return;
                    continue;
                }
            }
            auto &m = *p.machine;
            if (m.trap < 0 && m.fault.empty())
            {
                if (m.ui >= Machine::UI::layer && s.sample)
                {
                    m.event = s.sample();
                    m.mem.write32(0x16a, m.event.ticks);
                }
                budget -= m.run(budget);
                progress = true;
            }
            if (m.trap == 10 && m.fault.empty())
            {
                // Record whether the bridge returned to the caller.
                unsigned op = m.mem.read16(m.mem.read32(m.core->reg(A7) + 2)), selector = 0;
                if (s.trace)
                {
                    if (op == 0xa08b && m.valid(m.core->reg(A0), 2))
                        selector = m.mem.read16(m.core->reg(A0));
                    if (op == 0xa260) selector = m.core->reg(D0);
                    if (op == 0xabf9 || op == 0xa88f)
                    {
                        auto addr = m.core->reg(USP) + (op == 0xabf9 ? 4u : 0u);
                        if (m.valid(addr, 2)) selector = m.mem.read16(addr);
                    }
                }
                if (op == 0xabf9)
                {
                    auto sp = m.core->reg(USP);
                    if (m.valid(sp, 6) && m.mem.read16(sp + 4) == 6 && m.valid(m.mem.read32(sp), 4))
                    {
                        auto pid = m.mem.read32(m.mem.read32(sp));
                        m.hasChildren = pid && std::any_of(s.tasks.begin(), s.tasks.end(),
                            [pid](const auto &task) { return task.machine && uint32_t(task.parent) == pid; });
                    }
                }
                if (op == 0xa860)
                {
                    uint32_t bits;
                    m.ioReady = s.ready(p, s.uiReadMask, bits) > 0;
                }
                if (op == 0xa9f4 && m.ui == Machine::UI::started)
                {
                    if (s.trace) fprintf(stderr, "  ExitToShell SIGTERM handler=%08x\n", p.signals[15].handler);
                    m.exitToShell(p.signals[15].handler);
                    // The handler can still reference Toolbox allocations.
                    // Hand back only when exec or exit destroys this Machine.
                }
                else m.toolbox(s.allocatePtr, s.initManager, s.toolbox, s, p.pid, s.trace);
                if (s.trace && (m.trap != 10 || !m.fault.empty()))
                    fprintf(stderr, "  bridge %04x %u %s\n", op, selector, m.fault.empty() ? "returned" : "stopped");
            }
            if (m.yield && m.fault.empty())
            {
                m.yield = false;
                // A suspended Toolbox frame belongs to this task. Its
                // UNIX siblings can still use the rest of this turn.
                if (!s.macPid || s.tasks.size() == 1)
                {
                    s.lastPid = 0;
                    return;
                }
                parked = p.pid;
                continue;
            }
            if (!m.fault.empty())
            {
                s.error = m.fault;
                s.terminate(p, 11);
            }
            else if (m.trap >= 0 && s.syscall(p))
                progress = true;
            // Finish the attach syscall first. Stop before returning to
            // user code so the host can switch the Macintosh world.
            if (running() && owner != s.macPid)
            {
                if (s.tasks.size() == 1) s.lastPid = 0;
                return;
            }
            if (!running()) break;
        }
        if (!running())
        {
            s.tasks.erase(std::next(s.tasks.begin()), s.tasks.end());
            s.macPid = 0;
            s.coffName.clear();
            break;
        }
        // No init process in this session. Collect dead orphans between rounds.
        s.tasks.remove_if([&](const Process &p) {
            if (p.parent || p.machine) return false;
            if (s.trace) fprintf(stderr, "reaped orphan %d status=%d\n", p.pid, p.exitStatus);
            return true;
        });
        s.lastPid = 0;
        if (!progress)
        {
            s.blocked = true;
            break;
        }
        if (!budget) break;
    }
}

bool Runtime::running() const
{
    return !state->tasks.empty() && state->tasks.front().machine != nullptr;
}

int Runtime::status() const
{
    if (state->tasks.empty() || running()) return -1;
    int status = state->tasks.front().exitStatus;
    return (status & 255) ? 128 + (status & 255) : status >> 8;
}

std::string Runtime::output(size_t limit)
{
    if (limit < state->out.size())
    {
        auto chunk = state->out.substr(0, limit);
        state->out.erase(0, limit);
        return chunk;
    }
    return std::exchange(state->out, {});
}

std::string Runtime::error() const
{
    return state->error;
}
} // namespace aux68k
