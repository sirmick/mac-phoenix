// Exercise upstream ext2 semantics without guest workarounds. Use a disposable
// image and a fresh XOVL. Never let image_io fall back to a writable base.
#include "overlay.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <ext4.h>

namespace io = Executor::image_io;
using executor_host::Overlay;
constexpr unsigned block = Overlay::BLOCK;
static int fd = -1;
static ext4_blockdev_iface iface{};
static ext4_blockdev device{};
static uint8_t scratch[block];
#ifndef __EMSCRIPTEN__
static Overlay *overlay;
#endif

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAILED %s\n", #expr); std::exit(1); } } while (0)
#define OK(expr) do { int e = (expr); if (e) { std::fprintf(stderr, "%s returned %d\n", #expr, e); std::exit(1); } } while (0)

static void mountDisk()
{
#ifdef __EMSCRIPTEN__
    fd = io::open("/images/probe", O_RDWR);
    CHECK(fd >= 0);
#else
    // Synthetic name. Open failure stops the test inside the opener.
    fd = io::open("probe", O_RDWR);
    CHECK(io::is_virtual(fd));
#endif
    uint64_t size;
    bool regular;
    CHECK(io::stat(fd, &size, &regular) && regular && size && size % block == 0);
    iface = {};
    iface.ph_bsize = block;
    iface.ph_bcnt = size / block;
    iface.ph_bbuf = scratch;
    iface.open = iface.close = [](ext4_blockdev *) { return 0; };
    iface.bread = [](ext4_blockdev *, void *p, uint64_t start, uint32_t n) {
        size_t len = size_t(n) * block;
        return io::pread(fd, p, len, start * block) == ssize_t(len) ? 0 : EIO;
    };
    iface.bwrite = [](ext4_blockdev *, const void *p, uint64_t start, uint32_t n) {
        size_t len = size_t(n) * block;
        return io::pwrite(fd, p, len, start * block) == ssize_t(len) ? 0 : EIO;
    };
    device = {};
    device.bdif = &iface;
    device.part_size = size;
    OK(ext4_device_register(&device, "probe"));
    OK(ext4_mount("probe", "/", false));
}

static void syncDisk()
{
    OK(ext4_cache_flush("/"));
    OK(io::fsync(fd));
}

static void unmountDisk(const char *copy = nullptr)
{
    OK(ext4_umount("/"));
    OK(ext4_device_unregister("probe"));
    OK(io::fsync(fd));
    if (copy)
    {
        // Produce a new, merged image for an independent e2fsck.
        auto out = std::fopen(copy, "wbx");
        CHECK(out);
        for (uint64_t at = 0; at < device.part_size; at += block)
        {
            CHECK(io::pread(fd, scratch, block, at) == block);
            CHECK(std::fwrite(scratch, 1, block, out) == block);
        }
        OK(std::fclose(out));
    }
    OK(io::close(fd));
}

static void put(const char *name, const std::string &data)
{
    ext4_file f;
    OK(ext4_fopen(&f, name, "wb"));
    size_t n;
    OK(ext4_fwrite(&f, data.data(), data.size(), &n));
    CHECK(n == data.size());
    OK(ext4_fclose(&f));
}

static std::string get(const char *name)
{
    ext4_file f;
    OK(ext4_fopen(&f, name, "rb"));
    std::string data(f.fsize, 0);
    size_t n;
    OK(ext4_fread(&f, data.data(), data.size(), &n));
    CHECK(n == data.size());
    OK(ext4_fclose(&f));
    return data;
}

static uint32_t inode(const char *path)
{
    uint32_t number;
    ext4_inode raw{};
    OK(ext4_raw_inode_fill(path, &number, &raw));
    return number;
}

int main(int argc, char **argv)
{
#ifndef __EMSCRIPTEN__
    CHECK(argc == 3 || argc == 4);
    struct stat st;
    CHECK(::stat(argv[2], &st) == -1 && errno == ENOENT);
    io::set_opener([&](const std::string &, bool writable) {
        auto file = Overlay::open(argv[1], argv[2], writable);
        CHECK(file);
        overlay = file.get();
        return file;
    });
#endif
    mountDisk();
    OK(ext4_dir_mk("/src"));
    put("/src/main.c", "42");
    put("/src/Main.c", "case");
    put("/src/%main.c", std::string("fork\0data", 9));
    OK(ext4_flink("/src/main.c", "/src/hard"));
    OK(ext4_fsymlink("main.c", "/src/link"));
    OK(ext4_mode_set("/src/main.c", 0640));
    auto id = inode("/src/main.c");
    put("/object", std::string(6 * 1024 * 1024, 'x'));
    OK(ext4_frename("/object", "/binary"));
    syncDisk();
#ifndef __EMSCRIPTEN__
    CHECK(!::stat(argv[2], &st));
    auto before = st.st_size;
#endif
    ext4_file f;
    OK(ext4_fopen(&f, "/src/main.c", "r+"));
    OK(ext4_fseek(&f, 1, SEEK_SET));
    size_t n;
    OK(ext4_fwrite(&f, "3", 1, &n));
    CHECK(n == 1);
    OK(ext4_fclose(&f));
    OK(ext4_mtime_set("/src/main.c", 1234567890));
    syncDisk();
#ifndef __EMSCRIPTEN__
    CHECK(!::stat(argv[2], &st));
    printf("XOVL initial %lld bytes, one-byte edit + mtime %lld bytes, %zu blocks total\n",
           (long long)before, (long long)(st.st_size - before), overlay->blocks());
    CHECK(st.st_size > before && st.st_size - before < 64 * 1024);
#endif
    unmountDisk();

    mountDisk();
    CHECK(inode("/src/main.c") == id && inode("/src/hard") == id);
    CHECK(get("/src/hard") == "43" && get("/src/Main.c") == "case");
    CHECK(get("/src/%main.c") == std::string("fork\0data", 9));
    CHECK(get("/binary") == std::string(6 * 1024 * 1024, 'x'));
    uint32_t mode, mtime;
    OK(ext4_mode_get("/src/main.c", &mode));
    OK(ext4_mtime_get("/src/hard", &mtime));
    CHECK((mode & 07777) == 0640 && mtime == 1234567890);
    char buf[32] = {};
    OK(ext4_readlink("/src/link", buf, sizeof buf, &n));
    CHECK(std::string(buf, n) == "main.c");
    puts("PASS remount, links, mode, mtime, case, companion bytes and rename to unused name");

    put("/new", "new");
    put("/dest", "old");
    int rename = ext4_frename("/new", "/dest");
    bool replaced = !rename && get("/dest") == "new";
    printf("rename over existing destination: %s (rc %d)\n", replaced ? "PASS" : "FAIL", rename);

    put("/temp", "old");
    OK(ext4_fopen(&f, "/temp", "rb"));
    OK(ext4_fremove("/temp"));
    put("/temp", "new");
    n = 0;
    int read = ext4_fread(&f, buf, 3, &n);
    bool kept = !read && std::string(buf, n) == "old";
    printf("open-unlink-recreate: %s (old inode %u, new inode %u, read rc %d, data %.*s)\n",
           kept ? "PASS" : "FAIL", f.inode, inode("/temp"), read, int(n), buf);
    OK(ext4_fclose(&f));
    OK(ext4_fopen(&f, "/sparse", "w+"));
    int seek = ext4_fseek(&f, 1024 * 1024, SEEK_SET);
    printf("seek past EOF: %s (rc %d)\n", seek ? "FAIL" : "PASS", seek);
    OK(ext4_fclose(&f));
    unmountDisk(argc == 4 ? argv[3] : nullptr);
    return kept && replaced && !seek ? 0 : 2;
}
