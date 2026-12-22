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
constexpr uint64_t seed = 14695981039346656037ULL;
uint64_t checksum(uint64_t value, std::string_view bytes)
{
    for (unsigned char b : bytes) value = (value ^ b) * 1099511628211ULL;
    return value;
}

std::string word(uint64_t value)
{
    std::string out(8, 0);
    for (auto &c : out) { c = char(value); value >>= 8; }
    return out;
}

// Never allocate based on the size of the snapshot. Read paths and
// individual blocks only after checking the bytes left before the trailer.
struct Snapshot
{
    std::ifstream &in;
    uint64_t left, hash = seed;

    bool read(char *out, size_t n)
    {
        if (n > left || !in.read(out, n)) return false;
        hash = checksum(hash, {out, n});
        left -= n;
        return true;
    }
    bool number(uint64_t &value)
    {
        char bytes[8];
        if (!read(bytes, 8)) return false;
        value = 0;
        for (int i = 7; i >= 0; --i) value = value * 256 + uint8_t(bytes[i]);
        return true;
    }
    bool take(std::string &out, size_t max)
    {
        uint64_t n;
        if (!number(n) || n > max || n > left) return false;
        out.resize(n);
        return read(out.data(), n);
    }
};
} // namespace

bool RegularFile::truncate()
{
    uint32_t now = std::time(nullptr);
    if (volume)
    {
        if (!volume->truncate(original.number, now)) return false;
        mtime = now;
        size = 0;
        return true;
    }
    *used -= blocks.size();
    blocks.clear();
    original = {};
    mtime = std::time(nullptr);
    size = 0;
    return true;
}

bool RegularFile::read(uint32_t pos, char *out, size_t count) const
{
    if (pos > size || count > size - pos) return false;
    if (volume) return volume->read(original.number, pos, out, count);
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
    if (volume)
    {
        uint32_t now = std::time(nullptr);
        int n = volume->write(original.number, pos, in, count, now);
        if (n > 0) { size = std::max(size, pos + uint32_t(n)); mtime = now; }
        return n;
    }
    int done = 0;
    while (count)
    {
        auto index = pos / block, start = index * block;
        auto n = std::min<size_t>(count, block - pos % block);
        auto it = blocks.find(index);
        if (it == blocks.end())
        {
            if (*used >= maxBlocks()) return done ? done : -28;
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
    if (image.ends_with(".ext2"))
    {
#ifdef EXECUTOR_AUX_EXT2
        volume = mountExt2(image, changes);
        return volume ? "" : "cannot mount A/UX ext2 volume and overlay";
#else
        return "ext2 needs a build with EXECUTOR_LWEXT4";
#endif
    }
    base = std::make_unique<Ufs>();
    if (!base->open(image)) return "cannot read A/UX Root&Usr UFS1 volume";
    overlay = changes;
    std::error_code ec;
    if (overlay.empty() || image == overlay) return "invalid overlay path";
    if (!std::filesystem::exists(overlay, ec) && !ec) return {};
    std::ifstream in(overlay, std::ios::binary | std::ios::ate);
    std::streamoff length = in.tellg();
    if (!in || length < 24 || !in.seekg(0)) return "unreadable or invalid A/UX overlay";
    Snapshot input{in, uint64_t(length - 8)};
    const char *invalid = "corrupt A/UX overlay";
    std::string magic(8, 0);
    uint64_t identity;
    if (!input.read(magic.data(), 8) || !input.number(identity)) return invalid;
    bool legacy = magic == "AUXTREE1";
    if ((!legacy && magic != "AUXTREE2") || identity != base->identity())
        return "overlay version or UFS volume mismatch";
    directories.clear();
    while (input.left)
    {
        char kind;
        std::string path;
        if (!input.read(&kind, 1) || !input.take(path, 1024) || path.empty() || path.front() != '/' ||
            path.find('\0') != path.npos || path.find("//") != path.npos ||
            (path.size() > 1 && path.back() == '/') || (path + "/").find("/./") != path.npos ||
            (path + "/").find("/../") != path.npos) return invalid;
        if (kind == 'D')
        {
            if (directories.size() >= maxEntries() || fs.count(path) || !directories.insert(path).second) return invalid;
        }
        else if (kind == 'X')
        {
            if (removed.size() >= maxDeletions() || !removed.insert(path).second) return invalid;
        }
        else if (kind == (legacy ? 'F' : 'B'))
        {
            if (fs.size() >= maxEntries() || directories.count(path) || fs.count(path)) return invalid;
            Ufs::Node node;
            uint64_t inode = 0, size, count;
            if (!legacy && !input.number(inode)) return invalid;
            if (inode)
            {
                node = base->lookup(path);
                if (node.kind != Ufs::regular || node.number != inode) return invalid;
            }
            auto file = std::make_shared<RegularFile>(used, base.get(), node);
            if (legacy)
            {
                std::string data;
                if (!input.take(data, 1 << 20) || file->write(0, data.data(), data.size()) != int(data.size()))
                    return invalid;
            }
            else
            {
                if (!input.number(size) || size > RegularFile::limit || size < node.size ||
                    !input.number(count) || count > (size + Ufs::block - 1) / Ufs::block ||
                    count > input.left / 9 || count > file->maxBlocks() - *used) return invalid;
                file->size = size;
                while (count--)
                {
                    uint64_t index;
                    if (!input.number(index) || !size || index > (size - 1) / Ufs::block ||
                        file->blocks.count(index)) return invalid;
                    size_t n = std::min<uint64_t>(Ufs::block, size - index * Ufs::block);
                    if (input.left < n) return invalid;
                    auto &block = file->blocks[index];
                    ++*used;
                    block.resize(Ufs::block);
                    if (!input.read(block.data(), n)) return invalid;
                }
            }
            fs.emplace(path, file);
        }
        else return invalid;
    }
    std::string trailer(8, 0);
    if (!in.read(trailer.data(), 8) || trailer != word(input.hash)) return invalid;
    for (auto key : {"/", "/tmp", "/dev"})
        if (!directories.count(key) || removed.count(key)) return invalid;
    return {};
}

std::string FileTree::sync()
{
    if (volume) return volume->sync() ? "" : "cannot sync A/UX ext2 volume";
    if (!base || !dirty) return {};
    auto temp = overlay + ".XXXXXX";
    int fd = mkstemp(temp.data());
    if (fd < 0) return "cannot create A/UX overlay temporary file";
    auto out = fdopen(fd, "wb");
    if (!out)
    {
        close(fd);
        std::remove(temp.c_str());
        return "cannot open A/UX overlay temporary file";
    }
    bool ok = true;
    uint64_t hash = seed;
    auto emit = [&](std::string_view bytes) {
        if (!ok) return;
        hash = checksum(hash, bytes);
        ok = fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size();
    };
    emit("AUXTREE2");
    emit(word(base->identity()));
    auto append = [&](const std::string &s) { emit(word(s.size())); emit(s); };
    for (auto &path : directories) { emit("D"); append(path); }
    for (auto &path : removed) { emit("X"); append(path); }
    for (auto &[path, file] : fs)
    {
        emit("B");
        append(path);
        emit(word(file->original.number));
        emit(word(file->size));
        emit(word(file->blocks.size()));
        for (auto &[index, block] : file->blocks)
        {
            emit(word(index));
            emit(std::string_view(block).substr(0, std::min(Ufs::block, file->size - index * Ufs::block)));
        }
    }
    emit(word(hash));
    if (ok) ok = fflush(out) == 0;
#ifndef __EMSCRIPTEN__
    if (ok) ok = fsync(fd) == 0;
#endif
    if (fclose(out) || !ok || std::rename(temp.c_str(), overlay.c_str()))
    {
        std::remove(temp.c_str());
        return "cannot save A/UX overlay";
    }
    dirty = false;
    return {};
}
} // namespace aux68k
