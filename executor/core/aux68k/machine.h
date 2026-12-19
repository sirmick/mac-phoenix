#pragma once
#include "cpu_core.h"
#include "runtime.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aux68k
{

using Files = std::map<std::string, std::shared_ptr<std::string>>;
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

    // Only MenuKey is patched by the measured startup path. Keep the
    // saved vector out of ROMlib's trap table and in this CPU's address space.
    static constexpr uint32_t originalMenuKey = 0x8200;
    uint32_t menuKey = originalMenuKey;
    bool suspendPending = false;
    bool grafReady = false, windowsReady = false;
    bool startupTrap(uint16_t op, uint32_t pc, int pid, bool trace);
    bool rootOpen = false;
    int workingDirectory(uint32_t pb, unsigned selector, bool trace);
    bool allocate(uint32_t addr, uint32_t count);

  public:
    Machine();
    enum class UI { inactive, synced, located, attached, layer, enabled, timer, started };
    Runtime::EventState event{};
    UI ui = UI::inactive;
    bool lowFree = false;
    std::string applicationFork;
    void setApplication(const Files &files, std::string path);
    void toolbox(Runtime::NewPtr allocate, Runtime::InitManager initManager, int pid, bool trace);
    cpu::GuestMemory mem;
    std::unique_ptr<cpu::Core> core;
    uint32_t heap = 0, brk = 0;
    std::string fault;
    int trap = -1;

    std::string load(const Files &files, const std::string &program, const Args &argv, const Args &env);
    std::unique_ptr<Machine> fork() const;
    bool resize(uint32_t end);
    bool valid(uint32_t addr, uint32_t count) const;
    uint32_t arg(unsigned index) const;
    void result(int32_t value, int32_t second = 0);
    void run();
};
} // namespace aux68k
