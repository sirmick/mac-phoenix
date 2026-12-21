#include "ext2.h"
#include "overlay.h"
#include <algorithm>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include "ext2_device.h"
#include <ext4_fs.h>
#include <ext4_inode.h>
#include <ext4_super.h>

namespace aux68k
{
namespace
{
constexpr uint32_t unit = 4096;

struct Volume final : WritableVolume
{
#ifndef __EMSCRIPTEN__
    using Transport = executor_host::Overlay;
    std::unique_ptr<Transport> transport;
#else
    int fd = -1;
    ssize_t pread(void *data, size_t n, uint64_t off) { return Executor::image_io::pread(fd, data, n, off); }
    ssize_t pwrite(const void *data, size_t n, uint64_t off) { return Executor::image_io::pwrite(fd, data, n, off); }
    using Transport = Volume;
#endif
    Ext2Device<Transport> disk;
    bool dirty = true;
    ext4_mountpoint *mp = nullptr;

    bool open(const std::string &image, const std::string &changes)
    {
#ifdef __EMSCRIPTEN__
        if (image != "/uploads/aux.ext2") return false;
        fd = Executor::image_io::open(image.c_str(), O_RDWR);
        uint64_t bytes;
        bool regular;
        if (fd < 0 || !Executor::image_io::stat(fd, &bytes, &regular) || !regular ||
            !disk.mount(this, bytes)) return false;
#else
        if (image == changes || changes.empty()) return false;
        transport = executor_host::Overlay::open(image, changes, true);
        if (!transport) return false;
        // The overlay includes the ext2 superblock. Catch a sidecar for
        // another image before mounting it over this one's inode tables.
        constexpr auto uuidOffset = 1024 + 104;
        char original[16], saved[16];
        std::ifstream base(image, std::ios::binary);
        if (!base.seekg(uuidOffset).read(original, sizeof original) ||
            transport->pread(saved, sizeof saved, uuidOffset) != sizeof saved ||
            memcmp(original, saved, sizeof original) ||
            !disk.mount(transport.get(), transport->size())) return false;
#endif
        if (disk.device.lg_bsize != unit || disk.device.fs->read_only) return false;
        ext4_dir root{};
        if (ext4_dir_open(&root, "/")) return false;
        mp = root.f.mp;
        ext4_dir_close(&root);
        if (lookup("/tmp").kind != Ufs::directory || lookup("/dev").kind != Ufs::directory ||
            lookup("/.aux-open").kind != Ufs::directory) return false;
        // A previous session can have saved between unlink and final close.
        // Only reap our own inode-numbered links in the reserved directory.
        std::set<std::string> held;
        if (!list("/.aux-open", held)) return false;
        for (const auto &leaf : held)
        {
            auto path = "/.aux-open/" + leaf;
            auto node = lookup(path);
            if (node.kind != Ufs::regular || leaf != std::to_string(node.number)) return false;
            if (ext4_fremove(path.c_str())) return false;
        }
        return true;
    }

    ~Volume() override
    {
        disk.unmount();
#ifdef __EMSCRIPTEN__
        if (fd >= 0) Executor::image_io::close(fd);
#endif
    }

    bool sync() override
    {
        if (!dirty) return true;
        // Cache flush alone does not write updated free block/inode counts.
        if (ext4_cache_flush("/") || ext4_sb_write(&disk.device, &disk.device.fs->sb)) return false;
#ifdef __EMSCRIPTEN__
        if (Executor::image_io::fsync(fd)) return false;
#else
        if (!transport->sync()) return false;
#endif
        dirty = false;
        return true;
    }

    Ufs::Node lookup(const std::string &name) override
    {
        ext4_inode raw{};
        uint32_t number;
        if (name.empty()) return {};
        int err = ext4_raw_inode_fill(name.c_str(), &number, &raw);
        if (err == ENOENT || err == ENOTDIR) return {};
        if (err) return {Ufs::error};
        auto sb = &disk.device.fs->sb;
        auto mode = uint16_t(ext4_inode_get_mode(sb, &raw));
        auto size = ext4_inode_get_size(sb, &raw);
        if (size > UINT32_MAX) return {Ufs::error};
        auto kind = (mode & 0170000) == 0100000 ? Ufs::regular :
                    (mode & 0170000) == 0040000 ? Ufs::directory :
                    (mode & 0170000) == 0120000 ? Ufs::link : Ufs::special;
        return {kind, number, uint32_t(size), mode, ext4_inode_get_modif_time(&raw)};
    }

    bool list(const std::string &name, std::set<std::string> &entries) override
    {
        ext4_dir dir{};
        if (ext4_dir_open(&dir, name.c_str())) return false;
        while (auto entry = ext4_dir_entry_next(&dir))
        {
            std::string leaf(reinterpret_cast<const char *>(entry->name), entry->name_length);
            if (leaf != "." && leaf != ".." && !(name == "/" && leaf == ".aux-open"))
                entries.insert(leaf);
        }
        return !ext4_dir_close(&dir);
    }

    bool readlink(const std::string &path, std::string &target) override
    {
        size_t got = 0;
        return !ext4_readlink(path.c_str(), target.data(), target.size(), &got) && got == target.size();
    }

    bool read(uint32_t ino, uint32_t pos, char *data, size_t count) override
    {
        ext4_file f{mp, ino, O_RDONLY, 0, pos};
        size_t got = 0;
        return !ext4_fread(&f, data, count, &got) && got == count;
    }

    bool touch(uint32_t ino, uint32_t time) override
    {
        dirty = true;
        ext4_inode_ref ref{};
        if (ext4_fs_get_inode_ref(disk.device.fs, ino, &ref)) return false;
        ext4_inode_set_modif_time(ref.inode, time);
        ref.dirty = true;
        return !ext4_fs_put_inode_ref(&ref);
    }

    bool truncate(uint32_t ino, uint32_t time) override
    {
        dirty = true;
        ext4_file f{mp, ino, O_RDWR, 0, 0};
        return !ext4_ftruncate(&f, 0) && touch(ino, time);
    }

    int write(uint32_t ino, uint32_t pos, const char *data, size_t count, uint32_t time) override
    {
        dirty = true;
        ext4_inode_ref ref{};
        auto fs = disk.device.fs;
        if (ext4_fs_get_inode_ref(fs, ino, &ref)) return -5;
        int err = 0, done = 0;
        while (count)
        {
            auto index = pos / unit;
            auto n = std::min<size_t>(count, unit - pos % unit);
            auto size = ext4_inode_get_size(&fs->sb, ref.inode);
            ext4_fsblk_t phys;
            err = ext4_fs_get_inode_dblk_idx(&ref, index, &phys, true);
            if (err) break;
            bool hole = !phys;
            if (hole)
            {
                // lwext4 maps a new block at ceil(i_size/block). Allocate
                // just this hole and restore the logical EOF before release.
                ext4_lblk_t logical;
                ext4_inode_set_size(ref.inode, uint64_t(index) * unit);
                err = ext4_fs_append_inode_dblk(&ref, &phys, &logical);
                ext4_inode_set_size(ref.inode, size);
                if (err) break;
            }
            ext4_block b{};
            err = ext4_block_get(&disk.device, &b, phys);
            if (err) break;
            if (hole) memset(b.data, 0, unit);
            else if (pos > size && size / unit == index)
                memset(b.data + size % unit, 0, pos - size);
            memcpy(b.data + pos % unit, data + done, n);
            ext4_bcache_set_dirty(b.buf);
            err = ext4_block_set(&disk.device, &b);
            if (err) break;
            done += n;
            count -= n;
            pos += n;
            if (pos > size) ext4_inode_set_size(ref.inode, pos);
            ext4_inode_set_modif_time(ref.inode, time);
            ref.dirty = true;
        }
        if (ext4_fs_put_inode_ref(&ref)) return -5;
        return done || !err ? done : err == ENOSPC ? -28 : -5;
    }

    int create(const std::string &path, bool dir) override
    {
        dirty = true;
        ext4_file f{};
        int e = dir ? ext4_dir_mk(path.c_str()) : ext4_fopen(&f, path.c_str(), "wb");
        if (!e && !dir) e = ext4_fclose(&f);
        if (!e) e = ext4_mtime_set(path.c_str(), std::time(nullptr));
        return !e ? 0 : e == ENOSPC ? -28 : -5;
    }

    int remove(const std::string &path, bool dir, std::string *hold) override
    {
        dirty = true;
        if (dir) return ext4_dir_rm(path.c_str()) ? -5 : 0;
        if (!hold) return ext4_fremove(path.c_str()) ? -5 : 0;
        // Last-link removal cannot release an inode with open descriptions.
        ext4_inode raw{};
        uint32_t number;
        if (ext4_raw_inode_fill(path.c_str(), &number, &raw)) return -5;
        if (ext4_inode_get_links_cnt(&raw) > 1) return ext4_fremove(path.c_str()) ? -5 : 0;
        std::string name = "/.aux-open/" + std::to_string(number);
        if (ext4_frename(path.c_str(), name.c_str())) return -5;
        *hold = name;
        return 0;
    }
};
}

std::unique_ptr<WritableVolume> mountExt2(const std::string &image, const std::string &overlay)
{
    auto result = std::make_unique<Volume>();
    if (!result->open(image, overlay)) return {};
    return result;
}
}
