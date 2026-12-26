#include "ufs.h"
#include <algorithm>
#include <cstring>
#include <string_view>

namespace aux68k
{
namespace
{
constexpr uint32_t fragment = 1024;

uint16_t be16(const char *p)
{
    return (uint16_t(uint8_t(p[0])) << 8) | uint8_t(p[1]);
}

uint32_t be32(const char *p)
{
    return uint32_t(be16(p)) << 16 | be16(p + 2);
}
}

bool Ufs::fetch(uint64_t offset, char *out, size_t count)
{
    if (offset > length || count > length - offset) return false;
    disk.clear();
    return bool(disk.seekg(start + offset).read(out, count));
}

bool Ufs::open(const std::string &image)
{
    disk.open(image, std::ios::binary | std::ios::ate);
    if (!disk || disk.tellg() < 1024) return false;
    length = uint64_t(disk.tellg());
    char sector[512], sb[block];
    for (unsigned i = 1; i <= 64; ++i)
    {
        if (!fetch(i * 512, sector, sizeof sector)) return false;
        if (memcmp(sector, "PM", 2) || memcmp(sector + 16, "UNIX Root&Usr", 13) ||
            memcmp(sector + 48, "Apple_UNIX_SVR2", 16)) continue;
        start = uint64_t(be32(sector + 8)) * 512;
        auto size = uint64_t(be32(sector + 12)) * 512;
        if (start > length || size > length - start) return false;
        length = size;
        if (!fetch(8 * fragment, sb, sizeof sb) || be32(sb + 1372) != 0x11954 ||
            be32(sb + 48) != block || be32(sb + 52) != fragment ||
            be32(sb + 184) != 1920 || be32(sb + 188) != 4096 ||
            be32(sb + 16) != 24 || be32(sb + 20) != 264 ||
            be32(sb + 24) != 16 || be32(sb + 28) != 0xfffffff0) return false;
        groups = be32(sb + 44);
        uint64_t fragments = be32(sb + 36);
        if (!groups || groups != (fragments + 4095) / 4096 || fragments * fragment > length) return false;
        length = fragments * fragment;
        dataFragments = be32(sb + 40);
        minFree = be32(sb + 60);
        summary = be32(sb + 152);
        // Identify the partition and its superblock, including the UFS fsid.
        fingerprint = start ^ length;
        for (unsigned char b : sb) fingerprint = (fingerprint ^ b) * 1099511628211ULL;
        char raw[128];
        auto root = inode(2, raw);
        auto list = entries(root);
        return list && list->count(".") && list->at(".") == 2;
    }
    return false;
}

bool Ufs::space(Space &out)
{
    // The Q800 superblock still has its creation-time free counts.
    // fs_csaddr points to one csum per group, in fragment units.
    if (!dataFragments || dataFragments > length / fragment || !summary || minFree > 100)
        return false;
    uint64_t free = 0, files = 0;
    char buf[block];
    for (uint32_t i = 0; i < groups;)
    {
        auto n = std::min(groups - i, block / 16);
        if (!fetch(uint64_t(summary) * fragment + i * 16, buf, n * 16)) return false;
        for (unsigned j = 0; j < n; ++j)
        {
            auto p = buf + j * 16;
            free += uint64_t(be32(p + 4)) * (block / fragment) + be32(p + 12);
            files += be32(p + 8);
        }
        i += n;
    }
    if (free > dataFragments || files > inodeCount()) return false;
    auto reserved = (uint64_t(dataFragments) * minFree + 99) / 100;
    out = {fragment, dataFragments, uint32_t(free), uint32_t(reserved),
           uint32_t(inodeCount()), uint32_t(files)};
    return true;
}

Ufs::Node Ufs::inode(uint32_t number, char *out)
{
    auto group = number / 1920, index = number % 1920;
    auto base = uint64_t(group) * 4096 + 16 * (group & 15) + 24;
    if (group >= groups || !fetch(base * fragment + index * 128, out, 128))
        return {error};
    auto mode = be16(out);
    Kind kind = special;
    switch (mode >> 12)
    {
        case 4: kind = directory; break;
        case 8: kind = regular; break;
        case 10: kind = link; break;
    }
    return {kind, number, be32(out + 12), mode, be32(out + 24)};
}

bool Ufs::read(Node node, uint32_t pos, char *out, size_t count)
{
    if (pos > node.size || count > node.size - pos) return false;
    while (count)
    {
        auto index = pos / block;
        if (cachedInode != node.number || cachedBlock != index)
        {
            char raw[128];
            if (inode(node.number, raw).kind != node.kind) return false;
            uint32_t pointer;
            if (index < 12) pointer = be32(raw + 40 + 4 * index);
            else
            {
                // The guest's signed 32-bit file offsets fit in two levels.
                constexpr unsigned perBlock = block / 4;
                auto slot = index - 12;
                if (slot < perBlock) pointer = be32(raw + 88);
                else
                {
                    slot -= perBlock;
                    pointer = be32(raw + 92);
                    if (!indirect(pointer, slot / perBlock)) return false;
                    slot %= perBlock;
                }
                if (!indirect(pointer, slot)) return false;
            }
            cachedInode = 0;
            auto bytes = std::min(block, node.size - index * block);
            if (!pointer) memset(cache, 0, bytes);
            else if (!fetch(uint64_t(pointer) * fragment, cache, bytes)) return false;
            cachedBlock = index;
            cachedInode = node.number;
        }
        auto n = std::min<size_t>(count, block - pos % block);
        memcpy(out, cache + pos % block, n);
        pos += n;
        out += n;
        count -= n;
    }
    return true;
}

bool Ufs::indirect(uint32_t &pointer, unsigned slot)
{
    if (!pointer) return true; // a hole at any level
    char entry[4];
    if (!fetch(uint64_t(pointer) * fragment + 4 * slot, entry, sizeof entry)) return false;
    pointer = be32(entry);
    return true;
}

const Ufs::Directory *Ufs::entries(Node node)
{
    if (node.kind != directory) return nullptr;
    if (auto it = dirs.find(node.number); it != dirs.end()) return &it->second;
    if (node.size > (1 << 20)) return nullptr; // bound directory metadata
    std::string data(node.size, 0);
    if (!read(node, 0, data.data(), node.size)) return nullptr;
    Directory result;
    for (size_t pos = 0; pos < data.size();)
    {
        if (data.size() - pos < 8) return nullptr;
        auto p = data.data() + pos;
        auto number = be32(p);
        auto len = be16(p + 4), n = be16(p + 6);
        if (len < 8 || len % 4 || len > data.size() - pos || len > 512 - (pos % 512)) return nullptr;
        if (number)
        {
            if (!n || n > 255 || 8 + n >= len || number / 1920 >= groups ||
                memchr(p + 8, 0, n) || memchr(p + 8, '/', n)) return nullptr;
            if (!result.emplace(std::string(p + 8, n), number).second) return nullptr;
        }
        pos += len;
    }
    if (dirs.size() >= 128) dirs.clear();
    return &dirs.emplace(node.number, std::move(result)).first->second;
}

Ufs::Node Ufs::lookup(const std::string &path)
{
    char raw[128];
    if (path.empty() || path.front() != '/') return {};
    Node node = inode(2, raw);
    for (size_t pos = 1; pos < path.size();)
    {
        if (node.kind != directory) return {error};
        auto list = entries(node);
        if (!list) return {error};
        auto end = path.find('/', pos);
        auto it = list->find(path.substr(pos, end - pos));
        if (it == list->end()) return {};
        node = inode(it->second, raw);
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return node;
}

} // namespace aux68k
