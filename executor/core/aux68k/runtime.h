#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aux68k
{

// One isolated session. Guest paths refer only to files supplied here.
class Runtime
{
  public:
    // ROMlib supplies a bounded Macintosh allocation. No guest addresses
    // are converted to host pointers by the UNIX runtime.
    using NewPtr = std::shared_ptr<uint8_t> (*)(uint32_t size);
    struct EventState
    {
        uint32_t ticks;
        int16_t v, h;
        uint16_t modifiers;
    };
    using Sample = EventState (*)();
    static constexpr unsigned qdSize = 206;
    static constexpr unsigned portSize = 108;
    // Value snapshots only. No ROMlib address crosses into UNIX memory.
    using InitManager = bool (*)(uint16_t op, uint8_t (&data)[qdSize]);
    explicit Runtime(NewPtr allocate = nullptr, Sample sample = nullptr, InitManager initManager = nullptr);
    // When nonempty, advance the job in its own Mac process at event boundaries.
    const std::string &coffName() const;
    ~Runtime();
    bool put(const std::string &path, std::string bytes);
    // Empty error on success. argv[0] names the executable.
    std::string start(const std::vector<std::string> &argv);
    // Abandon the job, retaining the imported tools and session files.
    void stop();
    bool input(const std::string &bytes, bool eof = false);
    void run(unsigned rounds);
    bool running() const;
    int status() const;
    std::string output(size_t limit = std::string::npos);
    std::string error() const;

  private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace aux68k
