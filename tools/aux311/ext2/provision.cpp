// Private Q800 developer image. No guest path is ever opened by the host.
#include "ufs.h"
#include "ext2_device.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace aux68k;
namespace
{
struct Output
{
    int fd;
    ssize_t pread(void *p, size_t n, uint64_t off) { return ::pread(fd, p, n, off); }
    ssize_t pwrite(const void *p, size_t n, uint64_t off) { return ::pwrite(fd, p, n, off); }
};

Ufs source;
std::map<uint32_t, std::string> files;
std::set<uint32_t> dirs;
size_t links, aliases;
uint64_t copied;

void check(int rc, const std::string &path)
{
    if (rc) { fprintf(stderr, "%s failed (%d)\n", path.c_str(), rc); std::exit(1); }
}

void synthetic(const char *path, const std::string &bytes)
{
    ext4_file file{};
    check(ext4_fopen(&file, path, "wb"), path);
    size_t n = 0;
    check(ext4_fwrite(&file, bytes.data(), bytes.size(), &n), path);
    check(n != bytes.size() || ext4_fclose(&file), path);
}

void copy(const std::string &path)
{
    auto node = source.lookup(path);
    auto name = path.c_str();
    if (node.kind == Ufs::directory)
    {
        check(!dirs.insert(node.number).second, path);
        check(ext4_dir_mk(name), path);
        auto entries = source.entries(node);
        check(!entries, path);
        // Recursive lookups may evict the UFS directory cache.
        auto children = *entries;
        for (auto &[leaf, number] : children)
            if (leaf != "." && leaf != "..") copy(path + "/" + leaf);
    }
    else if (node.kind == Ufs::link)
    {
        check(!node.size || node.size > 1024, path);
        std::string target(node.size, 0);
        check(!source.read(node, 0, target.data(), target.size()) || target.find('\0') != target.npos, path);
        check(ext4_fsymlink(target.c_str(), name), path);
        ++links;
    }
    else if (node.kind == Ufs::regular)
    {
        auto [it, inserted] = files.emplace(node.number, path);
        if (!inserted)
        {
            check(ext4_flink(it->second.c_str(), name), path);
            ++aliases;
            return;
        }
        ext4_file out{};
        check(ext4_fopen(&out, name, "wb"), path);
        for (uint32_t at = 0; at < node.size;)
        {
            char buf[65536];
            uint32_t len = std::min<uint32_t>(sizeof buf, node.size - at);
            check(!source.read(node, at, buf, len), path);
            size_t n = 0;
            check(ext4_fwrite(&out, buf, len, &n), path);
            check(n != len, path);
            at += len;
            copied += len;
        }
        check(ext4_fclose(&out), path);
    }
    else if (node.kind == Ufs::special) return;
    else check(1, path);
    check(ext4_mode_set(name, node.mode & 07777), path);
    check(ext4_mtime_set(name, node.mtime), path);
}
}

int main(int argc, char **argv)
{
    if (argc != 3 || !source.open(argv[1])) return 1;
    // The wrapper supplies a newly formatted, disposable filesystem.
    Output out{::open(argv[2], O_RDWR | O_NOFOLLOW)};
    struct stat st{}, input{};
    Ext2Device<Output> disk;
    check(out.fd < 0 || fstat(out.fd, &st) || !S_ISREG(st.st_mode) || stat(argv[1], &input) ||
          (input.st_dev == st.st_dev && input.st_ino == st.st_ino) || !disk.mount(&out, st.st_size), "mount");
    for (auto path : {"/usr", "/mac", "/etc", "/tmp", "/dev", "/var", "/.aux-open"}) check(ext4_dir_mk(path), path);
    for (auto path : {"/bin", "/shlib", "/lib", "/usr/bin", "/usr/lib", "/usr/include",
                      "/usr/local", "/mac/bin", "/mac/lib", "/etc/RELEASE_ID"})
        copy(path);
    // ls looks these up even in numeric mode. Never copy real accounts.
    synthetic("/etc/passwd", "root:*:0:0:root:/:/bin/sh\n");
    synthetic("/etc/group", "root:*:0:root\n");
    check(!disk.unmount() || fsync(out.fd) || close(out.fd), "finish");
    printf("%zu files, %zu directories, %zu symlinks, %zu hard links, %llu bytes\n",
           files.size(), dirs.size(), links, aliases, (unsigned long long)copied);
}
