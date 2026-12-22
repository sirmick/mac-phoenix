#pragma once
#include <cstdint>
#include <memory>
#include <iosfwd>
#include <string>
#include <vector>

namespace aux68k
{

class Machine;
struct FileTree;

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
    // Keep the standalone UNIX runtime independent of the full Macintosh UI.
    using Toolbox = bool (*)(Machine &, uint16_t, NewPtr, bool, FileTree &);
    static bool macToolbox(Machine &, uint16_t, NewPtr, bool, FileTree &);
    explicit Runtime(NewPtr allocate = nullptr, Sample sample = nullptr,
                     InitManager initManager = nullptr, Toolbox toolbox = nullptr);
    // When nonempty, advance the job in its own Mac process at event boundaries.
    const std::string &coffName() const;
    ~Runtime();
    // A read-only UFS base and a file-level overlay, both owned by the front end.
    std::string mount(const std::string &image, const std::string &overlay);
    bool mounted() const;
    std::string sync();
    bool importFile(const std::string &path, std::istream &input);
    bool put(const std::string &path, std::string bytes);
    enum class Stdio { Streams, Terminal };
    // Empty error on success. argv[0] names the executable.
    std::string start(const std::vector<std::string> &argv, Stdio stdio = Stdio::Streams);
    // Abandon the job, retaining the imported tools and session files.
    void stop();
    bool input(const std::string &bytes, bool eof = false);
    // Guest slices, shared across every process in this session.
    void run(unsigned rounds, unsigned budget = 128);
    // Can the UNIX worker advance this job without touching the Mac?
    bool runnable() const;
    bool running() const;
    int status() const;
    std::string output(size_t limit = std::string::npos);
    std::string error() const;

  private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace aux68k
