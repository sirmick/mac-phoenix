#pragma once
#include "cpu_core.h"
#include "runtime.h"
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace aux68k
{

using Files = std::map<std::string, std::shared_ptr<std::string>>;

// One session tree shared by getdirentries and the Toolbox picker.
struct FileTree
{
    Files fs;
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
    bool startupTrap(uint16_t op, uint32_t pc, int pid, bool trace);
    static constexpr uint16_t rootWD = 0x8003;
    bool rootOpen = false;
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
    friend bool Runtime::macToolbox(Machine &, uint16_t, NewPtr, bool, FileTree &);
    std::map<int, std::string> resourceFiles;
    struct Segment
    {
        unsigned count;
        uint32_t handle;
    };
    std::map<uint32_t, Segment> segments;
    void releaseHandle(uint32_t master);
    int resizeHandle(uint32_t h, uint32_t size, Runtime::NewPtr alloc);
    uint32_t loadResource(uint32_t type, uint16_t id, Runtime::NewPtr alloc);
    uint32_t newPtr(uint32_t size, Runtime::NewPtr allocatePtr);
    uint32_t newHandle(uint32_t size, Runtime::NewPtr allocatePtr);
    bool resourceTrap(uint16_t op, const Files &files, Runtime::NewPtr allocatePtr,
                      Runtime::InitManager manager, bool trace);
    uint32_t copyHandle(Runtime::NewPtr allocatePtr, const void *data, unsigned size, unsigned padding = 0);
    uint32_t currentPort() const;
    bool graphicsTrap(uint16_t op, Runtime::NewPtr allocatePtr, Runtime::InitManager manager, bool trace);
    bool layoutTrap(uint16_t op, Runtime::InitManager manager, bool trace);

  public:
    Machine();
    enum class UI { inactive, synced, located, attached, layer, enabled, timer, started };
    Runtime::EventState event{};
    UI ui = UI::inactive;
    bool lowFree = false;
    size_t applicationSize() const { return hasApplicationFork() ? resourceFiles.at(2).size() : 0; }
    bool hasApplicationFork() const { return resourceFiles.count(2); }
    void setApplication(const Files &files, std::string path);
    void toolbox(Runtime::NewPtr allocate, Runtime::InitManager initManager, Runtime::Toolbox call,
                 FileTree &tree, int pid, bool trace);
    cpu::GuestMemory mem;
    std::unique_ptr<cpu::Core> core;
    uint32_t heap = 0, brk = 0;
    std::string fault;
    int trap = -1;
    bool yield = false;
    void exitToShell(uint32_t handler);

    std::string load(const Files &files, const std::string &program, const Args &argv, const Args &env);
    std::unique_ptr<Machine> fork() const;
    bool resize(uint32_t end);
    bool valid(uint32_t addr, uint32_t count) const;
    uint32_t arg(unsigned index) const;
    void result(int32_t value, int32_t second = 0);
    void run();
};
} // namespace aux68k
