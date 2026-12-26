#pragma once

#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace aux68k
{
// Counts are in the filesystem's own allocation units.
struct Space
{
    uint32_t unit, blocks, free, reserved, files, freeFiles;
};

// Read-only big-endian UFS1 on the A/UX 3.1.1 Root&Usr partition.
// Only the image path comes from the host. Guest names are directory keys.
class Ufs
{
  public:
    enum Kind { missing, directory = 4, regular = 8, link = 10, special, error };
    struct Node
    {
        Kind kind = missing;
        uint32_t number = 0, size = 0;
        uint16_t mode = 0;
        uint32_t mtime = 0;
    };
    using Directory = std::map<std::string, uint32_t>;

    bool space(Space &out);
    bool open(const std::string &image);
    Node lookup(const std::string &path);
    const Directory *entries(Node node);
    static constexpr uint32_t block = 8192;
    bool read(Node node, uint32_t pos, char *out, size_t count);
    uint64_t identity() const { return fingerprint; }
    uint64_t partitionBytes() const { return length; }
    uint64_t inodeCount() const { return uint64_t(groups) * 1920; }

  private:
    std::ifstream disk;
    uint64_t start = 0, length = 0, fingerprint = 0;
    uint32_t groups = 0, dataFragments = 0, summary = 0, minFree = 0;
    std::map<uint32_t, Directory> dirs;
    uint32_t cachedInode = 0, cachedBlock = 0;
    char cache[block];
    bool fetch(uint64_t offset, char *out, size_t count);
    Node inode(uint32_t number, char *out);
    bool indirect(uint32_t &pointer, unsigned slot);
};
} // namespace aux68k
