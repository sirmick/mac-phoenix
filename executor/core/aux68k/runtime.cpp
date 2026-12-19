#include "runtime.h"
#include "machine.h"
#include <algorithm>
#include <array>
#include <bitset>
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
constexpr size_t capacity = 1 << 20;

enum Kind
{
    inputFile,
    outputFile,
    regular,
    directory,
    userInterface,
    console,
    pipeRead,
    pipeWrite
};

struct File
{
    Kind kind;
    int flags = 0;
    size_t offset = 0;
    unsigned ino = 0;
    std::shared_ptr<std::string> data;
    std::weak_ptr<File> peer;

    File(Kind k, int f = 0) : kind(k), flags(f) {}
};

using Fd = std::shared_ptr<File>;

struct Process
{
    int pid, parent;
    std::unique_ptr<Machine> machine;
    std::array<Fd, 64> files{};
    std::bitset<64> cloexec;
    std::string cwd = "/";
    int exitStatus = -1;
    uint32_t mask = 022, compat = 0, blocked = 0;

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

    void terminate(int status)
    {
        files = {};
        exitStatus = status;
        machine.reset();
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

struct Runtime::State
{
    Runtime::NewPtr allocatePtr;
    Runtime::Sample sample;
    Runtime::InitManager initManager;
    Runtime::Toolbox toolbox;
    std::string coffName;
    const bool trace = std::getenv("EXECUTOR_AUX_TRACE") != nullptr;
    Files fs;
    // The front process owns this invocation. Children are reaped by wait,
    // and the entire job is discarded on exit of the front process.
    std::list<Process> tasks;
    int nextPid = 1;
    std::string in, out, error;
    bool eof = false;

    bool isDir(const std::string &path) const
    {
        if (directories.count(path)) return true;
        auto it = fs.lower_bound(path + "/");
        return it != fs.end() && it->first.compare(0, path.size() + 1, path + "/") == 0;
    }

    std::set<std::string> directories{"/", "/tmp", "/dev"};
    std::map<std::string, unsigned> numbers;
    unsigned nextIno = 4; // 1..3 reserved for the console

    unsigned ino(const std::string &name)
    {
        auto [it, inserted] = numbers.emplace(name, nextIno);
        if (inserted) ++nextIno;
        return it->second;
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
            be16(last + 2, ino(normalize(name, leaf)));
            be16(last + 4, bytes);
            be16(last + 6, leaf.size());
            result.replace(last + 8, leaf.size(), leaf);
        };
        entry(".");
        entry("..");
        std::string prefix = name == "/" ? "/" : name + "/";
        std::set<std::string> children;
        for (const auto &dir : directories)
            if (dir != name && dir.compare(0, prefix.size(), prefix) == 0)
                children.insert(dir.substr(prefix.size(), dir.find('/', prefix.size()) - prefix.size()));
        for (auto &[key, contents] : fs)
        {
            if (key.compare(0, prefix.size(), prefix)) continue;
            auto leaf = key.substr(prefix.size());
            children.insert(leaf.substr(0, leaf.find('/')));
        }
        for (auto &leaf : children)
            entry(leaf);
        finish();
        return result;
    }

    int stat(Machine &m, uint32_t addr, const Fd &fd, bool extended)
    {
        if (!fd) return badFd;
        // 2-byte alignment in sys/stat.h. xstat adds st_xerror and nine longs.
        const unsigned length = extended ? 98 : 58;
        if (!m.valid(addr, length)) return badAddress;
        auto &mem = m.mem;
        for (unsigned i = 0; i < length; i++)
            mem.write8(addr + i, 0);
        unsigned mode = fd->kind == directory                           ? 0040755
                        : fd->kind == regular                           ? 0100755
                        : fd->kind == pipeRead || fd->kind == pipeWrite ? 0010600
                                                                        : 0020600;
        mem.write16(addr, 1);
        mem.write16(addr + 2, fd->ino);
        mem.write16(addr + 4, mode);
        mem.write16(addr + 6, 1);
        unsigned size = fd->data ? fd->data->size() : 0;
        mem.write32(addr + 14, size);
        mem.write32(addr + 22, fd->ino);
        mem.write32(addr + 42, 4096);
        mem.write32(addr + 46, (size + 511) / 512);
        return 0;
    }

    bool parentExists(const std::string &path) const
    {
        auto pos = path.rfind('/');
        return pos == 0 || (pos != std::string::npos && isDir(path.substr(0, pos)));
    }

    int openFile(const std::string &name, int flags, Fd &fd)
    {
        if ((flags & 3) == 3) return invalid;
        bool dir = isDir(name);
        fd = std::make_shared<File>(dir ? directory : regular, flags);
        if (dir)
        {
            if (flags & 3) return -21;
            fd->data = std::make_shared<std::string>(directoryData(name));
        }
        else
        {
            auto it = fs.find(name);
            if (it == fs.end())
            {
                if (!(flags & 0x100) || name.empty() || !parentExists(name)) return noEntry;
                if (fs.size() >= 128) return -28;
                it = fs.emplace(name, std::make_shared<std::string>()).first;
            }
            else if ((flags & 0x500) == 0x500)
                return -17;
            fd->data = it->second;
            if ((flags & 0x200) && (flags & 3)) fd->data->clear();
        }
        fd->ino = ino(name);
        return 0;
    }

    int open(Process &p, const std::string &name, int flags)
    {
        if (std::find(p.files.begin(), p.files.end(), nullptr) == p.files.end()) return -24;
        Fd fd;
        int err = openFile(name, flags, fd);
        return err ? err : p.install(fd);
    }

    int write(Machine &m, const Fd &fd, uint32_t addr, uint32_t size)
    {
        if (fd->kind == userInterface || fd->kind == console) return badFd;
        if (!size) return 0;
        if (!m.valid(addr, size)) return badAddress;
        if (fd->kind == pipeWrite && fd->peer.expired()) return -32;
        auto &bytes = fd->kind == outputFile ? out : *fd->data;
        size_t pos = fd->kind == regular && !(fd->flags & 8) ? fd->offset : bytes.size();
        if (pos + uint64_t(size) > capacity) return -27;
        if (bytes.size() < pos + size) bytes.resize(pos + size);
        for (unsigned i = 0; i < size; ++i)
            bytes[pos + i] = m.mem.read8(addr + i);
        if (fd->kind == regular) fd->offset = pos + size;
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
        Fd fd = a < p.files.size() ? p.files[a] : nullptr;
        auto done = [&](int value, int other = 0)
        {
            m.result(value, other);
            return true;
        };
        std::string path;
        switch (nr)
        {
            case 5:
            case 8:
            case 10:
            case 11:
            case 12:
            case 33:
            case 59:
            case 108:
            case 109:
            case 111:
            case 125:
            case 163:
            case 166:
                if (!stringAt(m, a, path)) return done(badAddress);
                if (path.empty()) return done(noEntry);
                path = normalize(p.cwd, path);
                if (!validPath(path)) return done(-83);
                if (trace) fprintf(stderr, "  path %s\n", path.c_str());
        }
        switch (nr)
        {
            case 1: // exit
                p.terminate((a & 255) << 8);
                return true;
            case 2:
            { // fork
                if (m.ui >= Machine::UI::attached) return done(notImplemented);
                if (tasks.size() >= 16) return done(-11);
                auto &child = tasks.emplace_back(++nextPid, p.pid);
                child.machine = m.fork();
                child.cwd = p.cwd;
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
                if (!m.valid(m.arg(3), 4)) return done(badAddress);
                mem.write32(m.arg(3), fd->offset);
                [[fallthrough]];
            case 3:
            { // read
                if (!fd || (fd->flags & 3) == 1) return done(badFd);
                if (fd->kind == userInterface || fd->kind == console) return done(badFd);
                if (!c) return done(0);
                auto &bytes = fd->kind == inputFile ? in : *fd->data;
                bool stream = fd->kind == inputFile || fd->kind == pipeRead;
                if (bytes.empty() &&
                    ((fd->kind == inputFile && !eof) || (fd->kind == pipeRead && !fd->peer.expired())))
                    return false;
                size_t n = std::min<size_t>(c, bytes.size() - std::min(fd->offset, bytes.size()));
                if (!m.valid(b, n)) return done(badAddress);
                for (size_t i = 0; i < n; ++i)
                    mem.write8(b + i, bytes[fd->offset + i]);
                if (stream)
                    bytes.erase(0, n);
                else
                    fd->offset += n;
                return done(n);
            }
            case 107: // writev
            case 4:
            { // write
                if (!fd || !(fd->flags & 3)) return done(badFd);
                if (nr == 4) return done(write(m, fd, b, c));
                if (c > 16) return done(invalid);
                if (!m.valid(b, 8 * c)) return done(badAddress);
                int total = 0;
                for (unsigned i = 0; i < c; ++i)
                {
                    int count = write(m, fd, mem.read32(b + i * 8), mem.read32(b + i * 8 + 4));
                    if (count < 0) return done(total ? total : count);
                    total += count;
                }
                return done(total);
            }
            case 5:
                if (allocatePtr && (path == "/dev/uinter0" || path == "/dev/console"))
                    return done(p.install(std::make_shared<File>(path == "/dev/uinter0" ? userInterface : console, b)));
                return done(open(p, path, b));
            case 6:
                if (!fd) return done(badFd);
                p.files[a].reset();
                return done(0);
            case 7:
            { // wait
                bool children = false;
                for (auto it = tasks.begin(); it != tasks.end(); ++it)
                {
                    if (it->parent != p.pid) continue;
                    children = true;
                    if (it->exitStatus < 0) continue;
                    done(it->pid, it->exitStatus);
                    tasks.erase(it);
                    return true;
                }
                return children ? false : done(-10);
            }
            case 8: return done(open(p, path, 0x301));
            case 10:
                if (!fs.erase(path)) return done(noEntry);
                numbers.erase(path);
                return done(0);
            case 108:
                if (isDir(path) || fs.count(path)) return done(-17);
                if (!parentExists(path)) return done(noEntry);
                if (directories.size() >= 128) return done(-28);
                directories.insert(path);
                return done(0);
            case 109:
            {
                if (!directories.count(path)) return done(noEntry);
                if (path == "/" || path == "/dev" || path == "/tmp") return done(-16);
                auto prefix = path + "/";
                for (auto &[key, data] : fs)
                    if (!key.compare(0, prefix.size(), prefix)) return done(-86);
                for (auto &key : directories)
                    if (!key.compare(0, prefix.size(), prefix)) return done(-86);
                directories.erase(path);
                numbers.erase(path);
                return done(0);
            }
            case 11:
            case 59:
            { // exec / execve
                if (!fs.count(path)) return done(noEntry);
                Args args, env;
                if (!stringsAt(m, b, args) || (nr == 59 && !stringsAt(m, c, env))) return done(badAddress);
                if (args.empty()) args.push_back(path);
                auto image = std::make_unique<Machine>();
                std::string err = image->load(fs, path, args, env);
                if (!err.empty()) return done(-8);
                for (unsigned i = 0; i < p.files.size(); ++i)
                    if (p.cloexec[i]) p.files[i].reset();
                for (auto &sig : p.signals)
                    if (sig.handler != 1) sig = {};
                p.machine = std::move(image);
                return true;
            }
            case 12:
                if (!isDir(path)) return done(fs.count(path) ? -20 : noEntry);
                p.cwd = path;
                return done(0);
            case 13: return done(std::time(nullptr));
            case 17: return done(m.resize(a) ? 0 : -12);
            case 111:
            case 125:
            case 163:
            case 166:
            {
                Fd object;
                int err = openFile(path, 0, object);
                return done(err ? err : stat(m, b, object, nr >= 162));
            }
            case 124:
            case 162: return done(stat(m, b, fd, nr == 162));
            case 19:
            {
                if (!fd) return done(badFd);
                if (fd->kind != regular && fd->kind != directory) return done(-29);
                if (c > 2) return done(invalid);
                int64_t pos = int32_t(b);
                if (c == 1) pos += int64_t(fd->offset);
                if (c == 2) pos += int64_t(fd->data->size());
                if (pos < 0 || pos > 0x7fffffff) return done(invalid);
                fd->offset = pos;
                return done(pos);
            }
            case 20: return done(p.pid, p.parent);
            case 24:
            case 47: return done(0, 0);
            case 33: return done(fs.count(path) || isDir(path) ? 0 : noEntry);
            case 39: return a == 0 ? done(1) : done(notImplemented);
            case 41:
            {
                if (a >= 128) return done(badFd);
                if (a & 64)
                {
                    if (!p.files[a & 63] || b >= 64) return done(badFd);
                    p.files[b] = p.files[a & 63];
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
            { // record disposition (delivery still pending)
                if (!a || a >= p.signals.size()) return done(invalid);
                auto old = p.signals[a].handler;
                p.signals[a] = {b, 0, 0};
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
                if (fd->kind != userInterface) return done(-25);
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
                        m.setApplication(fs, normalize(p.cwd, path));
                        if (trace) fprintf(stderr, "  UI_SETCOFFNAME %s length %u\n", path.c_str(), mem.read16(c + 8));
                        return done(0);
                    case 0x800a5125: // UI_ATTACHLAYER
                        if (!m.valid(c, 10)) return done(badAddress);
                        if (initManager && !coffName.empty()) return done(-16);
                        if (m.ui != Machine::UI::attached || mem.read32(c) != 0) return done(invalid);
                        mem.write32(0x118, 0x8800); // TheZone, guest application heap
                        mem.write32(0x2aa, 0x8800); // ApplZone
                        mem.write16(0xa5a, m.hasApplicationFork() ? 2 : 0);
                        // One local resource file refnum. Zero leaves libmac1_s
                        // on its OpenRFPerm fallback when no fork was supplied.
                        mem.write16(0x900, !m.hasApplicationFork() ? 0 : 2);
                        if (trace) fprintf(stderr, "  UI_ATTACHLAYER CurApRefNum=%u fork=%zu\n",
                                           mem.read16(0x900), m.applicationSize());
                        if (sample) mem.write32(0x16a, sample().ticks);
                        if (initManager)
                        {
                            for (unsigned i = 0; i < mem.read8(0x910); ++i)
                                coffName += char(mem.read8(0x911 + i));
                            if (coffName.empty()) coffName = "COFF";
                        }
                        m.ui = Machine::UI::layer;
                        return done(0);
                    case 0x20005101: // UI_SET
                        if (m.ui != Machine::UI::layer || c != 1) return done(invalid);
                        m.ui = Machine::UI::enabled;
                        return done(0);
                    default: return done(-25);
                }
            case 57:
            { // utssys: uname, five 9-byte fields
                if (c) return done(notImplemented);
                if (!m.valid(a, 45)) return done(badAddress);
                const char fields[5][9] = {"A/UX", "executor", "3.1.1", "SVR2", "mc68040"};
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
                return done(invalid);
            case 104: return done(p.files.size());
            case 63: // ulimit: file size (512-byte units) or maximum break
                if (a == 1) return done(capacity / 512);
                if (a == 3) return done(m.heap + (2 << 20));
                return done(invalid);
            case 129:
            {
                if (!a || a >= p.signals.size()) return done(invalid);
                if ((b && !m.valid(b, 12)) || (c && !m.valid(c, 12))) return done(badAddress);
                auto old = p.signals[a];
                if (b) p.signals[a] = {mem.read32(b), mem.read32(b + 4), mem.read32(b + 8)};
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
                p.blocked = nr == 130 ? old | a : a;
                return done(old);
            }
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

bool Runtime::put(const std::string &path, std::string bytes)
{
    if (running() || !validPath(path) || path[0] != '/' || bytes.size() > capacity || state->isDir(path) ||
        normalize("/", path) != path || state->fs.size() >= 128)
        return false;
    state->fs[path] = std::make_shared<std::string>(std::move(bytes));
    return true;
}

std::string Runtime::start(const Args &args)
{
    if (running()) return "already running";
    if (args.empty()) return "missing program";
    auto &s = *state;
    s.tasks.clear();
    s.coffName.clear();
    s.in.clear();
    s.out.clear();
    s.error.clear();
    s.eof = false;
    auto m = std::make_unique<Machine>();
    auto err = m->load(s.fs, args.front(), args, {"PATH=/bin:/usr/bin", "HOME=/", "TERM=dumb", "SHELL=/bin/sh"});
    if (!err.empty()) return err;
    auto &p = s.tasks.emplace_back(1, 0);
    s.nextPid = 1;
    p.machine = std::move(m);
    p.install(std::make_shared<File>(inputFile));
    p.install(std::make_shared<File>(outputFile, 1));
    p.files[2] = p.files[1];
    p.files[0]->ino = 1;
    p.files[1]->ino = 2;
    return {};
}

void Runtime::stop()
{
    state->tasks.clear();
}

bool Runtime::input(const std::string &bytes, bool eof)
{
    if (state->eof || bytes.size() > capacity - state->in.size()) return false;
    state->in += bytes;
    state->eof = eof;
    return true;
}

const std::string &Runtime::coffName() const
{
    return state->coffName;
}

void Runtime::run(unsigned rounds)
{
    auto &s = *state;
    // A tight guest loop must not monopolise the browser's worker or the
    // desktop emulator thread. Short syscalls can still finish in one poll.
    bool attached = !s.coffName.empty();
    unsigned quanta = 0;
    while (rounds-- && running())
    {
        bool progress = false;
        for (auto &p : s.tasks)
        {
            if (!p.machine) continue;
            auto &m = *p.machine;
            if (m.trap < 0)
            {
                if (m.ui >= Machine::UI::timer && s.sample)
                {
                    m.event = s.sample();
                    m.mem.write32(0x16a, m.event.ticks);
                }
                m.run();
                if (m.trap < 0) ++quanta;
                progress = true;
            }
            if (m.trap == 10 && m.fault.empty())
            {
                // Record whether the bridge returned to the caller.
                unsigned op = m.mem.read16(m.mem.read32(m.core->reg(A7) + 2)), selector = 0;
                if (s.trace)
                {
                    if (op == 0xa260) selector = m.core->reg(D0);
                    if (op == 0xabf9 || op == 0xa88f)
                    {
                        auto addr = m.core->reg(USP) + (op == 0xabf9 ? 4u : 0u);
                        if (m.valid(addr, 2)) selector = m.mem.read16(addr);
                    }
                }
                if (op == 0xa9f4 && m.ui == Machine::UI::started)
                {
                    if (s.trace) fprintf(stderr, "  ExitToShell SIGTERM handler=%08x\n", p.signals[15].handler);
                    m.exitToShell(p.signals[15].handler);
                    if (m.fault.empty()) s.coffName.clear();
                }
                else m.toolbox(s.allocatePtr, s.initManager, s.toolbox, s.fs, p.pid, s.trace);
                if (s.trace && (m.trap != 10 || !m.fault.empty()))
                    fprintf(stderr, "  bridge %04x %u %s\n", op, selector, m.fault.empty() ? "returned" : "stopped");
            }
            if (m.yield && m.fault.empty())
            {
                m.yield = false;
                return;
            }
            if (!m.fault.empty())
            {
                s.error = m.fault;
                p.terminate(11);
            }
            else if (m.trap >= 0 && s.syscall(p))
                progress = true;
            // Finish the attach syscall first. Stop before returning to
            // user code so the host can switch the Macintosh world.
            if (!attached && !s.coffName.empty()) return;
            if (!running())
            {
                s.tasks.erase(std::next(s.tasks.begin()), s.tasks.end());
                break;
            }
        }
        if (!progress || quanta >= 16) break;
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
