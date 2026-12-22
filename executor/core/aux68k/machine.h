#pragma once
#include "cpu_core.h"
#include "runtime.h"
#include "ext2.h"
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace aux68k
{

// The inode and its private blocks are shared by independent opens. The
// offset belongs to the open file description, shared only by dup/fork.
struct RegularFile
{
    static constexpr uint32_t block = Ufs::block, limit = 0x7fffffff;
    // A mounted tree can dirty the entire partition. Keep the original
    // allowance for temporary sessions and overlays made on tiny images.
    uint64_t maxBlocks() const
    {
        constexpr uint64_t temporary = (128 << 20) / block;
        return disk ? std::max(temporary, disk->partitionBytes() / block) : temporary;
    }
    using Blocks = std::map<uint32_t, std::string>;
    std::shared_ptr<size_t> used;
    Ufs *disk;
    Ufs::Node original;
    uint32_t size, mtime;
    Blocks blocks;
    WritableVolume *volume = nullptr;
    std::string held;

    RegularFile(std::shared_ptr<size_t> used, Ufs *disk, Ufs::Node node)
        : used(used), disk(disk), original(node), size(node.size),
          mtime(node.number ? node.mtime : std::time(nullptr)) {}
    RegularFile(const RegularFile &) = delete;
    ~RegularFile()
    {
        if (!held.empty() && volume->remove(held, false, nullptr))
            std::fprintf(stderr, "A/UX: final close could not reap %s\n", held.c_str());
        *used -= blocks.size();
    }
    bool truncate();
    bool read(uint32_t pos, char *out, size_t count) const;
    int write(uint32_t pos, const char *in, size_t count);
};

using Files = std::map<std::string, std::shared_ptr<RegularFile>>;

// One session tree shared by getdirentries and the Toolbox picker.
struct FileTree
{
    std::unique_ptr<WritableVolume> volume;
    Files fs;
    std::shared_ptr<size_t> used = std::make_shared<size_t>(0);
    mutable std::map<std::string, std::weak_ptr<RegularFile>> readers;
    std::unique_ptr<Ufs> base;
    std::set<std::string> removed;
    std::string overlay;
    bool dirty = false;

    uint64_t maxEntries() const { return base ? base->inodeCount() : 128; }
    uint64_t maxDeletions() const { return std::max<uint64_t>(4096, maxEntries()); }

    bool isDir(const std::string &path) const;
    bool hasFile(const std::string &path) const;
    Ufs::Node lower(const std::string &path) const;
    std::shared_ptr<RegularFile> file(const std::string &path) const;
    std::string resolve(std::string path, bool follow = true) const;
    std::string mount(const std::string &image, const std::string &changes);
    std::string sync();

    std::set<std::string> directories{"/", "/tmp", "/dev"};
    std::map<std::string, unsigned> numbers;
    unsigned nextIno = 4; // 1..3 reserved for the console

    unsigned ino(const std::string &name)
    {
        if (volume)
            if (auto n = lower(name).number) return n;
        auto [it, inserted] = numbers.emplace(name, nextIno);
        if (inserted) ++nextIno;
        return it->second;
    }
    std::set<std::string> children(const std::string &name) const;
};

using Args = std::vector<std::string>;

// A distinct machine so UNIX text at $a8 and stacks near $ffffffff never
// alias Executor's low memory, host stacks or Macintosh trap tables.
class Machine final : public cpu::Host, private cpu::GuestMemory::Io
{
    static constexpr unsigned page = cpu::GuestMemory::PAGE_BYTES;
    std::map<uint32_t, std::vector<uint8_t>> pages;
    unsigned slices = 0;
    OpResult host_op(cpu::Core &, uint32_t op, uint32_t pc) override;
    void slice_end(cpu::Core &) override;
    uint32_t read(uint32_t addr, int) override;
    void write(uint32_t addr, uint32_t value, int size) override;
    struct Block
    {
        uint32_t size;
        std::shared_ptr<uint8_t> data;
    };
    std::map<uint32_t, Block> blocks;
    uint32_t sharedBytes = 0;
    uint8_t *block(uint32_t address, uint32_t size) const;

    // Each patch and its saved vector belong to the UNIX CPU.
    static constexpr uint32_t originalMenuKey = 0x8200;
    static constexpr uint32_t originalRecover = 0x8204;
    uint32_t menuKey = originalMenuKey, recover = originalRecover;
    bool suspendPending = false;
    bool grafReady = false, windowsReady = false;
    bool startupTrap(uint16_t op, uint32_t pc, int pid, bool trace, const FileTree &tree);
    bool idToPath(uint32_t record, const FileTree &tree);
    static constexpr uint16_t rootWD = 0x8003;
    bool rootOpen = false;
    static constexpr uint16_t redirectWD = 0x8004;
    uint32_t redirectDir = 0;
    int workingDirectory(uint32_t pb, unsigned selector, bool trace);
    bool allocate(uint32_t addr, uint32_t count);
    // Only the guest owns these master pointers and zone headers.
    struct Zone
    {
        uint32_t base = 0, size = 0, first = 0, limit = 0;
        std::map<uint32_t, uint32_t> live;
        uint32_t take(uint32_t size);
    } zone;
    static constexpr uint32_t appZone = 0x8800;
    uint32_t nextMaster = 0x9000;
    std::set<uint32_t> pixPats;
    std::map<uint32_t, uint32_t> handles, handleSizes;
    // A live Toolbox record belongs to its host object until disposal.
    std::set<uint32_t> pinned;
    struct Bridge;
    std::shared_ptr<Bridge> bridge;
    // HandToHand can save a dialog editor and its separate text handle.
    std::map<uint32_t, uint32_t> editorCopies; // live master -> saved copy, or zero
    bool (*restoreEditor)(Bridge &, uint32_t) = nullptr;
    friend bool Runtime::macToolbox(Machine &, uint16_t, NewPtr, bool, FileTree &);
    struct ResourceFile
    {
        explicit ResourceFile(std::string_view bytes) : fork(bytes) {}
        std::string fork;
        std::map<size_t, uint32_t> loaded; // resource map entry -> guest master
    };
    std::map<int, ResourceFile> resourceFiles;
    struct Segment
    {
        unsigned count;
        uint32_t handle;
    };
    std::map<uint32_t, Segment> segments;
    void releaseHandle(uint32_t master);
    int resizeHandle(uint32_t h, uint32_t size, Runtime::NewPtr alloc);
    std::pair<uint32_t, size_t> getResource(uint32_t type, uint16_t id, Runtime::NewPtr alloc,
                                            bool currentOnly, const std::string_view *name = nullptr);
    uint32_t loadResource(uint32_t type, uint16_t id, Runtime::NewPtr alloc);
    uint32_t newPtr(uint32_t size, Runtime::NewPtr allocatePtr);
    uint32_t newHandle(uint32_t size, Runtime::NewPtr allocatePtr);
    bool resourceTrap(uint16_t op, const FileTree &files, Runtime::NewPtr allocatePtr,
                      Runtime::InitManager manager, bool trace);
    uint32_t copyHandle(Runtime::NewPtr allocatePtr, const void *data, unsigned size, unsigned padding = 0);
    uint32_t openPort = 0;
    uint32_t currentPort() const;
    bool openGuestPort(Runtime::NewPtr allocatePtr, Runtime::InitManager manager, bool trace);

  public:
    Machine();
    enum class UI { inactive, synced, located, attached, layer, enabled, timer, started };
    Runtime::EventState event{};
    UI ui = UI::inactive;
    bool lowFree = false, ioReady = false, hasChildren = false;
    size_t applicationSize() const { return hasApplicationFork() ? resourceFiles.at(2).fork.size() : 0; }
    bool hasApplicationFork() const { return resourceFiles.count(2); }
    void setApplication(const FileTree &files, std::string path);
    void toolbox(Runtime::NewPtr allocate, Runtime::InitManager initManager, Runtime::Toolbox call,
                 FileTree &tree, int pid, bool trace);
    cpu::GuestMemory mem;
    std::unique_ptr<cpu::Core> core;
    uint32_t heap = 0, brk = 0;
    std::string fault;
    int trap = -1;
    bool yield = false;
    void deliverSignal(unsigned number, uint32_t handler, uint32_t mask);
    bool signalCleanup(uint32_t &mask);
    void exitToShell(uint32_t handler);

    std::string load(const FileTree &files, const std::string &program, const Args &argv, const Args &env);
    std::unique_ptr<Machine> fork() const;
    bool resize(uint32_t end);
    bool valid(uint32_t addr, uint32_t count) const;
    uint32_t arg(unsigned index) const;
    void result(int32_t value, int32_t second = 0);
    unsigned run(unsigned budget);
};
} // namespace aux68k
