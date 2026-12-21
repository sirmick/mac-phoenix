#include "machine.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <unistd.h>

namespace aux68k
{
namespace
{
// Versioned snapshot of the upper layer. Guest paths are data, never host paths.
uint64_t checksum(std::string_view bytes)
{
    uint64_t value = 14695981039346656037ULL;
    for (unsigned char b : bytes) value = (value ^ b) * 1099511628211ULL;
    return value;
}

std::string word(uint64_t value)
{
    std::string out(8, 0);
    for (auto &c : out) { c = char(value); value >>= 8; }
    return out;
}

bool number(std::string_view &bytes, uint64_t &size)
{
    if (bytes.size() < 8) return false;
    size = 0;
    for (int i = 7; i >= 0; --i) size = size * 256 + uint8_t(bytes[i]);
    bytes.remove_prefix(8);
    return true;
}

bool take(std::string_view &bytes, std::string &out, size_t max)
{
    uint64_t size;
    if (!number(bytes, size) || size > max || size > bytes.size()) return false;
    out.assign(bytes.substr(0, size));
    bytes.remove_prefix(size);
    return true;
}
} // namespace

void RegularFile::truncate()
{
    *used -= blocks.size();
    blocks.clear();
    original = {};
    mtime = std::time(nullptr);
    size = 0;
}

bool RegularFile::read(uint32_t pos, char *out, size_t count) const
{
    if (pos > size || count > size - pos) return false;
    while (count)
    {
        auto n = std::min<size_t>(count, block - pos % block);
        if (auto it = blocks.find(pos / block); it != blocks.end())
            memcpy(out, it->second.data() + pos % block, n);
        else if (pos < original.size)
        {
            n = std::min<size_t>(n, original.size - pos);
            if (!disk->read(original, pos, out, n)) return false;
        }
        else memset(out, 0, n);
        out += n;
        pos += n;
        count -= n;
    }
    return true;
}

int RegularFile::write(uint32_t pos, const char *in, size_t count)
{
    if (pos > limit || count > limit - pos) return -27;
    int done = 0;
    while (count)
    {
        auto index = pos / block, start = index * block;
        auto n = std::min<size_t>(count, block - pos % block);
        auto it = blocks.find(index);
        if (it == blocks.end())
        {
            if (*used >= maxBlocks) return done ? done : -28;
            std::string bytes(block, 0);
            if (n != block && start < original.size &&
                !disk->read(original, start, bytes.data(), std::min(block, original.size - start)))
                return done ? done : -5;
            it = blocks.emplace(index, std::move(bytes)).first;
            ++*used;
        }
        memcpy(it->second.data() + pos % block, in, n);
        mtime = std::time(nullptr);
        pos += n;
        size = std::max(size, pos);
        in += n;
        count -= n;
        done += n;
    }
    return done;
}

std::string FileTree::mount(const std::string &image, const std::string &changes)
{
    base = std::make_unique<Ufs>();
    if (!base->open(image)) return "cannot read A/UX Root&Usr UFS1 volume";
    overlay = changes;
    std::error_code ec;
    if (overlay.empty() || image == overlay) return "invalid overlay path";
    if (!std::filesystem::exists(overlay, ec) && !ec) return {};
    std::ifstream in(overlay, std::ios::binary | std::ios::ate);
    auto size = in.tellg();
    if (!in || size < 24 || size > (140 << 20)) return "unreadable or invalid A/UX overlay";
    std::string data(size_t(size), 0);
    if (!in.seekg(0).read(data.data(), size)) return "short overlay read";
    std::string_view bytes(data.data(), data.size() - 8);
    const char *invalid = "corrupt A/UX overlay";
    if (word(checksum(bytes)) != data.substr(bytes.size())) return invalid;
    bool legacy = bytes.substr(0, 8) == "AUXTREE1";
    if ((!legacy && bytes.substr(0, 8) != "AUXTREE2") || bytes.substr(8, 8) != word(base->identity()))
        return "overlay version or UFS volume mismatch";
    bytes.remove_prefix(16);
    directories.clear();
    while (!bytes.empty())
    {
        char kind = bytes.front();
        bytes.remove_prefix(1);
        std::string path;
        if (!take(bytes, path, 1024) || path.empty() || path.front() != '/' ||
            path.find('\0') != path.npos || path.find("//") != path.npos ||
            (path.size() > 1 && path.back() == '/') || (path + "/").find("/./") != path.npos ||
            (path + "/").find("/../") != path.npos) return invalid;
        if (kind == 'D')
        {
            if (directories.size() >= 128 || fs.count(path) || !directories.insert(path).second) return invalid;
        }
        else if (kind == 'X')
        {
            if (removed.size() >= 4096 || !removed.insert(path).second) return invalid;
        }
        else if (kind == (legacy ? 'F' : 'B'))
        {
            if (fs.size() >= 128 || directories.count(path) || fs.count(path)) return invalid;
            Ufs::Node node;
            uint64_t inode = 0, size, count;
            if (!legacy && !number(bytes, inode)) return invalid;
            if (inode)
            {
                node = base->lookup(path);
                if (node.kind != Ufs::regular || node.number != inode) return invalid;
            }
            auto file = std::make_shared<RegularFile>(used, base.get(), node);
            if (legacy)
            {
                std::string data;
                if (!take(bytes, data, 1 << 20) || file->write(0, data.data(), data.size()) != int(data.size()))
                    return invalid;
            }
            else
            {
                if (!number(bytes, size) || size > RegularFile::limit || size < node.size ||
                    !number(bytes, count) || count > RegularFile::maxBlocks - *used) return invalid;
                file->size = size;
                while (count--)
                {
                    uint64_t index;
                    if (!number(bytes, index) || !size || index > (size - 1) / Ufs::block ||
                        file->blocks.count(index)) return invalid;
                    size_t n = std::min<uint64_t>(Ufs::block, size - index * Ufs::block);
                    if (bytes.size() < n) return invalid;
                    auto &block = file->blocks[index];
                    ++*used;
                    block.assign(bytes.substr(0, n));
                    block.resize(Ufs::block);
                    bytes.remove_prefix(n);
                }
            }
            fs.emplace(path, file);
        }
        else return invalid;
    }
    for (auto key : {"/", "/tmp", "/dev"})
        if (!directories.count(key) || removed.count(key)) return invalid;
    return {};
}

std::string FileTree::sync()
{
    if (!base || !dirty) return {};
    std::string data = "AUXTREE2" + word(base->identity());
    auto append = [&](const std::string &s) { data += word(s.size()); data += s; };
    for (auto &path : directories) { data += 'D'; append(path); }
    for (auto &path : removed) { data += 'X'; append(path); }
    for (auto &[path, file] : fs)
    {
        data += 'B';
        append(path);
        data += word(file->original.number);
        data += word(file->size);
        data += word(file->blocks.size());
        for (auto &[index, block] : file->blocks)
        {
            data += word(index);
            data.append(block, 0, std::min(Ufs::block, file->size - index * Ufs::block));
        }
    }
    data += word(checksum(data));

    auto temp = overlay + ".XXXXXX";
    int fd = mkstemp(temp.data());
    if (fd < 0) return "cannot create A/UX overlay temporary file";
    size_t written = 0;
    while (written < data.size())
    {
        auto n = write(fd, data.data() + written, data.size() - written);
        if (n <= 0) break;
        written += n;
    }
    bool ok = written == data.size();
#ifndef __EMSCRIPTEN__
    if (ok) ok = fsync(fd) == 0;
#endif
    if (close(fd) || !ok || std::rename(temp.c_str(), overlay.c_str()))
    {
        std::remove(temp.c_str());
        return "cannot save A/UX overlay";
    }
    dirty = false;
    return {};
}
} // namespace aux68k
