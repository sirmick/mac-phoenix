#pragma once
#include "ufs.h"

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
    virtual bool touch(uint32_t ino, uint32_t time) = 0;
    virtual bool truncate(uint32_t ino, uint32_t time) = 0;
    virtual int create(const std::string &, bool directory) = 0;
    virtual int remove(const std::string &, bool directory, std::string *hold) = 0;
    virtual int symlink(const std::string &target, const std::string &path) = 0;
    virtual int link(const std::string &from, const std::string &to) = 0;
    virtual int linkCount(uint32_t ino) = 0;
    virtual int rename(const std::string &from, const std::string &to, std::string *hold) = 0;
    virtual bool sync() = 0;
};

std::unique_ptr<WritableVolume> mountExt2(const std::string &image, const std::string &overlay);
}
