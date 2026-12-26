#include "ext2.h"
#include "overlay.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include "ext2_device.h"
#include <ext4_dir.h>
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
    bool dirty = true, atimeDirty = false;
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

    Space space() const override
    {
        // Allocation updates the in-memory superblock before a checkpoint.
        auto sb = &disk.device.fs->sb;
        return {unit, uint32_t(ext4_sb_get_blocks_cnt(sb)), uint32_t(ext4_sb_get_free_blocks_cnt(sb)),
                ext4_get32(sb, reserved_blocks_count_lo), ext4_get32(sb, inodes_count),
                ext4_get32(sb, free_inodes_count)};
    }

    bool sync() override
    {
        if (!dirty && !atimeDirty) return true;
        // Cache flush alone does not write updated free block/inode counts.
        if (ext4_cache_flush("/") || (dirty && ext4_sb_write(&disk.device, &disk.device.fs->sb))) return false;
#ifdef __EMSCRIPTEN__
        if (Executor::image_io::fsync(fd)) return false;
#else
        if (!transport->sync()) return false;
#endif
        dirty = atimeDirty = false;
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
        // ext4_dir_entry_next hides I/O errors as EOF. A false empty
        // result would let recursive ext4_dir_rm remove open children.
        auto node = lookup(name);
        if (node.kind != Ufs::directory) return false;
        auto fs = disk.device.fs;
        ext4_inode_ref ref{};
        if (ext4_fs_get_inode_ref(fs, node.number, &ref)) return false;
        ext4_dir_iter it{};
        int err = ext4_dir_iterator_init(&it, &ref, 0);
        if (!err)
        {
            while (!err && it.curr)
            {
                auto entry = it.curr;
                if (ext4_dir_en_get_inode(entry))
                {
                    auto length = ext4_dir_en_get_name_len(&fs->sb, entry);
                    std::string leaf(reinterpret_cast<const char *>(entry->name), length);
                    if (leaf != "." && leaf != ".." && !(name == "/" && leaf == ".aux-open"))
                        entries.insert(leaf);
                }
                err = ext4_dir_iterator_next(&it);
            }
            if (ext4_dir_iterator_fini(&it)) err = EIO;
        }
        return !ext4_fs_put_inode_ref(&ref) && !err;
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

    bool accessed(uint32_t ino, uint32_t time) override
    {
        ext4_inode_ref ref{};
        if (ext4_fs_get_inode_ref(disk.device.fs, ino, &ref)) return false;
        if (ext4_inode_get_access_time(ref.inode) != time)
        {
            ext4_inode_set_access_time(ref.inode, time);
            atimeDirty = ref.dirty = true;
        }
        return !ext4_fs_put_inode_ref(&ref);
    }

    bool touch(uint32_t ino, uint32_t time, std::optional<uint32_t> atime) override
    {
        dirty = true;
        ext4_inode_ref ref{};
        if (ext4_fs_get_inode_ref(disk.device.fs, ino, &ref)) return false;
        if (atime)
        {
            ext4_inode_set_access_time(ref.inode, *atime);
            ext4_inode_set_change_inode_time(ref.inode, std::time(nullptr));
        }
        ext4_inode_set_modif_time(ref.inode, time);
        ref.dirty = true;
        return !ext4_fs_put_inode_ref(&ref);
    }

    bool truncate(uint32_t ino, uint32_t time) override
    {
        dirty = true;
        ext4_file f{mp, ino, O_RDWR, 0, 0};
        return !ext4_ftruncate(&f, 0) && touch(ino, time, std::nullopt);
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

    int destinationParent(const std::string &path, Ufs::Node &parent, bool addLink)
    {
        auto split = path.rfind('/');
        parent = lookup(split ? path.substr(0, split) : "/");
        if (parent.kind == Ufs::error) return -5;
        if (parent.kind == Ufs::missing) return -2;
        if (parent.kind != Ufs::directory) return -20;
        if (addLink)
        {
            Metadata info;
            if (!metadata(parent.number, info)) return -5;
            if (info.links >= INT16_MAX) return -31;
        }
        return 0;
    }

    int create(const std::string &path, bool dir, uint16_t mode) override
    {
        if (dir)
        {
            Ufs::Node parent;
            if (int err = destinationParent(path, parent, true)) return err;
        }
        dirty = true;
        ext4_file f{};
        int e = dir ? ext4_dir_mk(path.c_str()) : ext4_fopen(&f, path.c_str(), "wb");
        if (e) return e == ENOSPC ? -28 : -5;
        if (!dir) e = ext4_fclose(&f);
        if (!e) e = ext4_mode_set(path.c_str(), mode);
        if (!e) e = ext4_mtime_set(path.c_str(), std::time(nullptr));
        if (e && remove(path, dir, nullptr))
            std::fprintf(stderr, "A/UX: failed to remove incomplete ext2 creation\n");
        return !e ? 0 : e == ENOSPC ? -28 : -5;
    }

    int symlink(const std::string &target, const std::string &path) override
    {
        // lwext4 uses O_CREAT without O_EXCL and can rewrite an existing link.
        auto dst = lookup(path);
        if (dst.kind == Ufs::error) return -5;
        if (dst.kind != Ufs::missing) return -17;
        dirty = true;
        int err = ext4_fsymlink(target.c_str(), path.c_str());
        // A block-backed target can run out of space after inode creation.
        if (err && lookup(path).kind == Ufs::link && ext4_fremove(path.c_str()))
            std::fprintf(stderr, "A/UX: failed to remove incomplete ext2 symlink\n");
        return !err ? 0 : err == ENOSPC ? -28 : -5;
    }

    bool metadata(uint32_t ino, Metadata &out) override
    {
        ext4_inode_ref ref{};
        auto fs = disk.device.fs;
        if (ext4_fs_get_inode_ref(fs, ino, &ref)) return false;
        out.mode = ext4_inode_get_mode(&fs->sb, ref.inode);
        out.links = ext4_inode_get_links_cnt(ref.inode);
        out.uid = ext4_inode_get_uid(ref.inode);
        out.gid = ext4_inode_get_gid(ref.inode);
        out.atime = ext4_inode_get_access_time(ref.inode);
        out.mtime = ext4_inode_get_modif_time(ref.inode);
        out.ctime = ext4_inode_get_change_inode_time(ref.inode);
        return !ext4_fs_put_inode_ref(&ref);
    }

    bool setMetadata(uint32_t ino, int mode, uint16_t uid, uint16_t gid) override
    {
        ext4_inode_ref ref{};
        auto fs = disk.device.fs;
        if (ext4_fs_get_inode_ref(fs, ino, &ref)) return false;
        if (mode >= 0)
        {
            auto type = ext4_inode_get_mode(&fs->sb, ref.inode) & 0170000;
            ext4_inode_set_mode(&fs->sb, ref.inode, type | (mode & 07777));
        }
        if (uid != UINT16_MAX) ext4_inode_set_uid(ref.inode, uid);
        if (gid != UINT16_MAX) ext4_inode_set_gid(ref.inode, gid);
        ext4_inode_set_change_inode_time(ref.inode, std::time(nullptr));
        dirty = ref.dirty = true;
        return !ext4_fs_put_inode_ref(&ref);
    }

    int link(const std::string &from, const std::string &to) override
    {
        auto src = lookup(from);
        if (src.kind == Ufs::error) return -5;
        if (src.kind == Ufs::missing) return -2;
        if (src.kind == Ufs::directory) return -1;
        if (src.kind != Ufs::regular) return -102;
        auto dst = lookup(to);
        if (dst.kind == Ufs::error) return -5;
        if (dst.kind != Ufs::missing) return -17;
        Metadata info;
        if (!metadata(src.number, info)) return -5;
        if (info.links >= INT16_MAX) return -31; // A/UX LINK_MAX
        dirty = true;
        int err = ext4_flink(from.c_str(), to.c_str());
        return !err ? 0 : err == ENOSPC ? -28 : -5;
    }

    // An empty destination needs a counted link until the original is
    // removed. lwext4's frename skips the increment even if removal fails.
    int moveToEmpty(const std::string &from, const std::string &to)
    {
        dirty = true;
        int err = ext4_flink(from.c_str(), to.c_str());
        if (err) return err == ENOSPC ? -28 : -5;
        if (!ext4_fremove(from.c_str())) return 0;
        if (ext4_fremove(to.c_str()))
            std::fprintf(stderr, "A/UX: failed to roll back ext2 rename link\n");
        return -5;
    }

    int rename(const std::string &from, const std::string &to, const Ufs::Node &dst,
               std::string *hold, DirectoryMove &moved) override
    {
        // Use the exact destination checked for open descriptions.
        auto src = lookup(from);
        if (src.kind == Ufs::error || dst.kind == Ufs::error) return -5;
        if (src.kind == Ufs::missing) return -2;
        if (src.number == dst.number) return 0;
        if (src.kind == Ufs::directory)
        {
            if (from == "/" || from == "/tmp" || from == "/dev") return -16;
            if (to.starts_with(from + "/")) return -22;
            if (dst.kind == Ufs::regular) return -20;
            if (dst.kind == Ufs::directory)
            {
                if (to == "/" || to == "/dev" || to == "/tmp") return -16;
                std::set<std::string> contents;
                if (!list(to, contents)) return -5;
                if (!contents.empty()) return -86;
            }
            else if (dst.kind != Ufs::missing) return -102;
        }
        else if (src.kind != Ufs::regular) return -102;
        else if (dst.kind == Ufs::directory) return -21;
        auto split = to.rfind('/');
        // Only a change of parent adds a net link. Both paths are canonical.
        bool addLink = src.kind == Ufs::directory && dst.kind == Ufs::missing &&
                       from.compare(0, from.rfind('/'), to, 0, split) != 0;
        Ufs::Node parent;
        if (int err = destinationParent(to, parent, addLink)) return err;
        if (src.kind == Ufs::directory && dst.kind == Ufs::missing)
        {
            // lwext4 rewrites .. and adjusts both parents' link counts.
            dirty = true;
            int err = ext4_dir_mv(from.c_str(), to.c_str());
            if (err) return err == ENOSPC ? -28 : -5;
            moved = {src.number, parent.number};
            return 0;
        }
        if (dst.kind == Ufs::missing) return moveToEmpty(from, to);
        if (dst.kind != Ufs::regular && dst.kind != Ufs::directory) return -102;

        // Pin the destination before removing the source entry. The guest
        // cannot run between the two edits. Keep a displaced regular file linked
        // until final close, or reap it immediately if nobody has it open.
        auto fs = disk.device.fs;
        auto slash = from.rfind('/');
        auto oldParent = lookup(slash ? from.substr(0, slash) : "/");
        if (oldParent.kind != Ufs::directory) return -5;
        ext4_inode_ref oldDir{}, newDir{}, victim{};
        // Once the entry is switched, a retry could target a different
        // file. Report cleanup errors separately from the rename result.
        auto release = [](int error) {
            if (error) std::fprintf(stderr, "A/UX: ext2 rename release failed (%d)\n", error);
        };
        if (ext4_fs_get_inode_ref(fs, oldParent.number, &oldDir)) return -5;
        int err = ext4_fs_get_inode_ref(fs, parent.number, &newDir);
        ext4_dir_search_result entry{};
        if (!err) err = ext4_dir_find_entry(&entry, &newDir, to.c_str() + split + 1, to.size() - split - 1);
        if (!err) err = ext4_fs_get_inode_ref(fs, dst.number, &victim);

        std::string saved;
        ext4_inode_ref source{};
        ext4_dir_search_result up{};
        bool dir = dst.kind == Ufs::directory;
        if (!err && dir)
        {
            if (ext4_inode_get_links_cnt(victim.inode) != 2) err = EIO;
            if (!err && oldParent.number != parent.number)
            {
                err = ext4_fs_get_inode_ref(fs, src.number, &source);
                if (!err) err = ext4_dir_find_entry(&up, &source, "..", 2);
            }
        }
        else if (!err && ext4_inode_get_links_cnt(victim.inode) == 1)
        {
            dirty = true;
            saved = "/.aux-open/" + std::to_string(dst.number);
            err = ext4_flink(to.c_str(), saved.c_str());
            if (err) saved.clear();
        }
        if (!err)
        {
            dirty = true;
            err = ext4_dir_remove_entry(&oldDir, from.c_str() + slash + 1, from.size() - slash - 1);
        }
        if (!err)
        {
            ext4_dir_en_set_inode(entry.dentry, src.number);
            ext4_bcache_set_dirty(entry.block.buf);
            if (dir)
            {
                // The new parent trades one child for another. Only
                // the old parent loses a link, even when identical.
                ext4_inode_set_links_cnt(oldDir.inode, ext4_inode_get_links_cnt(oldDir.inode) - 1);
                oldDir.dirty = true;
                if (up.dentry)
                {
                    ext4_dir_en_set_inode(up.dentry, parent.number);
                    ext4_bcache_set_dirty(up.block.buf);
                }
                moved = {src.number, parent.number};
                ext4_inode_set_links_cnt(victim.inode, 0);
                ext4_inode_set_del_time(victim.inode, UINT32_MAX);
                int cleanup = ext4_fs_truncate_inode(&victim, 0);
                release(cleanup ? cleanup : ext4_fs_free_inode(&victim));
            }
            else
                ext4_inode_set_links_cnt(victim.inode, ext4_inode_get_links_cnt(victim.inode) - 1);
            victim.dirty = true;
        }

        if (up.dentry) release(ext4_dir_destroy_result(&source, &up));
        if (source.inode) release(ext4_fs_put_inode_ref(&source));
        if (victim.inode) release(ext4_fs_put_inode_ref(&victim));
        if (!saved.empty())
        {
            if (!err && hold) *hold = saved;
            else if (ext4_fremove(saved.c_str()))
                std::fprintf(stderr, "A/UX: rename could not reap %s\n", saved.c_str());
        }
        if (entry.dentry) release(ext4_dir_destroy_result(&newDir, &entry));
        if (newDir.inode) release(ext4_fs_put_inode_ref(&newDir));
        release(ext4_fs_put_inode_ref(&oldDir));
        return !err ? 0 : err == ENOSPC ? -28 : -5;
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
        if (int err = moveToEmpty(path, name)) return err;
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
