#pragma once
#include "ufs.h"
#include <optional>

namespace aux68k
{
// The runtime owns the open descriptions. The volume addresses files by
// inode so unlink, hard links and seeks never depend on the original path.
struct WritableVolume
{
    virtual ~WritableVolume() = default;
    virtual Ufs::Node lookup(const std::string &) = 0;
    virtual bool list(const std::string &, std::set<std::string> &) = 0;
    virtual bool readlink(const std::string &, std::string &) = 0;
    virtual bool read(uint32_t ino, uint32_t pos, char *data, size_t count) = 0;
    virtual int write(uint32_t ino, uint32_t pos, const char *data, size_t count, uint32_t time) = 0;
    virtual bool accessed(uint32_t ino, uint32_t time) = 0;
    virtual bool touch(uint32_t ino, uint32_t mtime, std::optional<uint32_t> atime) = 0;
    virtual bool truncate(uint32_t ino, uint32_t time) = 0;
    virtual int create(const std::string &, bool directory, uint16_t mode) = 0;
    virtual int remove(const std::string &, bool directory, std::string *hold) = 0;
    virtual int symlink(const std::string &target, const std::string &path) = 0;
    virtual int link(const std::string &from, const std::string &to) = 0;
    struct Metadata
    {
        uint16_t mode = 0, links = 1;
        uint32_t uid = 0, gid = 0, atime = 0, mtime = 0, ctime = 0;
    };
    virtual bool metadata(uint32_t ino, Metadata &) = 0;
    // A negative mode leaves permissions alone. 0xffff leaves an ID alone.
    virtual bool setMetadata(uint32_t ino, int mode, uint16_t uid, uint16_t gid) = 0;
    // A successful directory move also changes cwd paths and open listings.
    struct DirectoryMove { uint32_t ino = 0, parent = 0; };
    virtual int rename(const std::string &from, const std::string &to, const Ufs::Node &dst,
                       std::string *hold, DirectoryMove &moved) = 0;
    virtual Space space() const = 0;
    virtual bool sync() = 0;
};

std::unique_ptr<WritableVolume> mountExt2(const std::string &image, const std::string &overlay);
}
