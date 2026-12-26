// Tiny big-endian COFF images. No System, Apple binaries, guest compiler or ROM.
#include "../core/aux68k/runtime.h"
#include "../core/aux68k/worker.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <filesystem>
#include <fstream>
#ifdef EXECUTOR_TEST_EXT2
#include <cerrno>
#include <string_view>
#include "../core/aux68k/ext2.h"
#include "overlay.h"
#include <ext4.h>
#include <ext4_dir.h>
#include <ext4_fs.h>
#include <ext4_inode.h>
#endif

namespace
{
using aux68k::Runtime;

void put(std::string &s, size_t offset, unsigned value, int bytes = 4)
{
    while (bytes)
    {
        s[offset + --bytes] = value;
        value >>= 8;
    }
}

std::string program(std::initializer_list<unsigned> words)
{
    std::string file(88, 0);
    put(file, 0, 0x150, 2);
    put(file, 2, 1, 2);
    put(file, 16, 28, 2);
    put(file, 18, 0x203, 2);
    put(file, 20, 0x10b, 2);
    put(file, 24, words.size() * 2);
    put(file, 36, 0xa8);
    put(file, 40, 0xa8);
    file.replace(48, 5, ".text");
    put(file, 56, 0xa8);
    put(file, 60, 0xa8);
    put(file, 64, words.size() * 2);
    put(file, 68, 88);
    put(file, 84, 0x20);
    for (unsigned w : words)
    {
        file.push_back(w >> 8);
        file.push_back(w);
    }
    return file;
}

// A single A/UX cylinder group, root inode 2, one COFF program and an alias.
std::string ufsFixture()
{
    constexpr unsigned base = 4096, sb = base + 8192;
    std::string image(base + 280 * 1024, 0);
    image.replace(512, 2, "PM");
    put(image, 516, 1);
    put(image, 520, base / 512);
    put(image, 524, 560);
    image.replace(528, 13, "UNIX Root&Usr");
    image.replace(560, 15, "Apple_UNIX_SVR2");
    put(image, sb + 16, 24);
    put(image, sb + 20, 264);
    put(image, sb + 24, 16);
    put(image, sb + 28, 0xfffffff0);
    put(image, sb + 36, 280);
    put(image, sb + 40, 16); // usable fragments
    put(image, sb + 44, 1);
    put(image, sb + 60, 5); // reserved percentage
    put(image, sb + 152, 264);
    put(image, base + 264 * 1024 + 4, 1); // one free block
    put(image, base + 264 * 1024 + 8, 1915); // free inodes
    put(image, base + 264 * 1024 + 12, 3); // plus three fragments
    put(image, sb + 48, 8192);
    put(image, sb + 52, 1024);
    put(image, sb + 184, 1920);
    put(image, sb + 188, 4096);
    put(image, sb + 1372, 0x11954);
    auto inode = [&](unsigned n, unsigned mode, const std::string &data) {
        unsigned at = base + 24 * 1024 + n * 128, block = 264 + n;
        put(image, at, mode, 2);
        put(image, at + 12, data.size());
        put(image, at + 24, 0x12345678); // UFS1 modification time
        put(image, at + 40, block);
        image.replace(base + block * 1024, data.size(), data);
    };
    std::string dir(512, 0);
    auto entry = [&](unsigned offset, unsigned n, unsigned len, const std::string &name) {
        put(dir, offset, n);
        put(dir, offset + 4, len, 2);
        put(dir, offset + 6, name.size(), 2);
        dir.replace(offset + 8, name.size(), name);
    };
    entry(0, 2, 12, ".");
    entry(12, 2, 12, "..");
    entry(24, 3, 12, "old");
    entry(36, 4, 476, "alias");
    inode(2, 0040755, dir);
    inode(3, 0100755, program({0x4878, 42, 0x42a7, 0x7001, 0x4e40}));
    inode(4, 0120777, "old");
    return image;
}

#ifdef EXECUTOR_TEST_EXT2
static void checkExt2Fork(const char *image, const std::string &changes);

#ifdef AUX_EXT2_FAULTS
static ext4_blockdev *registeredDevice;
extern "C" int __real_ext4_device_register(ext4_blockdev *, const char *);
extern "C" int __wrap_ext4_device_register(ext4_blockdev *device, const char *name)
{
    registeredDevice = device;
    return __real_ext4_device_register(device, name);
}

static struct
{
    int nth = 0;
    bool armed = false, fired = false;
    int walk = 0;
} fault;

extern "C" int __real_ext4_raw_inode_fill(const char *, uint32_t *, ext4_inode *);
extern "C" int __wrap_ext4_raw_inode_fill(const char *path, uint32_t *ino, ext4_inode *raw)
{
    if (fault.nth || fault.walk)
    {
        std::string_view name(path);
        if (name == "/tmp/arm") fault.armed = true;
        if (name == "/tmp/off") fault.armed = false;
        if (fault.nth && fault.armed && name == "/tmp/selected" && !--fault.nth)
        {
            fault.fired = true;
            return EIO;
        }
    }
    return __real_ext4_raw_inode_fill(path, ino, raw);
}

extern "C" int __real_ext4_dir_iterator_init(ext4_dir_iter *, ext4_inode_ref *, uint64_t);
extern "C" int __wrap_ext4_dir_iterator_init(ext4_dir_iter *it, ext4_inode_ref *ref, uint64_t pos)
{
    if (fault.armed && fault.walk == -1)
    {
        fault.walk = 0;
        fault.fired = true;
        return EIO;
    }
    return __real_ext4_dir_iterator_init(it, ref, pos);
}

extern "C" int __real_ext4_dir_iterator_next(ext4_dir_iter *);
extern "C" int __wrap_ext4_dir_iterator_next(ext4_dir_iter *it)
{
    if (fault.armed && fault.walk > 0 && !--fault.walk)
    {
        fault.fired = true;
        it->curr = nullptr; // lwext4 clears curr on a failed seek.
        return EIO;
    }
    return __real_ext4_dir_iterator_next(it);
}
#endif

// A fresh native runtime per command, sharing only persisted block changes.
TEST(Aux68k, Ext2DeveloperImage)
{
    const char *image = std::getenv("EXECUTOR_AUX_EXT2_IMAGE");
    if (!image) GTEST_SKIP() << "Set EXECUTOR_AUX_EXT2_IMAGE to a private .ext2 developer image";
    namespace fs = std::filesystem;
    auto dir = fs::temp_directory_path() / ("aux-ext2-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(fs::create_directory(dir));
    auto changes = (dir / "disk.overlay").string();
    auto shell = [&](const std::string &cmd, const std::string &expected, const char *probe = nullptr) {
        Runtime r;
        ASSERT_EQ("", r.mount(image, changes));
        if (probe)
        {
            ASSERT_TRUE(r.put("/tmp/probe.c", probe));
        }
        ASSERT_EQ("", r.start({"/bin/sh", "-c", "cd /tmp || exit 1; " + cmd}));
        r.input("", true);
        std::string out;
        for (int i = 0; i < 1000 && r.runnable(); ++i)
        {
            r.run(256, 1024);
            out += r.output();
        }
        ASSERT_EQ(0, r.status()) << cmd << " " << r.error() << out;
        EXPECT_NE(out.npos, out.find(expected)) << cmd << " " << out;
        // Inspect the live mount before its next startup can reap leaks.
        ext4_dir held{};
        ASSERT_EQ(0, ext4_dir_open(&held, "/.aux-open"));
        while (auto entry = ext4_dir_entry_next(&held))
        {
            std::string name(reinterpret_cast<const char *>(entry->name), entry->name_length);
            EXPECT_TRUE(name == "." || name == "..") << name;
        }
        ASSERT_EQ(0, ext4_dir_close(&held));
        ASSERT_EQ("", r.sync());
        auto saved = fs::file_size(changes);
        ASSERT_EQ("", r.sync());
        EXPECT_EQ(saved, fs::file_size(changes));
    };
#ifdef AUX_EXT2_FAULTS
    // Force the real write-through flush through a read-only native overlay.
    // Take both snapshots before unmount, which itself tries dirty buffers.
    {
        auto save = (dir / "fault.overlay").string();
        registeredDevice = nullptr;
        auto volume = aux68k::mountExt2(image, save);
        ASSERT_TRUE(volume);
        auto ino = volume->lookup("/bin/sh").number;
        ASSERT_NE(0u, ino);
        ASSERT_TRUE(volume->accessed(ino, 111));
        ASSERT_TRUE(volume->sync());
        auto readonly = executor_host::Overlay::open(image, save, false);
        ASSERT_TRUE(readonly);
        ASSERT_TRUE(registeredDevice);
        auto &io = *registeredDevice->bdif;
        auto writes = io.bwrite_ctr;
        auto original = io.p_user;
        io.p_user = readonly.get();
        EXPECT_TRUE(volume->accessed(ino, 333));
        EXPECT_EQ(writes + 1, io.bwrite_ctr);
        EXPECT_FALSE(volume->sync());
        EXPECT_FALSE(volume->sync());
        io.p_user = original;
        EXPECT_EQ(writes + 3, io.bwrite_ctr);
        ASSERT_TRUE(fs::copy_file(save, dir / "failed"));
        ASSERT_TRUE(volume->sync());
        auto saved = fs::file_size(save);
        ASSERT_TRUE(volume->sync());
        EXPECT_EQ(saved, fs::file_size(save));
        ASSERT_TRUE(fs::copy_file(save, dir / "retried"));
        volume.reset();
        for (auto [name, expected] : {std::pair{"failed", 111u}, std::pair{"retried", 333u}})
        {
            auto snapshot = aux68k::mountExt2(image, (dir / name).string());
            ASSERT_TRUE(snapshot);
            aux68k::WritableVolume::Metadata m;
            ASSERT_TRUE(snapshot->metadata(ino, m));
            EXPECT_EQ(expected, m.atime) << name;
        }
    }
#endif
    // Use fixed seconds to test write suppression without racing the clock.
    {
        auto volume = aux68k::mountExt2(image, changes);
        ASSERT_TRUE(volume);
        auto ino = volume->lookup("/bin/sh").number;
        ASSERT_NE(0u, ino);
        ASSERT_TRUE(volume->sync());
        auto initial = fs::file_size(changes);
        ASSERT_TRUE(volume->accessed(ino, 111));
        ASSERT_TRUE(volume->sync());
        auto saved = fs::file_size(changes);
        EXPECT_GT(saved, initial);
        EXPECT_LT(saved - initial, 2u * 4096); // one inode block plus overlay headers
        char byte;
        ASSERT_TRUE(volume->read(ino, 0, &byte, 1));
        ASSERT_TRUE(volume->accessed(ino, 111));
        ASSERT_TRUE(volume->sync());
        EXPECT_EQ(saved, fs::file_size(changes));
    }
    shell("df -t /tmp", "i-nodes");
    shell("cc probe.c -o space && ./space; echo space=$?", "space=0", R"(
extern int errno;
main(){
    int a[17],b[17],f;
    a[16]=b[16]=77;
    if(statfs("/",a) || a[0] || a[1]!=4096 || a[2]<=a[3] || a[3]<a[4] ||
       a[5]<=a[6] || a[16]!=77)return 1;
    if(statfs("absent",0)!=-1 || errno!=2 || fstatfs(-1,0)!=-1 || errno!=9 ||
       statfs("/",0)!=-1 || errno!=14)return 2;
    f=creat("space.tmp",0600);
    if(f<0 || write(f,"a",1)!=1 || fstatfs(f,b) || b[16]!=77 ||
       b[3]!=a[3]-1 || b[4]!=a[4]-1 || b[6]!=a[6]-1)return 3;
    if(close(f) || unlink("space.tmp") || statfs(".",b) || memcmp(a,b,64))return 4;
    return 0;
}
)");
    shell("hostname; domainname; hostid; groups; uname -n", "executor\nnone\n0\nroot\nexecutor\n");
    shell("cc probe.c -o identity && ./identity; echo identity=$?", "identity=0", R"(
extern int errno;
main(){
    char name[10];
    int g[2],t[4],now;
    memset(name,88,10);
    if(gethostname(name,3) || strncmp(name,"exeX",4) || getdomainname(name,5) ||
       strcmp(name,"none") || name[5]!=88)return 1;
    if(gethostname(0,0) || getdomainname(0,1)!=-1 || errno!=14)return 2;
    g[0]=g[1]=77;
    if(getgroups(0,g)!=-1 || errno!=22 || g[0]!=77 ||
       getgroups(2,g)!=1 || g[0] || g[1]!=77)return 3;
    now=time(0);
    t[2]=t[3]=77;
    if(syscall(136,t,t+2) || t[0]<now || t[1]<0 || t[1]>=1000000 ||
       t[2]!=77 || t[3]!=77 || syscall(136,0,0)!=-1 || errno!=14)return 4;
    if(syscall(168,0,0) || syscall(168,t,t+2) || t[0]<now || t[0]>time(0) ||
       t[1]<0 || t[1]>=1000000 || t[2] || t[3])return 5;
    return 0;
}
)");
    shell("echo 'auxhost01 lab' >/etc/HOSTNAME", "");
    shell("hostname; domainname; uname -n; rm /etc/HOSTNAME", "auxhost01\nlab\nauxhost0\n");
    shell("echo test >clock && ln clock aliasclock && ln -s clock symclock && "
          "chmod 640 clock && chown 123 clock && chgrp 45 clock", "");
    shell("cc probe.c -o times && ./times; echo times=$?", "times=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define fails(call,e) ((call)==-1 && errno==(e))
#define same(s,a,m) ((s).st_atime==(a) && (s).st_mtime==(m))
long t[]={111,999999,222,666666};
main(argc)
int argc;
{
    struct stat a,b,l;
    int f,d;
    char ch;
    long now;
    /* Loading the shell is not a guest read(2). */
    if(stat("/bin/sh",&a) || a.st_atime!=111)return 19;
    if(argc==3){
        if(stat("aliasclock",&a) || a.st_atime<a.st_ctime || a.st_atime>time(0) ||
           a.st_mtime!=222 ||
           a.st_size!=5 || a.st_nlink!=2 || a.st_mode!=0100640 ||
           a.st_uid!=123 || a.st_gid!=45)return 20;
        return 0;
    }
    if(argc==1){
        f=open("aliasclock",0);
        if(f<0 || fstat(f,&a) || lstat("symclock",&l))return 1;
        if(utimes("symclock",t) || fstat(f,&b) || !same(b,111,222) ||
           a.st_ino!=b.st_ino || b.st_nlink!=2 || b.st_size!=5)return 2;
        if(lstat("symclock",&b) || b.st_ino!=l.st_ino ||
           !same(b,l.st_atime,l.st_mtime))return 3;
        now=time(0);
        if(utimes("clock",0) || fstat(f,&b) || b.st_atime<now ||
           b.st_atime>time(0) || b.st_atime!=b.st_mtime || b.st_ctime<now)return 4;
        if(utime("aliasclock",t) || fstat(f,&b) || !same(b,111,999999))return 5;
        if(utime("clock",0) || fstat(f,&b) || b.st_atime<now ||
           b.st_atime>time(0) || b.st_atime!=b.st_mtime)return 6;
        if(mkdir("clockdir",0700) || (d=open("clockdir",0))<0 ||
           utime("clockdir",t) || fstat(d,&b) || !same(b,111,999999) ||
           utimes("clockdir",t) || fstat(d,&b) || !same(b,111,222))return 7;
        t[1]=-1; t[3]=1000000;
        if(utimes("clock",t) || fstat(f,&a) || !same(a,111,222))return 8;
        /* Only twelve bytes left in the mapped stack. */
        if(!fails(utimes("clock",0xfffffff4),14) ||
           !fails(utimes("clock",0x30000000),14) || !fails(utime("clock",0x30000000),14) ||
           !fails(utimes(0x30000000,t),14) || !fails(utimes("absent",0x30000000),14) ||
           !fails(utime("absent",0x30000000),14))return 9;
        if(symlink("absent","dangclock") || symlink("loopclock","loopclock") ||
           !fails(utimes("dangclock",t),2) || !fails(utimes("loopclock",t),82) ||
           !fails(utime("loopclock",t),82) || !fails(utimes("clock/a",t),20) ||
           !fails(utimes("",t),2) || !fails(utimes("/.aux-open",t),90))return 10;
        if(fstat(f,&b) || b.st_ctime!=a.st_ctime)return 11;
    }
    if(stat("clock",&b) || !same(b,111,222) || b.st_mode!=0100640 ||
       b.st_uid!=123 || b.st_gid!=45 ||
       b.st_nlink!=2 || b.st_size!=5 || stat("clockdir",&b) || !same(b,111,222))return 12;
    if(argc==2){
        f=open("symclock",0);
        d=open("aliasclock",1);
        if(f<0 || d<0 || fstat(f,&a) || !same(a,111,222) || lstat("symclock",&l))return 13;
        if(read(f,&ch,0) || !fails(read(d,&ch,1),9) ||
           fstat(f,&b) || !same(b,111,222) || b.st_ctime!=a.st_ctime)return 14;
        now=time(0);
        if(read(f,&ch,1)!=1 || ch!='t' || fstat(f,&b) || b.st_atime<now ||
           b.st_atime>time(0) || b.st_mtime!=222 || b.st_ctime!=a.st_ctime)return 15;
        if(stat("aliasclock",&a) || !same(a,b.st_atime,222) ||
           lstat("symclock",&b) || !same(b,l.st_atime,l.st_mtime))return 16;
        if(utimes("clock",t) || fstat(f,&a) || !fails(read(f,0x30000000,1),14) ||
           fstat(f,&b) || b.st_atime<now || b.st_mtime!=222 ||
           b.st_ctime!=a.st_ctime || lseek(f,0,1)!=1)return 17;
        if(utimes("clock",t) || fstat(f,&a) || lseek(f,0,2)!=5 || read(f,&ch,1) ||
           fstat(f,&b) || b.st_atime<now || b.st_mtime!=222 || b.st_ctime!=a.st_ctime)return 18;
    }
    return 0;
}
)");
    // Distinguish a spurious ctime update from the preceding utimes.
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    shell("./times check; echo read=$?", "read=0");
    shell("./times check saved && cat aliasclock", "test");
    shell("cc probe.c -o dirtimes && ./dirtimes; echo dir=$?", "dir=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
long t[]={111,0,222,0},base;
char buf[4096];
#define bad 0x30000000
#define fails(call,e) ((call)==-1 && errno==(e))
main(argc)
int argc;
{
    struct stat a,b;
    int d,i,other,copy,pid,status;
    long now;
    if(argc==2){
        if(stat("clockdir",&b) || b.st_atime<b.st_ctime ||
           b.st_atime>time(0) || b.st_mtime!=222)return 1;
        d=open("clockdir",0);
        if(d<0 || close(creat("clockdir/file",0600)) ||
           !fails(rmdir("clockdir"),86) || fchmod(d,0711) ||
           stat("clockdir",&a) || a.st_mode!=040711 ||
           read(d,buf,512)!=512 || lseek(d,0,0) || unlink("clockdir/file"))return 2;
        other=open("clockdir",0);
        copy=dup(d);
        if(other<0 || copy<0 || chown("clockdir",23,34) ||
           utimes("clockdir",t) || fstat(d,&b))return 3;
        now=time(0);
        pid=fork();
        if(pid<0)return 4;
        if(!pid){
            if(close(other) || rmdir("clockdir") || mkdir("clockdir",0700) ||
               utimes("clockdir",t) || stat("clockdir",&a) || a.st_ino!=b.st_ino)return 5;
            return 0;
        }
        if(wait(&status)!=pid || status)return 6;
        if(fstat(d,&a) || read(d,buf,512))return 7;
        if(a.st_ino!=b.st_ino || a.st_nlink || a.st_size || a.st_mode!=040711 ||
           a.st_uid!=23 || a.st_gid!=34 || a.st_atime!=a.st_mtime ||
           a.st_mtime<now || a.st_ctime!=a.st_mtime)return 8;
        if(close(d) || fstat(other,&a) || a.st_atime<now ||
           fchmod(copy,0751) || fchown(other,-1,45) || fstat(copy,&a) ||
           a.st_mode!=040751 || a.st_uid!=23 || a.st_gid!=45)return 9;
        base=-1;
        if(getdirentries(other,buf,512,&base) || base || lseek(copy,0,1))return 10;
    }
    /* Check the replacement while the old descriptors exist and after remount. */
    if(argc>1){
        if(stat("clockdir",&a) || a.st_mode!=040700 || a.st_uid || a.st_gid ||
           a.st_nlink!=2 || a.st_atime!=111 || a.st_mtime!=222)return 11;
        return 0;
    }
    d=open("clockdir",0);
    if(d<0 || read(d,buf,0) || !fails(getdirentries(d,buf,0,&base),22) ||
       !fails(getdirentries(d,buf,511,&base),22) || fstat(d,&a) ||
       a.st_atime!=111 || a.st_mtime!=222)return 4;
    for(i=0;i<7;i++){
        if(utimes("clockdir",t) || fstat(d,&a))return 5;
        now=time(0);
        switch(i){
        case 0: if(!fails(read(d,bad,4096),14))return 6; break;
        case 1: if(read(d,buf,4096)!=512)return 7; break;
        case 2: if(read(d,buf,4096) || lseek(d,0,0))return 8; break;
        case 3: if(!fails(getdirentries(d,bad,4096,&base),14))return 9; break;
        case 4: if(!fails(getdirentries(d,buf,4096,bad),14) ||
                   lseek(d,0,1)!=512 || lseek(d,0,0))return 10; break;
        case 5: if(getdirentries(d,buf,512,&base)!=512 || base)return 11; break;
        case 6: if(getdirentries(d,buf,4096,&base) || base!=512)return 12; break;
        }
        if(fstat(d,&b) || b.st_atime<now || b.st_atime>time(0) ||
           b.st_mtime!=222 || b.st_ctime!=a.st_ctime)return 20+i;
    }
    return 0;
}
)");
    shell("./dirtimes saved; echo saved=$?", "saved=0");
    shell("./dirtimes saved again; echo replacement=$?", "replacement=0");
    // Match Q800 block boundaries even when a request reaches into the next record.
    shell("cc probe.c -o dirblocks && ./dirblocks; echo blocks=$?", "blocks=0", R"(
char listing[4096],part[5120],name[32];
fetch(d,at,count,want) int d,at,count,want; {
    long base=-1;
    int n=getdirentries(d,part+at,count,&base);
    long pos=lseek(d,0L,1);
    if(n==want && base==at && pos==at+want)return 0;
    printf("at %d count %d returned %d base %ld position %ld\n",at,count,n,base,pos);
    return 1;
}
main(){
    int d,i,k,n,second;
    long base=-1;
    if(mkdir("many",0700))return 1;
    for(i=0;i<80;i++){
        sprintf(name,"many/entry%03d",i);
        if(close(creat(name,0600)))return 2;
    }
    d=open("many",0);
    if(d<0 || getdirentries(d,listing,4096,&base)!=2048 || base ||
       lseek(d,0L,1)!=2048)return 3;
    for(second=513;second>=512;second--){
        memset(part,0,sizeof part);
        if(lseek(d,0L,0) || fetch(d,0,513,512) || fetch(d,512,second,512) ||
           fetch(d,1024,4096,1024) || fetch(d,2048,512,0))return 4;
        if(memcmp(part,listing,2048))return 5;
        for(k=0;k<2048;k+=n){
            n=(part[k+4]&255)*256+(part[k+5]&255);
            if(n<12 || k%512+n>512 || (k==512 && n!=20))return 6;
        }
    }
    memset(part,0,sizeof part);
    if(lseek(d,0L,0) || read(d,part,513)!=513 || lseek(d,0L,1)!=513)return 7;
    return memcmp(part,listing,513)!=0;
}
)");
    // Separate the metadata-only edit from creation and the two libc layouts.
    shell("echo test >meta && ln meta peer && ls -ln meta", "-rw-r--r--   2");
    shell("chmod 640 peer && chown 123 peer && chgrp 45 peer && ls -ln meta", "-rw-r-----   2 123");
    shell("cc probe.c -o metadata && ./metadata; echo metadata=$?", "metadata=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define fails(call,e) ((call)==-1 && errno==(e))
#define match(s,m,u,g) ((s).st_mode==(m) && (s).st_uid==(u) && (s).st_gid==(g))
main(){
    int f,h,d;
    struct stat a,b;
    if(sizeof a!=58 || (char *)&a.st_uid-(char *)&a!=8)return 1;
    f=open("meta",0);
    h=open("peer",0);
    if(f<0 || h<0 || fstat(f,&a) || !match(a,0100640,123,45) || a.st_nlink!=2)return 2;
    if(symlink("peer","ref") || chmod("ref",046751) || chown("ref",321,54) ||
       lstat("ref",&b) || (b.st_mode&0170000)!=0120000 || b.st_uid!=321 || b.st_gid!=54)return 3;
    if(chown("meta",-1,67) || fstat(h,&b) || !match(b,0106751,123,67) ||
       b.st_mtime!=a.st_mtime || !b.st_ctime)return 4;
    if(fchown(f,65536,-1) || fchmod(h,0601) || stat("ref",&a) || !match(a,0100601,0,67))return 5;
    if(rename("meta","saved") || unlink("peer") || chown("ref",1,2) ||
       !fails(chmod("ref",0),2) || !fails(chown("peer",1,1),2))return 6;
    if(symlink("cycle","cycle") || !fails(chmod("cycle",0),90) ||
       !fails(chown("saved/x",2,3),20) || !fails(chmod("/.aux-open",0),90) ||
       !fails(chmod((char *)0,0),14) || !fails(fchmod(-1,0),9) || !fails(fchown(99,0,0),9))return 7;
    if(umask(027)!=022 || mkdir("mdir",0777) || (d=open("mdir",0))<0 ||
       fstat(d,&a) || a.st_mode!=040750 || fchmod(d,0711) || fchown(d,23,34) ||
       stat("mdir",&a) || !match(a,040711,23,34))return 8;
    if(unlink("saved") || close(creat("saved",0666)) || fchmod(f,0777) || fchown(h,-2,65535) ||
       fstat(f,&a) || a.st_nlink || !match(a,0100777,65534,67))return 9;
    if(stat("saved",&b) || b.st_ino==a.st_ino || !match(b,0100640,0,0))return 10;
    if(close(creat("saved",0000)) || stat("saved",&a) || a.st_mode!=0100640 ||
       close(open("new",0x101,0766)) || stat("new",&a) || a.st_mode!=0100740)return 11;
    if(rmdir("mdir") || mkdir("mdir",0700) || fchmod(d,0) ||
       stat("mdir",&a) || a.st_mode!=040700 || rmdir("mdir") ||
       fstat(d,&b) || b.st_ino!=a.st_ino || !match(b,040000,23,34) ||
       mkdir("mdir",0700))return 12;
    d=open("saved",0);
    if(d<0 || rename("new","saved") || fchmod(d,0000) || fchown(d,10,11) ||
       fstat(d,&a) || a.st_nlink || !match(a,0100000,10,11) ||
       stat("saved",&b) || !match(b,0100740,0,0))return 13;
    if(chown("saved",65432,321) || chmod("saved",0751))return 14;
    d=open("/dev/null",0);
    if(d<0 || fstat(d,&a) || (a.st_mode&0170000)!=0020000 ||
       !fails(fchmod(d,0),22) || !fails(fchown(d,1,2),22))return 15;
    return 0;
}
)");
    shell("cc probe.c -o posix && ./posix; echo posix=$?", "posix=0", R"(
#define _POSIX_SOURCE
#include <sys/types.h>
#include <sys/stat.h>
main(){
    struct stat a,b;
    struct xstat x;
    int f;
    if(sizeof a!=58 || (char *)&a.st_uid-(char *)&a!=50)return 1;
    f=open("saved",0);
    if(f<0 || stat("saved",&a) || fstat(f,&b))return 2;
    if(a.st_mode!=0100751 || a.st_uid!=65432 || a.st_gid!=321 ||
       b.st_mode!=a.st_mode || b.st_uid!=a.st_uid || b.st_gid!=a.st_gid)return 3;
    if(lstat("ref",&a) || a.st_uid!=1 || a.st_gid!=2)return 4;
    if(sizeof x!=98 || xlstat("ref",&x) || x.st_uid!=1 || x.st_gid!=2)return 5;
    if(xfstat(f,&x) || x.st_uid!=65432 || x.st_gid!=321)return 6;
    if(xstat("mdir",&x) || x.st_mode!=040700 || x.st_uid!=0 || x.st_gid!=0)return 7;
    return 0;
}
)");
    shell("echo old >held; exec 3<held; rm held; echo new >held; cat <&3; cat held", "old\nnew\n");
    shell("echo marker >word; dd if=word of=sparse bs=4096 seek=1536", "0+1 blocks out");
    shell("dd if=sparse bs=4096 skip=1536", "marker\n");
    EXPECT_LT(fs::file_size(changes), 1024u * 1024);
    // Apple's ln must share data immediately. After remount the libc probe
    // checks the names and keeps both opens through replacement and unlink.
    shell("echo seed >original && ln original alias && echo shared >alias && cat original", "shared\n");
    shell("mkdir sub && mkdir sub/nest && echo keep >sub/data && "
          "ln -s sub/nest via && ln -s /tmp/via absolute && ln -s loop loop && echo made", "made");
    checkExt2Fork(image, changes);
    // Names share all 254 leading bytes. Reopen in another runtime to
    // catch truncation, aliasing and changes lost across remount.
    shell("cc probe.c -o names && ./names; echo names=$?", "names=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define tooLong(call) ((call)==-1 && errno==83)
put(path,c)
char *path;
{
    int f;
    char buf;
    buf=c;
    f=creat(path,0600);
    return f>=0 && write(f,&buf,1)==1 && !close(f);
}
get(path,c)
char *path;
{
    int f;
    char buf[2];
    f=open(path,0);
    return f>=0 && read(f,buf,2)==1 && buf[0]==c && !close(f);
}
main(argc)
int argc;
{
    char dir[260],prefix[255],file[256],alias[256],sym[256],moved[256],bad[257],buf[256];
    struct stat a,b;
    int i;
    memset(prefix,'n',254);
    prefix[254]=0;
    for(i=254;i<=255;i++){
        int marker=i==254 ? 'a' : 'b';
        memset(dir,'d',i);
        dir[i]=0;
        if(argc==1 && mkdir(dir,0700))return 1;
        strcat(dir,"/x");
        if(argc==1 && !put(dir,marker))return 2;
        if(!get(dir,marker))return 3;
    }
    dir[255]='d';
    strcpy(dir+256,"/x");
    if(!tooLong(open(dir,0)) || !tooLong(creat(dir,0600)))return 4;
    dir[255]=0;
    if(chdir(dir))return 5;
    strcpy(file,prefix); strcat(file,"f");
    strcpy(alias,prefix); strcat(alias,"a");
    strcpy(sym,prefix); strcat(sym,"s");
    strcpy(moved,prefix); strcat(moved,"m");
    strcpy(bad,file); strcat(bad,"x");
    if(argc==1){
        if(!put(prefix,'p') || !put(file,'f'))return 6;
        if(link(file,alias) || symlink(file,sym) || rename(alias,moved))return 7;
        if(!tooLong(creat(bad,0600)) || !tooLong(link(file,bad)) ||
           !tooLong(symlink(file,bad)) || !tooLong(rename(file,bad)))return 8;
    }
    if(!tooLong(open(bad,0)) || !get(prefix,'p') || !get(file,'f') ||
       !get(moved,'f') || !get(sym,'f'))return 9;
    if(stat(file,&a) || stat(moved,&b) || a.st_ino!=b.st_ino || a.st_nlink!=2)return 10;
    if(!lstat(alias,&a) || errno!=2 || readlink(sym,buf,256)!=255 || strncmp(buf,file,255))return 11;
    return 0;
}
)");
    shell("./names again; echo names=$?", "names=0");
    const std::string prefix(254, 'n');
    shell("ls " + std::string(255, 'd'), prefix + "\n" + prefix + "f\n" + prefix + "m\n" + prefix + "s\nx\n");
    shell("cc probe.c -o sym && ./sym; echo sym=$?", "sym=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define fails(call,e) ((call)==-1 && errno==(e))
main(){
    struct stat a,b;
    char buf[1026],name[1026];
    int i;
    if(stat("absolute/../data",&a) || stat("sub/data",&b) || a.st_ino!=b.st_ino)return 1;
    if(lstat("via",&a) || (a.st_mode&0170000)!=0120000 || a.st_size!=8 ||
       stat("via",&b) || (b.st_mode&0170000)!=0040000 || a.st_ino==b.st_ino)return 2;
    if(symlink("./nest//../data","absolute/../sym") ||
       stat("sub/sym",&a) || stat("sub/data",&b) || a.st_ino!=b.st_ino)return 3;
    if(!fails(symlink("overwrite","sub/sym"),17) || !fails(symlink("overwrite","sub/data"),17))return 4;
    for(i=0;i<sizeof buf;i++)buf[i]='!';
    if(readlink("via",buf,0)!=0 || buf[0]!='!')return 5;
    if(readlink("via/../sym",buf,3)!=3 || strncmp(buf,"./n",3) || buf[3]!='!')return 6;
    if(readlink("sub/sym",buf,sizeof buf)!=15 || strncmp(buf,"./nest//../data",15) || buf[15]!='!')return 7;
    if(symlink("missing","dangling") || !fails(stat("dangling",&a),2) ||
       readlink("dangling",buf,7)!=7 || strncmp(buf,"missing",7))return 8;
    if(!fails(open("dangling",0x501,0600),17) || !fails(lstat("missing",&a),2))return 9;
    if(rmdir("via/")==0 || rmdir("via/.")==0 || stat("sub/nest",&a))return 10;
    if(!fails(stat("loop",&a),90) || !fails(readlink("loop/x",buf,2),90) ||
       !fails(symlink("no","loop/../bad"),90) || readlink("loop",buf,4)!=4)return 11;
    if(!fails(readlink("sub/data",buf,1),22) || !fails(readlink("missing",buf,1),2) ||
       !fails(readlink("via",buf,-1),22) || !fails(readlink("via",(char *)0,1),14))return 12;
    if(!fails(symlink("","bad"),2) || !fails(symlink("x",""),2) ||
       !fails(symlink("x","missing/../bad"),2) || !fails(symlink("x","sub/data/../bad"),20) ||
       !fails(symlink("x","bad/"),2) || !fails(unlink("sub/sym/"),20))return 13;
    if(symlink("/.aux-open","private") || !fails(symlink("x","private/bad"),90) ||
       !fails(stat("private",&a),90) || !fails(readlink("private/../bad",buf,8),90))return 14;
    for(i=0;i<1025;i++)name[i]='a';
    name[i]=0;
    if(!fails(symlink(name,"bad"),83))return 15;
    name[256]=0;
    if(!fails(symlink("x",name),83) || !fails(readlink(name,buf,1),83) ||
       symlink(name,"long") || !fails(stat("long",&a),83) ||
       readlink("long",buf,sizeof buf)!=256 || strncmp(name,buf,256) || buf[256]!='!')return 16;
    name[255]=0;
    if(symlink("via",name) || readlink(name,buf,4)!=3 || unlink(name))return 17;
    name[60]=0;
    if(symlink(name,"block") || readlink("block",buf,61)!=60 || strncmp(name,buf,60) ||
       unlink("block"))return 18;
    if(!fails(symlink((char *)0,"bad"),14) || !fails(readlink((char *)0,buf,2),14) ||
       !fails(lstat("bad",&a),2))return 19;
    if(unlink("dangling") || !fails(lstat("dangling",&a),2) || unlink("private"))return 20;
    if(!fails(link("sub/data","sub/sym"),17) || !fails(link("sub/sym","bad"),102) ||
       !fails(rename("sub/data","sub/sym"),102) || !fails(rename("sub/sym","bad"),102))return 21;
    if(mkdir("d",0700) || chdir("d") || rmdir("/tmp/d"))return 22;
    if(!fails(symlink("target","s"),2) || !fails(lstat("/tmp/d",&a),2))return 23;
    if(!fails(creat("file",0600),2) || !fails(mkdir("child",0700),2) ||
       !fails(link("/tmp/sub/data","alias"),2) || !fails(rename("/tmp/sub/data","moved"),2))return 24;
    if(mkdir("/tmp/d",0700) || !fails(stat(".",&a),2) || !fails(creat("leak",0600),2) ||
       rmdir("/tmp/d"))return 25;
    return 0;
}
)");
    shell("cat sub/sym && rm sub/sym && cat sub/data", "keep\nkeep\n");
    // Exercise the installed libc rename stub directly. mv can fall back
    // to copying or linking and would mask a missing syscall.
    shell("echo old >dst; echo new >src; "
          "echo left >left; echo right >right; echo spare >spare; echo moved >other; echo closed >sub/closed; "
          "cc probe.c -o ren && ./ren; echo rename=$?", "rename=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
links(){
    struct stat a,b;
    int f,g;
    char buf[7];
    if(!lstat("/tmp/d",&a) || errno!=2)return 37;
    if(!lstat("sub/sym",&a) || errno!=2 || !lstat("dangling",&a) || errno!=2 ||
       readlink("long",buf,7)!=7 || strncmp(buf,"aaaaaaa",7))return 36;
    if(stat("original",&a) || stat("alias",&b) || a.st_ino!=b.st_ino ||
       a.st_dev!=b.st_dev || a.st_nlink!=2 || b.st_nlink!=2)return 20;
    f=open("original",0);
    g=open("alias",2);
    if(f<0 || g<0 || unlink("original") || fstat(f,&b) || b.st_nlink!=1)return 21;
    if(link("alias","absolute/../peer") || fstat(f,&b) || b.st_nlink!=2)return 22;
    if(rename("spare","alias") || stat("sub/peer",&b) || b.st_ino!=a.st_ino ||
       b.st_nlink!=1 || fstat(g,&b) || b.st_nlink!=1 ||
       stat("alias",&b) || b.st_ino==a.st_ino || b.st_nlink!=1)return 23;
    if(unlink("sub/peer") || fstat(f,&b) || b.st_ino!=a.st_ino || b.st_nlink)return 24;
    if(write(g,"closed",6)!=6 || close(g) || read(f,buf,7)!=7 || strncmp(buf,"closed",6))return 25;
    close(f);
    if(link("missing","unused")!=-1 || errno!=2)return 26;
    if(link("alias","right")!=-1 || errno!=17)return 27;
    if(link("alias","alias")!=-1 || errno!=17)return 28;
    if(link("sub","unused")!=-1 || errno!=1)return 29;
    if(link("alias","right/../unused")!=-1 || errno!=20)return 30;
    if(link("loop/alias","unused")!=-1 || errno!=90)return 31;
    if(link("alias","missing/unused")!=-1 || errno!=2)return 32;
    if(link("alias","/.aux-open/unused")!=-1 || errno!=90)return 33;
    if(link("alias/","unused")!=-1 || errno!=20)return 34;
    if(link("alias","unused/")!=-1 || errno!=2)return 35;
    return link("alias","another");
}
bad(a,b,e) char *a,*b; int e; {
    if(rename(a,b)!=-1 || errno!=e) {
        printf("unexpected rename %s -> %s errno %d\n",a,b,errno);
        exit(10);
    }
}
main(){
    int f; char buf[4];
    bad("left","right/.",20);
    bad("left/.","right",20);
    bad("left","right/",20);
    bad("left/","right",20);
    bad("left","missing/../right",2);
    bad("missing/../left","right",2);
    bad("left","src/../right",20);
    bad("dst/../left","right",20);
    bad("loop/../left","right",90);
    bad("left","loop/../right",90);
    bad("left","absent/",2);
    f=open("dst",0);
    if(f<0 || rename("src","dst"))return 1;
    if(read(f,buf,4)!=4 || strncmp(buf,"old",3))return 2;
    close(f);
    if(open("src",0)>=0)return 3;
    if(rename("/bin/ed","/bin/red") || open("/bin/ed",0)<0 || open("/bin/red",0)<0)return 4;
    if(rename("dst","dst"))return 5;
    bad("dst","sub",21);
    bad("sub","dst",20);
    bad("src","dst",2);
    if(rename("sub/../other","./sub/new"))return 6;
    if(rename("absolute/../data","through"))return 7;
    if(rename("through","via/../closed"))return 8;
    return links();
}
)");
    shell("cat left right dst sub/closed sub/new", "left\nright\nnew\nkeep\nmoved\n");
    shell("test ! -f original && test ! -f sub/peer && test ! -f unused && "
          "cat alias && echo remounted >alias && cat another", "spare\nremounted\n");
    shell("mv many moved && test ! -d many && test -f moved/entry000 && test -f moved/entry079 && echo moved-ok",
          "moved-ok");
    shell("cc probe.c -o dirmove && ./dirmove; echo move=$?", "move=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define fails(call,e) ((call)==-1 && errno==(e))
main(){
    struct stat src,old,new,sub,file,s;
    long buf[1024],base;
    int d,c,f,status,pid;
    if(mkdir("moved/sub",0700) || mkdir("dest",0700) || mkdir("dest/full",0700) ||
       close(creat("dest/full/keep",0600)) || symlink("moved/sub","into"))return 1;
    d=open("moved",0);
    c=open("moved/sub",0);
    f=open("moved/entry000",0);
    if(d<0 || c<0 || f<0 || fstat(d,&src) || fstat(c,&sub) || fstat(f,&file) ||
       stat(".",&old) || stat("dest",&new))return 2;
    if(!fails(rename("moved","/dev"),16) || !fails(rename("into/","badmove"),20) ||
       !fails(rename("moved/.","badmove"),22) || !fails(rename("moved/sub/..","badmove"),22) ||
       !fails(rename("/tmp","/lost"),16) || !fails(rename("/","/lost"),16) ||
       rename("moved","moved") || !fails(rename("moved","into/x"),22) ||
       !fails(rename("moved","moved/child"),22) ||
       !fails(rename("moved","absent/x"),2) || !fails(rename("moved","/.aux-open/x"),90) ||
       !fails(rename("/.aux-open","gone"),90) || !fails(rename("moved","dest/full/keep"),20) ||
       !fails(rename("moved","dest/full"),86) || stat("dest/full/keep",&s) ||
       stat("moved",&s) || s.st_ino!=src.st_ino || stat("into/x",&s)==0)return 3;
    if(chdir("moved") || rename("../moved","../moved2") || stat(".",&s) ||
       s.st_ino!=src.st_ino || stat("..",&s) || s.st_nlink!=old.st_nlink ||
       chdir("sub") || (pid=fork())<0)return 4;
    if(!pid){
        if(rename("/tmp/moved2","/tmp/dest/tree") || stat(".",&s) || s.st_ino!=sub.st_ino)exit(1);
        exit(0);
    }
    if(wait(&status)!=pid || status || stat(".",&s) || s.st_ino!=sub.st_ino ||
       stat("../entry000",&s) || s.st_ino!=file.st_ino ||
       stat("../..",&s) || s.st_ino!=new.st_ino || stat("/tmp/moved2",&s)==0)return 5;
    if(fstat(d,&s) || s.st_ino!=src.st_ino || s.st_nlink!=src.st_nlink ||
       stat("..",&s) || s.st_ino!=src.st_ino || fstat(c,&s) || s.st_ino!=sub.st_ino ||
       fstat(f,&s) || s.st_ino!=file.st_ino)return 6;
    if(getdirentries(d,buf,sizeof buf,&base)<512 || base || buf[0]!=src.st_ino ||
       buf[3]!=new.st_ino || getdirentries(c,buf,512,&base)!=512 || buf[3]!=src.st_ino)return 7;
    if(stat("/tmp",&s) || s.st_nlink!=old.st_nlink-1 ||
       stat("../..",&s) || s.st_nlink!=new.st_nlink+1)return 8;
    return close(creat("here",0600));
}
)");
    shell("test -f dest/tree/sub/here && test -f dest/tree/entry079 && test -f dest/full/keep && "
          "test ! -d moved && test ! -d moved2 && echo tree-ok", "tree-ok");
    shell("cc probe.c -o replace && mkdir same cross && ./replace && ./replace cross; echo replace=$?",
          "replace=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define fails(call,e) ((call)==-1 && errno==(e))
main(n)
int n;
{
    struct stat src,child,victim,old,parent,s;
    char *to,*keep;
    long buf[128],base;
    int a,b,d,f;
    to=n==1?"t":"p/t";
    keep=n==1?"t/keep":"p/t/keep";
    if(chdir(n==1?"same":"cross") || mkdir("p",0700) || mkdir("s",0700) ||
       mkdir(to,0755) || close(creat("s/k",0600)) || close(creat(keep,0600)))return 1;
    d=open("s",0);
    f=open("s/k",0);
    a=open(to,0);
    if(d<0 || f<0 || a<0 || fstat(d,&src) || fstat(f,&child) || fstat(a,&victim) ||
       stat(".",&old) || stat("p",&parent))return 2;
    if(!fails(rename("s",to),86) || stat(keep,&s) || stat("s/k",&s) ||
       s.st_ino!=child.st_ino || stat(to,&s) || s.st_ino!=victim.st_ino ||
       fstat(a,&s) || s.st_nlink!=2 || read(a,buf,512)!=512 || unlink(keep))return 3;
    b=open(to,0);
    if(b<0 || read(d,buf,512)!=512 || chdir("s") ||
       rename("../s",n==1?"../t":"../p/t"))return 5;
    if(stat(".",&s) || s.st_ino!=src.st_ino || stat("k",&s) || s.st_ino!=child.st_ino ||
       fstat(f,&s) || s.st_ino!=child.st_ino || fstat(d,&s) || s.st_ino!=src.st_ino ||
       lseek(d,0L,1)!=512 || lseek(d,0L,0) || getdirentries(d,buf,512,&base)!=512 ||
       base || buf[0]!=src.st_ino ||
       buf[3]!=(n==1?old.st_ino:parent.st_ino))return 6;
    if(fstat(b,&s) || s.st_ino!=victim.st_ino || s.st_size || s.st_nlink ||
       read(b,buf,512) || getdirentries(b,buf,512,&base) || base || lseek(b,0L,1) ||
       lseek(a,0L,1)!=512 || lseek(a,0L,0) || read(a,buf,512))return 7;
    if(chdir(n==1?"..":"../..") || !fails(stat("s",&s),2) || stat(".",&s) ||
       s.st_nlink!=old.st_nlink-1 || stat("p",&s) || s.st_nlink!=parent.st_nlink)return 8;
    if(mkdir("again",0755) || fchmod(a,0711) || fstat(b,&s) || s.st_mode!=040711 ||
       stat("again",&s) || s.st_ino!=victim.st_ino || s.st_mode!=040755 ||
       stat(to,&s) || s.st_mode!=040700 ||
       s.st_ino!=src.st_ino || s.st_nlink!=2)return 9;
    return 0;
}
)");
    shell("test -f same/t/k && test -f cross/p/t/k && test ! -d same/s && test ! -d cross/s && "
          "test -d same/again && test -d cross/again && echo replaced", "replaced");
    shell("cc probe.c -o displace && ./displace && ./displace child; echo cwd=$?", "cwd=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
#define missing(name) (stat(name,&s)==-1 && errno==2)
main(n)
int n;
{
    struct stat old,s;
    int pid,status,d;
    if(mkdir("in",0700) || mkdir("out",0700) || close(creat("in/k",0600)) ||
       chdir("out") || stat(".",&old))return 1;
    if(n>1){
        d=open(".",0);
        if(d<0 || (pid=fork())<0)return 2;
        if(!pid)exit(chdir("/tmp") || rename("in","out"));
        if(wait(&status)!=pid || status)return 3;
        if(fstat(d,&s) || s.st_ino!=old.st_ino || s.st_nlink)return 4;
    }else if(rename("/tmp/in","/tmp/out"))return 5;
    if(!missing(".") || !missing("k") || creat("leak",0600)!=-1 || errno!=2 ||
       stat("/tmp/out/k",&s) || chdir("/tmp/out") || stat("k",&s) || !missing("leak"))return 6;
    return unlink("k") || chdir("/tmp") || rmdir("out");
}
)");
    shell("echo 'int main(){return 42;}' >main.c; echo 'sum: main.c; cc main.c -o sum' >makefile; "
          "make && ./sum; echo first=$?", "first=42");
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    shell("echo 'int main(){return 43;}' >main.c", "");
    shell("make && ./sum; echo edited=$?", "edited=43");
    shell("make", "up to date");
    shell("./sum; echo again=$?", "again=43");
#ifdef AUX_EXT2_FAULTS
    // One EIO at each lookup of the selected name during a single syscall.
    // The two missing marker paths delimit it without depending on how many
    // lookups open, the shell or the dynamic loader happen to perform.
    shell("cc probe.c -o fault && echo built", "built", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
main(argc,argv)
int argc; char **argv;
{
    struct stat a,b,guard;
    int op,f,r,e,p[2],dir;
    long t[4];
    char *name;
    name="selected";
    t[0]=111; t[1]=0; t[2]=222; t[3]=0;
    if(stat("/usr",&guard) || guard.st_uid || guard.st_gid)return 1;
    if(argc==1)return 0;
    op=argv[1][0];
    if(op=='k'){
        long saved[2];
        int exists=argv[2][0]=='e';
        if(argc==3){
            if(stat(".",&a))return 20;
            if(exists ? stat(name,&b) : (stat(name,&b)!=-1 || errno!=2))return 21;
            saved[0]=a.st_nlink;
            saved[1]=exists ? b.st_ino : 0;
            f=creat("baseline",0600);
            if(f<0 || write(f,saved,sizeof saved)!=sizeof saved || close(f))return 25;
            stat("arm",&b);
            r=mkdir(name,0700);
            e=errno;
            stat("off",&b);
            if(r!=-1 || e!=5){
                printf("mkdir=%d errno=%d\n",r,e);
                return 22;
            }
        }else{
            f=open("baseline",0);
            if(f<0 || read(f,saved,sizeof saved)!=sizeof saved || close(f))return 23;
        }
        if(stat(".",&a) || a.st_nlink!=saved[0])return 24;
        if(!exists)return stat(name,&b)!=-1 || errno!=2;
        return stat(name,&b) || b.st_ino!=saved[1] || b.st_mode!=040755 || b.st_nlink!=2;
    }
    if(op=='x'){
        stat("arm",&b);
        if(open(name,0x500,0600)!=-1 || errno!=(argc==3 ? 5 : 17))return 17;
        return 0;
    }
    if(argc==3){
        if(stat(name,&a) || a.st_uid || a.st_gid ||
           a.st_mode!=(op=='r' ? 040700 : 0100644))return 15;
        if(op=='m' && (stat("reuse",&a) || a.st_uid || a.st_gid || a.st_mode!=0100644))return 16;
        return 0;
    }
    dir=op=='d' || op=='r';
    unlink(name); rmdir(name); unlink("source"); unlink("reuse");
    if(dir ? mkdir(name,0700) : close(creat(name,0600)))return 2;
    if(stat(name,&a) || close(creat("source",0644)))return 3;
    f=open(name,0);
    if(f<0)return 4;
    /* Make the next synthetic number collide with a real directory. */
    do {
        if(pipe(p) || fstat(p[0],&b) || close(p[0]) || close(p[1]))return 5;
    } while(b.st_ino+1<guard.st_ino);
    stat("arm",&b);
    switch(op){
    case 'o': case 'd': r=open(name,0); break;
    case 's': r=stat(name,&b); break;
    case 't': r=utimes(name,t); break;
    case 'r': r=rmdir(name); break;
    case 'u': r=unlink(name); break;
    case 'm': r=rename("source",name); break;
    }
    e=errno;
    stat("off",&guard);
    if(r<0){
        if(e!=5 || stat(name,&b) || b.st_ino!=a.st_ino)return 6;
        if(op=='t' && (b.st_atime!=a.st_atime || b.st_mtime!=a.st_mtime))return 18;
    }else if(op=='t'){
        if(fstat(f,&b) || b.st_atime!=111 || b.st_mtime!=222)return 19;
    }else if(op=='s'){
        if(b.st_ino!=a.st_ino || b.st_mode!=a.st_mode)return 7;
    }else if(op=='r'){
        if(mkdir(name,0700) || fchmod(f,0) || fchown(f,8,9) || fstat(f,&b) ||
           b.st_ino!=a.st_ino || b.st_nlink || b.st_mode!=040000 || b.st_uid!=8 || b.st_gid!=9 ||
           stat(name,&b) || b.st_mode!=040700 || b.st_uid || b.st_gid)return 8;
        return 0;
    }else if(op=='u' || op=='m'){
        if(close(creat(op=='u' ? name : "reuse",0644)))return 9;
        if(fchmod(f,0) || fchown(f,8,9) || fstat(f,&b) || b.st_ino!=a.st_ino ||
           b.st_nlink || b.st_uid!=8 || stat(name,&b) || b.st_ino==a.st_ino ||
           b.st_mode!=0100644 || b.st_uid || b.st_gid)return 10;
        if(op=='m' && (stat("reuse",&b) || b.st_mode!=0100644 || b.st_uid || b.st_gid))return 14;
        return 0;
    }else f=r;
    if(fchown(f,8,9) || fchmod(f,0710))return 11;
    if(stat("/usr",&b) || b.st_uid || b.st_gid)return 12;
    if(stat(name,&b) || b.st_uid!=8 || b.st_gid!=9 || (b.st_mode&07777)!=0710)return 13;
    return 0;
}
)");
    for (char op : std::string("srumdot"))
    {
        for (int n = 1; n <= 12; ++n)
        {
            SCOPED_TRACE(n);
            fault = {n};
            shell(std::string("./fault ") + op + "; echo fault=$?", "fault=0");
            if (!fault.fired)
            {
                EXPECT_GT(n, 1);
                break;
            }
            ASSERT_LT(n, 12);
        }
        fault = {};
        if (op == 'r' || op == 'u' || op == 'm')
            shell(std::string("./fault ") + op + " check; echo remount=$?", "remount=0");
    }
    shell("./fault; echo guard=$?", "guard=0");
    shell("cc probe.c -o walk && echo built", "built", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
main(argc,argv)
int argc; char **argv;
{
    struct stat a,b;
    char buf[6];
    int f,r,e,g,check;
    check=argc>1 && argv[1][0]=='c';
    f=open("d/file",0);
    if(f<0 || fstat(f,&a))return 1;
    if(!check){
        g=creat("other",0644);
        if(g<0 || write(g,&a.st_ino,sizeof a.st_ino)!=sizeof a.st_ino || close(g))return 7;
        stat("arm",&b);
        r=argc>1 ? rename("incoming","d") : rmdir("d");
        e=errno;
        stat("off",&b);
        if(r!=-1 || e!=5){
            printf("operation=%d errno=%d child=%d\n",r,e,stat("d/file",&b));
            return 2;
        }
        if(rmdir("d")!=-1 || errno!=86 || fchmod(f,0610) || fchown(f,81,82))return 3;
    }
    if(read(f,buf,6)!=5 || strncmp(buf,"keep\n",5) || stat("d/file",&b) ||
       b.st_ino!=a.st_ino || b.st_mode!=0100610 || b.st_uid!=81 || b.st_gid!=82)return 4;
    if(stat("other",&b) || b.st_uid || b.st_gid || b.st_mode!=0100644)return 5;
    g=open("other",0);
    if(g<0 || read(g,&b.st_ino,sizeof b.st_ino)!=sizeof b.st_ino || b.st_ino!=a.st_ino)return 8;
    if(check && (close(f) || unlink("d/file") || rmdir("d")))return 6;
    return 0;
}
)");
    // Fail initialization, then each advance past ".", ".." and "file".
    for (int step : {-1, 1, 2, 3})
    {
        SCOPED_TRACE(step);
        fault.walk = step;
        shell("mkdir d && echo keep >d/file && ./walk; echo walk=$?", "walk=0");
        EXPECT_TRUE(fault.fired);
        fault = {};
        shell("./walk check; echo intact=$?", "intact=0");
        fault.walk = step;
        shell("mkdir d incoming && echo keep >d/file && ./walk replace; echo rename=$?", "rename=0");
        EXPECT_TRUE(fault.fired);
        fault = {};
        shell("./walk check && rmdir incoming && echo preserved", "preserved");
    }
    shell("rm selected && mkdir selected && echo ready", "ready");
    fault = {1};
    shell("./fault x io; echo io=$?", "io=0");
    EXPECT_TRUE(fault.fired);
    fault = {};
    shell("./fault x; echo exists=$?", "exists=0");

    // Save the parent link count and leaf inode for the second guest mount.
    for (std::string leaf : {"existing", "absent"})
    {
        if (leaf == "absent") shell("rmdir selected && echo ready", "ready");
        fault = {1};
        shell("./fault k " + leaf + "; echo result=$?", "result=0");
        EXPECT_TRUE(fault.fired);
        fault = {};
        shell("./fault k " + leaf + " check; echo remount=$?", "remount=0");
    }

    // Synthesize a nearly full parent on its own disposable overlay.
    // The normal remount/fsck fixture must retain real link counts.
    changes = (dir / "limit.overlay").string();
    {
        auto volume = aux68k::mountExt2(image, changes);
        ASSERT_TRUE(volume);
        ASSERT_EQ(0, volume->create("/tmp/selected", true, 0700));
        ext4_inode_ref ref{};
        auto ino = volume->lookup("/tmp/selected").number;
        ASSERT_EQ(0, ext4_fs_get_inode_ref(registeredDevice->fs, ino, &ref));
        ext4_inode_set_links_cnt(ref.inode, INT16_MAX - 1);
        ref.dirty = true;
        ASSERT_EQ(0, ext4_fs_put_inode_ref(&ref));
        ASSERT_TRUE(volume->sync());
    }
    fault = {2}; // Fail the parent lookup after the intermediate path walk.
    shell("mkdir low low/a low/b && echo keep >low/b/file && cc probe.c -o limit && ./limit; echo limit=$?",
          "limit=0", R"(
#include <sys/types.h>
#include <sys/stat.h>
extern int errno;
main(argc)
int argc;
{
    struct stat a,b,file,s;
    if(argc>1){
        stat("arm",&s);
        if(mkdir("selected/more",0700)!=-1 || errno!=5)return 11;
        stat("off",&s);
        if(stat("selected",&s) || s.st_nlink!=32767 || stat("selected/more",&s)!=-1 ||
           errno!=2 || stat("selected/file",&s))return 12;
        return 0;
    }
    if(mkdir("selected/child",0700) || stat("selected",&s) || s.st_nlink!=32767 ||
       rmdir("selected/child") || stat("selected",&s) || s.st_nlink!=32766)return 7;
    if(stat("low/a",&a) || stat("low/b",&b) || stat("low/b/file",&file))return 1;
    if(rename("low/a","selected/a") || stat("selected",&s) || s.st_nlink!=32767 ||
       stat("low",&s) || s.st_nlink!=3)return 2;
    if(rename("selected/a","selected/z") || stat("selected/z",&s) || s.st_ino!=a.st_ino ||
       stat("selected",&s) || s.st_nlink!=32767)return 3;
    stat("arm",&s);
    if(rename("low/b","selected/b")!=-1 || errno!=5)return 6;
    stat("off",&s);
    if(rename("low/b","selected/b")!=-1 || errno!=31 || stat("selected/b",&s)!=-1 || errno!=2)return 4;
    if(stat("low/b",&s) || s.st_ino!=b.st_ino || stat("low/b/file",&s) ||
       s.st_ino!=file.st_ino || stat("low",&s) || s.st_nlink!=3 ||
       stat("selected",&s) || s.st_nlink!=32767)return 5;
    if(mkdir("selected/z",0700)!=-1 || errno!=17)return 8;
    if(mkdir("selected/more",0700)!=-1 || errno!=31 ||
       stat("selected/more",&s)!=-1 || errno!=2)return 9;
    if(close(creat("selected/file",0600)) || stat("selected",&s) || s.st_nlink!=32767)return 10;
    if(rename("low/b","selected/z") || stat("selected/z/file",&s) || s.st_ino!=file.st_ino ||
       stat("selected",&s) || s.st_nlink!=32767 || stat("low",&s) || s.st_nlink!=2)return 13;
    return 0;
}
)");
    EXPECT_TRUE(fault.fired);
    fault = {2};
    shell("./limit check; echo remount=$?", "remount=0");
    EXPECT_TRUE(fault.fired);
    fault = {};
    shell("test ! -d low/b && test ! -d selected/b && cat selected/z/file", "keep");
#endif
    fs::remove_all(dir);
}
#endif

TEST(Aux68k, UfsOverlay)
{
    namespace fs = std::filesystem;
    auto dir = fs::temp_directory_path() / ("aux-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(fs::create_directory(dir));
    auto disk = (dir / "disk").string(), changes = (dir / "save" / "changes").string();
    auto image = ufsFixture();
    auto run = [](Runtime &r, const std::string &name, int expected) {
        ASSERT_EQ("", r.start({name}));
        r.run(16);
        EXPECT_EQ(expected, r.status());
    };
    auto noMetadata = [&](Runtime &r) {
        for (unsigned selector : {15, 16, 143, 144, 145})
        {
            ASSERT_TRUE(r.put("/unsupported", program({
                0x91c8, 0x203c, 0, selector, 0x4e4f, // null path or stdin
                0x2040, 0x7001, 0x4e4f               // exit(errno)
            })));
            run(r, "/unsupported", 102);
        }
    };
    {
        Runtime temporary;
        noMetadata(temporary);
    }
    {
        Runtime r;
        std::ofstream(disk, std::ios::binary) << image.substr(0, 16384);
        EXPECT_FALSE(r.mount(disk, changes).empty());
        std::ofstream(disk, std::ios::binary) << image;
        ASSERT_EQ("", r.mount(disk, changes));
        run(r, "/alias", 42);
        ASSERT_EQ("", r.sync());
        EXPECT_FALSE(fs::exists(changes));
        // Both calls write exactly 64 bytes. The probe itself takes one
        // private 8 KiB block and one overlay file on this tiny volume.
        ASSERT_TRUE(r.put("/space", program({
            0x21fc, 0x2f6f, 0x6c64, 0x2000, // "/old"
            0x307c, 0x2000, 0x223c, 0, 0x2100, 0x7075, 0x4e4f, // statfs
            0x91c8, 0x223c, 0, 0x2140, 0x7076, 0x4e4f, // fstatfs(stdin)
            0x307c, 1, 0x223c, 0, 0x2100, 0x327c, 128, 0x7004, 0x4e4f,
            0x91c8, 0x7001, 0x4e4f
        })));
        run(r, "/space", 0);
        std::string space(64, 0);
        put(space, 4, 1024);
        put(space, 8, 16);
        put(space, 12, 3);
        put(space, 16, 2);
        put(space, 20, 1920);
        put(space, 24, 1914);
        put(space, 28, 0x1f00);
        put(space, 32, 3);
        EXPECT_EQ(space + space, r.output());
        noMetadata(r);
        // stat("/old") and fstat(open("/old")) must expose the same
        // st_mtime, first from UFS and then from the replacement file.
        ASSERT_TRUE(r.put("/times", program({
            0x21fc, 0x2f6f, 0x6c64, 0x2000, // "/old"
            0x307c, 0x2000, 0x223c, 0, 0x2100, 0x707d, 0x4e4f, // stat
            0x307c, 0x2000, 0x7200, 0x7005, 0x4e4f, // open
            0x2040, 0x223c, 0, 0x2200, 0x707c, 0x4e4f, // fstat
            0x2038, 0x211a, 0xb0b8, 0x221a, 0x6702, 0x4afc, // compare
            0x307c, 1, 0x223c, 0, 0x211a, 0x327c, 4, 0x7004, 0x4e4f, // write mtime
            0x91c8, 0x7001, 0x4e4f
        })));
        run(r, "/times", 0);
        EXPECT_EQ("\x12\x34\x56\x78", r.output());
        // touch uses utime(path, NULL). Also check the second long of
        // struct utimbuf and that a failed update doesn't change the file.
        auto touch = [&](unsigned addr, int status) {
            ASSERT_TRUE(r.put("/touch", program({
                0x21fc, 0x2f6f, 0x6c64, 0x2000, // "/old"
                0x21fc, 0x2345, 0x6789, 0x2104, // modtime
                0x307c, 0x2000, 0x223c, addr >> 16, addr & 65535, 0x701e, 0x4e4f,
                0x2040, 0x7001, 0x4e4f // exit(result or errno)
            })));
            run(r, "/touch", status);
            run(r, "/times", 0);
        };
        touch(0x2100, 0);
        EXPECT_EQ("\x23\x45\x67\x89", r.output());
        touch(0xfffffffc, 14);
        EXPECT_EQ("\x23\x45\x67\x89", r.output());
        touch(0, 0);
        auto now = r.output();
        EXPECT_EQ(4u, now.size());
        EXPECT_NE(std::string(4, 0), now);
        EXPECT_NE("\x23\x45\x67\x89", now);
        run(r, "/old", 42);
        ASSERT_TRUE(r.put("/old", program({0x4878, 7, 0x42a7, 0x7001, 0x4e40})));
        run(r, "/times", 0);
        auto mtime = r.output();
        ASSERT_EQ(4u, mtime.size());
        EXPECT_NE(std::string(4, 0), mtime);
        EXPECT_NE("\x12\x34\x56\x78", mtime);
        run(r, "/alias", 7);
        EXPECT_FALSE(r.sync().empty());
        ASSERT_TRUE(fs::create_directory(dir / "save"));
        ASSERT_EQ("", r.sync());
    }
    {
        Runtime r;
        ASSERT_EQ("", r.mount(disk, changes));
        run(r, "/old", 7);
        // unlink("/old"), then mkdir("/new"). Exit with the syscall result.
        ASSERT_TRUE(r.put("/unlink", program({0x4878, 0xba, 0x42a7, 0x700a, 0x4e40,
            0x2f00, 0x42a7, 0x7001, 0x4e40, 0x2f6f, 0x6c64, 0})));
        ASSERT_TRUE(r.put("/mkdir", program({0x4878, 0xba, 0x42a7, 0x706c, 0x4e40,
            0x2f00, 0x42a7, 0x7001, 0x4e40, 0x2f6e, 0x6577, 0})));
        run(r, "/unlink", 0);
        run(r, "/mkdir", 0);
        for (int i = 0; i < 300; ++i)
            ASSERT_TRUE(r.put("/tmp/tool" + std::to_string(i), program({0x4878, 42, 0x42a7, 0x7001, 0x4e40})));
        ASSERT_EQ("", r.sync());
    }
    {
        Runtime r;
        ASSERT_EQ("", r.mount(disk, changes));
        EXPECT_FALSE(r.start({"/old"}).empty());
        EXPECT_FALSE(r.start({"/alias"}).empty());
        EXPECT_FALSE(r.put("/new", "file"));
        run(r, "/tmp/tool299", 42);
    }
    std::ifstream in(disk, std::ios::binary);
    EXPECT_EQ(image, std::string(std::istreambuf_iterator<char>(in), {}));
    in.close();
    Runtime r;
    image[4096 + 8192 + 144] ^= 1;
    std::ofstream(disk, std::ios::binary) << image;
    EXPECT_FALSE(r.mount(disk, changes).empty());
    image[4096 + 8192 + 144] ^= 1;
    std::ofstream(disk, std::ios::binary) << image;
    std::ofstream(changes, std::ios::binary | std::ios::app) << "broken";
    EXPECT_FALSE(r.mount(disk, changes).empty());
    EXPECT_FALSE(r.mounted());
    fs::remove_all(dir);
}

TEST(Aux68k, LargeUfsFiles)
{
    namespace fs = std::filesystem;
    auto dir = fs::temp_directory_path() / ("large-aux-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(fs::create_directory(dir));
    auto disk = (dir / "disk").string(), changes = (dir / "changes").string();
    // Sparse executable. The last single-indirect block and the first
    // double-indirect block contain the sentinel. Everything else is a hole.
    auto image = ufsFixture();
    constexpr unsigned base = 4096, inode = base + 24 * 1024 + 3 * 128;
    constexpr unsigned boundary = (12 + 2048) * 8192;
    image.resize(base + 320 * 1024);
    put(image, 524, 640);
    put(image, base + 8192 + 36, 320);
    put(image, inode + 12, boundary + 8192);
    put(image, inode + 88, 280);
    put(image, inode + 92, 288);
    put(image, base + 280 * 1024 + 2047 * 4, 304);
    put(image, base + 288 * 1024, 296);
    put(image, base + 296 * 1024, 312);
    image.replace(base + 312 * 1024 - 3, 6, "abcdef");
    std::ofstream(disk, std::ios::binary) << image;

    // open("/old", flags), seek, read or write, echo the read buffer, exit.
    auto io = [](Runtime &r, unsigned pos, unsigned flags, bool write) {
        auto code = program({
            0x4878, flags, 0x4878, 0x2000, 0x42a7, 0x7005, 0x4e40,
            0x42a7, 0x2f3c, pos >> 16, pos & 65535, 0x2f00, 0x42a7, 0x7013, 0x4e40,
            0x4878, write ? 2u : 6u, 0x4878, 0x2010, 0x4878, 3, 0x42a7,
            write ? 0x7004u : 0x7003u, 0x4e40,
            0x2f7c, 0, 1, 4, 0x7004, 0x4e40,
            0x42a7, 0x42a7, 0x7001, 0x4e40});
        code.resize(88 + 0x2020 - 0xa8);
        put(code, 24, code.size() - 88);
        put(code, 64, code.size() - 88);
        code.replace(88 + 0x2000 - 0xa8, 4, "/old");
        code.replace(88 + 0x2010 - 0xa8, 2, "XY");
        EXPECT_TRUE(r.put("/io", code));
        EXPECT_EQ("", r.start({"/io"}));
        r.run(64);
        EXPECT_EQ(0, r.status()) << r.error();
        return r.output();
    };
    {
        Runtime r;
        ASSERT_EQ("", r.mount(disk, changes));
        ASSERT_EQ("", r.start({"/old"}));
        r.run(16);
        EXPECT_EQ(42, r.status());
        EXPECT_EQ("abcdef", io(r, boundary - 3, 0, false));
        EXPECT_EQ(std::string(6, 0), io(r, 2 << 20, 0, false));
        io(r, boundary - 1, 2, true);
        ASSERT_EQ("", r.sync());
        EXPECT_LT(fs::file_size(changes), 3 * 8192 + 512);
    }
    {
        Runtime r;
        ASSERT_EQ("", r.mount(disk, changes));
        EXPECT_EQ("abXYef", io(r, boundary - 3, 0, false));
        io(r, 0x70000000, 0x201, true); // truncate, then seek and extend
        ASSERT_EQ("", r.sync());
        EXPECT_LT(fs::file_size(changes), 9000u);
    }
    {
        Runtime r;
        ASSERT_EQ("", r.mount(disk, changes));
        EXPECT_EQ(std::string(6, 0), io(r, boundary - 3, 0, false));
        EXPECT_EQ(std::string("\0\0\0\0XY", 6), io(r, 0x70000000 - 4, 0, false));
        io(r, 0, 9, true); // append even though the offset is zero
        EXPECT_EQ(std::string("\0\0XYXY", 6), io(r, 0x70000000 - 2, 0, false));
    }
    fs::remove_all(dir);
}

TEST(Aux68k, RejectInvalidImages)
{
    Runtime r;
    auto image = program({0x60fe});
    for (size_t n = 0; n < image.size(); ++n)
    {
        ASSERT_TRUE(r.put("/short", image.substr(0, n)));
        EXPECT_FALSE(r.start({"/short"}).empty());
    }
    put(image, 60, 0xfffffffe);
    ASSERT_TRUE(r.put("/bad", image));
    EXPECT_FALSE(r.start({"/bad"}).empty());
    EXPECT_FALSE(r.running());
}

TEST(Aux68k, TrapErrorReturnsThroughCarry)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", program({
                                   0x4878, 99, 0x42a7, 0x7006, 0x4e40, // close(99)
                                   0x6502, 0x7000,                     // carry set? keep errno
                                   0x2f00, 0x42a7, 0x7001, 0x4e40      // exit(d0)
                               })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(10);
    EXPECT_EQ(9, r.status()) << r.error();
}

TEST(Aux68k, TerminalDetectionOnDuplicatedOutput)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", program({
        0x4878, 1, 0x42a7, 0x7029, 0x4e40, // dup(stdout)
        0x4878, 0x2000, 0x2f3c, 0x4012, 0x5401, 0x2f00, 0x42a7,
        0x7036, 0x4e40, // ioctl(dup, TCGETA, buf)
        0x2f00, 0x42a7, 0x7001, 0x4e40 // exit(result or errno)
    })));
    ASSERT_EQ("", r.start({"/test"}, Runtime::Stdio::Terminal));
    r.run(10);
    EXPECT_EQ(0, r.status()) << r.error();
    ASSERT_EQ("", r.start({"/test"}));
    r.run(10);
    EXPECT_EQ(25, r.status()) << r.error(); // ENOTTY on automation streams
}

TEST(Aux68k, BlockAndResume)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", program({
                                   0x4878, 1, 0x4878, 0x2000, 0x42a7, 0x42a7, 0x7003, 0x4e40, // read(0,buf,1)
                                   0x52af, 4, 0x7004, 0x4e40, // write(1,buf,1)
                                   0x2040, 0x7001, 0x4e4f     // trap 15: exit(a0 = bytes written)
                               })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(10);
    ASSERT_TRUE(r.running());
    EXPECT_TRUE(r.output().empty());
    r.input("Q");
    r.run(10);
    EXPECT_EQ("Q", r.output());
    EXPECT_EQ(1, r.status()) << r.error();
}

// The parent waits for a byte on stdin before draining the pipe in
// 257-byte reads. The child sends a marker only after its one write
// has returned the full count. No host timing or private files needed.
TEST(AuxScheduler, PipeBackpressure)
{
    for (bool vectored : {false, true})
    {
        SCOPED_TRACE(vectored);
        auto image = program({
            0x702a, 0x4e4f, 0x7002, 0x4e4f, 0x4a01, 0x6736, // pipe(3,4), fork
            0x307c, 3, 0x7006, 0x4e4f, // child closes reader
            0x307c, 4, 0x223c, 0, vectored ? 0x2000u : 0x3000u,
            0x327c, vectored ? 2u : 0x4003u, vectored ? 0x706bu : 0x7004u, 0x4e4f,
            0x0c80, 0, 0x4003, 0x6668, // require 16387 bytes
            0x307c, 1, 0x223c, 0, 0x3000, 0x327c, 1, 0x7004, 0x4e4f, 0x604e, // marker
            0x307c, 4, 0x7006, 0x4e4f, // parent closes writer
            0x91c8, 0x223c, 0, 0x2010, 0x327c, 1, 0x7003, 0x4e4f, // read stdin
            0x243c, 0, 0x8000, // destination
            0x307c, 3, 0x2202, 0x327c, 257, 0x7003, 0x4e4f, 0x6526,
            0xd480, 0x4a80, 0x66ea, // advance and loop to EOF
            0x0c82, 0, 0xc003, 0x6618, // require exact end
            0x307c, 1, 0x223c, 0, 0x8000, 0x327c, 0x4003, 0x7004, 0x4e4f,
            0x91c8, 0x7001, 0x4e4f, 0x4afc // exit(0) or illegal
        });
        constexpr size_t vec = 88 + 0x2000 - 0xa8;
        image.resize(vec + 0x1000);
        // The first pipeful ends inside the second vector.
        put(image, vec, 0x3000);
        put(image, vec + 4, 8191);
        put(image, vec + 8, 0x3000 + 8191);
        put(image, vec + 12, 8196);
        std::string payload;
        for (int i = 0; i < 0x4003; ++i) payload += char(i + i / 257);
        image += payload;
        put(image, 24, image.size() - 88);
        put(image, 64, image.size() - 88);
        Runtime r;
        ASSERT_TRUE(r.put("/test", image));
        ASSERT_EQ("", r.start({"/test"}));
        r.run(128);
        ASSERT_TRUE(r.running());
        EXPECT_FALSE(r.runnable());
        ASSERT_TRUE(r.output().empty()) << "writer returned before the reader ran";
        ASSERT_TRUE(r.input("x"));
        for (int i = 0; i < 256 && r.runnable(); ++i) r.run(8, 1);
        ASSERT_EQ(0, r.status()) << r.error();
        EXPECT_EQ(payload.substr(0, 1) + payload, r.output());
    }
}

TEST(AuxScheduler, PipeReaderExit)
{
    // With a SIGCLD handler, the signal interrupts the blocked write.
    // Otherwise the retry sees the last reader has closed (EPIPE).
    // A large request returns its accepted prefix. A two-byte write
    // with only one byte free must park without transferring anything.
    auto check = [](bool handler, bool large) {
        SCOPED_TRACE(handler);
        SCOPED_TRACE(large);
        Runtime r;
        ASSERT_TRUE(r.put("/test", program({
            0x702a, 0x4e4f, 0x31fc, 0x4e75, 0x2100, // pipe, RTS handler
            0x307c, 18, 0x223c, 0, handler ? 0x2100u : 0u, 0x7030, 0x4e4f,
            0x7002, 0x4e4f, 0x4a01, 0x6716, // fork
            0x91c8, 0x223c, 0, 0x2104, 0x327c, 1, 0x7003, 0x4e4f, // wait for stdin
            0x91c8, 0x7001, 0x4e4f, // child exits
            0x307c, 3, 0x7006, 0x4e4f, // parent closes reader
            0x307c, 4, 0x223c, 0, 0x3000, 0x327c, large ? 8193u : 8191u, 0x7004, 0x4e4f,
            0x6522, 0x0c80, 0, large ? 8192u : 8191u, 0x661a, // carry clear
            0x307c, 4, 0x223c, 0, 0x3000, 0x327c, 2, 0x7004, 0x4e4f,
            0x6406, 0x2040, 0x7001, 0x4e4f, 0x4afc // exit(errno)
        })));
        ASSERT_EQ("", r.start({"/test"}));
        r.run(64);
        ASSERT_TRUE(r.running());
        ASSERT_FALSE(r.runnable());
        ASSERT_TRUE(r.input("x"));
        r.run(64);
        EXPECT_EQ(handler && !large ? 4 : 32, r.status()) << r.error();
    };
    for (bool handler : {false, true})
        for (bool large : {false, true})
            check(handler, large);
}

// Four fork generations fill all 16 slots. Each task writes its own PID
// once per syscall. After startup, every 16 writes must visit every task,
// even if a budget ends part way through the list.
TEST(AuxScheduler, FullTableFairness)
{
    Runtime r;
    ASSERT_TRUE(r.put("/writers", program({
        0x7603, 0x7002, 0x4e40, 0x51cb, 0xfffa, // fork four times
        0x4878, 1, 0x4878, 0x2000, 0x4878, 1, 0x42a7,
        0x7014, 0x4e40, 0x11c0, 0x2000,         // getpid, save byte
        0x7004, 0x4e40, 0x60fa})));              // write(1,buf,1), repeat
    ASSERT_EQ("", r.start({"/writers"}));
    r.run(256);
    ASSERT_TRUE(r.running()) << r.error();
    r.output(); // discard uneven startup rounds
    std::string cycle;
    for (unsigned i = 0; i < 32; ++i)
        for (unsigned budget : {1, 7, 8, 9, 15, 16, 17, 127, 128, 129})
        {
            r.run(256, budget);
            auto bytes = r.output();
            ASSERT_EQ(budget, bytes.size()) << r.error();
            for (unsigned char pid : bytes)
            {
                ASSERT_GE(pid, 1);
                ASSERT_LE(pid, 16);
                ASSERT_EQ(std::string::npos, cycle.find(char(pid))) << "duplicate PID " << int(pid);
                cycle += char(pid);
                if (cycle.size() == 16) cycle.clear();
            }
        }
}

// Stop at write before FSINH. The next run gets exactly one slice, with
// no disk access, startup or logging inside the measured guest work.
int fpuSlice(bool large)
{
    Runtime r;
    auto guest = program({
        0x7000, 0x103c, 0x00a0, 0xf200, 0x9000, // FPCR $A0, round down
        0xf23c, 0x5400, large ? 0x4247u : 0x3ff0u, large ? 0x4876u : 0u,
        large ? 0xe800u : 0u, 0,                 // FMOVE.D #2e11 or #1,FP0
        0x11fc, 'F', 0x2000, 0x4878, 1, 0x4878, 0x2000, 0x4878, 1, 0x42a7,
        0x7004, 0x4e40,                         // write marker
        0xf200, 0x0082,                         // FSINH.X FP0,FP1
        0x307c, 42, 0x7001, 0x4e4f});           // exit(42)
    if (!r.put("/fpu", guest) || !r.start({"/fpu"}).empty()) return 1;
    r.run(1, 1);
    if (r.output() != "F" || !r.running()) return 2;
    if (large)
    {
        std::puts("ENTER FSINH 2e11");
        std::fflush(stdout);
    }
    r.run(1, 1);
    if (large)
    {
        std::puts("RETURN FSINH");
        std::fflush(stdout);
    }
    return r.status() == 42 ? 0 : 3;
}

TEST(AuxScheduler, FpuSliceControl)
{
    EXPECT_EQ(0, fpuSlice(false));
}

// Neither the syscall nor the number of children buys another budget.
// The first turn ends just after fork. The next single slice belongs
// to the child, even though the parent remains runnable.
TEST(Aux68k, SharedSliceBudget)
{
    Runtime r;
    ASSERT_TRUE(r.put("/fork", program({
        0x7002, 0x4e40, 0x4a01, 0x6700, 0x001c,
        0x11fc, 'X', 0x2000, // child writes a marker
        0x4878, 1, 0x4878, 0x2000, 0x4878, 1, 0x42a7, 0x7004, 0x4e40,
        0x60fe, 0x7014, 0x4e40, 0x60fa})));
    ASSERT_EQ("", r.start({"/fork"}));
    r.run(256, 1);
    EXPECT_EQ("", r.output());
    r.run(256, 1);
    EXPECT_EQ("X", r.output());
    EXPECT_TRUE(r.running());
    EXPECT_TRUE(r.error().empty());
}

std::string busyWriter()
{
    return program({
        0x11fc, 'X', 0x2000,
        0x4878, 1, 0x4878, 0x2000, 0x4878, 1, 0x42a7,
        0x343c, 6000, 0x51ca, 0xfffe, // DBRA before every write
        0x7004, 0x4e40, 0x60f2});
}

TEST(Aux68k, SyscallsCannotEvadeSliceBudget)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", busyWriter()));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(256);
    auto bytes = r.output();
    EXPECT_FALSE(bytes.empty());
    EXPECT_LT(bytes.size(), 128u);
    EXPECT_TRUE(r.running());
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
// The echo machine parks on an empty read after every byte. Withdraw
// and resubmit its CPU-bound peer while the same worker serves both.
TEST(AuxScheduler, RepeatedHandoffAndWakeup)
{
    Runtime busy, echo;
    ASSERT_TRUE(busy.put("/busy", busyWriter()));
    ASSERT_TRUE(echo.put("/echo", program({
        0x4878, 1, 0x4878, 0x2000, 0x42a7, 0x42a7,
        0x42af, 4, 0x7003, 0x4e40, 0x4a80, 0x670a, // read, exit on EOF
        0x52af, 4, 0x7004, 0x4e40, 0x60ea,         // write, repeat
        0x91c8, 0x7001, 0x4e4f})));
    ASSERT_EQ("", echo.start({"/echo"}));
    aux68k::Worker worker;
    for (unsigned i = 0; i <= 64; ++i)
    {
        SCOPED_TRACE(i);
        if (!busy.running())
            ASSERT_EQ("", busy.start({"/busy"}));
        worker.submit(busy);
        const bool eof = i == 64;
        const std::string input = eof ? "" : std::string(1, char(i));
        ASSERT_TRUE(echo.input(input, eof));
        worker.submit(echo);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (worker.owns(echo) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ASSERT_FALSE(worker.owns(echo)) << "echo starved";
        ASSERT_EQ(input, echo.output());
        ASSERT_EQ(!eof, echo.running()) << echo.error();
        ASSERT_FALSE(echo.runnable());
        worker.take(busy);
        ASSERT_FALSE(worker.owns(busy));
        ASSERT_TRUE(busy.running()) << busy.error();
        ASSERT_FALSE(busy.output().empty()) << "writer starved";
        if (i % 4 == 0) busy.stop();
    }
    EXPECT_EQ(0, echo.status());
}

TEST(Aux68k, WorkerWhileCallerBlocked)
{
    Runtime spin, job;
    ASSERT_TRUE(spin.put("/spin", program({0x60fe})));
    ASSERT_TRUE(job.put("/read", program({
        0x4878, 1, 0x4878, 0x2000, 0x42a7, 0x42a7, 0x7003, 0x4e40,
        0x2040, 0x7001, 0x4e4f})));
    ASSERT_EQ("", spin.start({"/spin"}));
    ASSERT_EQ("", job.start({"/read"}));
    aux68k::Worker worker;
    worker.submit(spin);
    worker.submit(job);
    // No CPU slice hook, event pump or poll request on the calling thread.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(worker.owns(job));
    worker.take(job);
    EXPECT_TRUE(job.running());
    EXPECT_FALSE(job.runnable());
    ASSERT_TRUE(job.input("X"));
    worker.submit(job);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    worker.take(job);
    EXPECT_EQ(1, job.status());
    worker.take(spin);
    EXPECT_TRUE(spin.running());
    spin.stop();
}
#endif

TEST(Aux68k, ChildRunsWhileParentSpins)
{
    Runtime r;
    ASSERT_TRUE(r.put(
        "/fork", program({0x7002, 0x4e40, 0x4a01, 0x6602, // fork, child sees nonzero D1
                          0x60fe,                         // parent spins without syscalls
                          0x11fc, 'X', 0x2000,            // move.b #'X',$2000
                          0x4878, 1, 0x4878, 0x2000, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, 0x7001, 0x4e40})));
    ASSERT_EQ("", r.start({"/fork"}));
    r.run(8);
    EXPECT_TRUE(r.running());
    EXPECT_EQ("X", r.output());
    EXPECT_TRUE(r.error().empty());
}

TEST(Aux68k, WaitAndPrivateMemory)
{
    Runtime r;
    ASSERT_TRUE(
        r.put("/fork", program({0x11fc, 42,     0x2000, 0x7002, 0x4e40, 0x4a01, 0x6710, 0x11fc, 7,
                                0x2000, 0x4878, 5,      0x42a7, 0x7001, 0x4e40, // child exit(5)
                                0x7007, 0x4e40,                                 // wait: d1 = 5 << 8
                                0x7000, 0x1038, 0x2000,                         // read the parent byte
                                0x0c81, 0,      0x0500, 0x6702, 0x7000, 0x2f00, 0x42a7, 0x7001, 0x4e40})));
    ASSERT_EQ("", r.start({"/fork"}));
    r.run(10);
    EXPECT_EQ(42, r.status()) << r.error();
}

TEST(Aux68k, RejectInvalidSyscallBuffer)
{
    Runtime r;
    auto image = program({
        0x4878, 2, 0x4878, 0xffff, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write spans 32-bit wrap
        0x2f00, 0x42a7, 0x7001, 0x4e40                                // exit(errno)
    });
    ASSERT_TRUE(r.put("/test", image));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(10);
    EXPECT_EQ(14, r.status()) << r.error();
    EXPECT_TRUE(r.output().empty());
}

TEST(Aux68k, MissingLibraryAndRetry)
{
    Runtime r;
    auto image = program({0x4878, 23, 0x42a7, 0x7001, 0x4e40});
    image.insert(88, 40, 0);
    put(image, 2, 2, 2);
    put(image, 68, 128);
    put(image, 104, 8);
    put(image, 108, image.size());
    put(image, 124, 0x200);
    image.append("/lib", 4).append(4, 0);
    ASSERT_TRUE(r.put("/test", image));
    EXPECT_EQ("missing file: /lib", r.start({"/test"}));
    auto library = program({0x4e75});
    put(library, 60, 0x47f00000);
    ASSERT_TRUE(r.put("/lib", library));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(10);
    EXPECT_EQ(23, r.status()) << r.error();
}

// The guest sees a character device, not a regular file in the session.
// Place the fixture strings at fixed addresses in this tiny COFF text section.
static std::string ptyProgram(std::initializer_list<unsigned> words)
{
    auto image = program(words);
    auto fixture = [&](size_t addr, const std::string &bytes) {
        image.resize(88 + addr - 0xa8);
        image += bytes;
    };
    fixture(0x400, "/dev/ptyC1");
    fixture(0x410, "/dev/ttyC1");
    fixture(0x420, "ab\177c\rd\r");
    put(image, 24, image.size() - 88);
    put(image, 64, image.size() - 88);
    return image;
}

TEST(Aux68k, PtyLineEditingAndHangup)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", ptyProgram({
        0x42a7, 0x4878, 2, 0x4878, 0x0400, 0x42a7, 0x7005, 0x4e40, // open master = 3
        0x42a7, 0x4878, 2, 0x4878, 0x0410, 0x42a7, 0x7005, 0x4e40, // slave = 4
        0x4878, 7, 0x4878, 0x0420, 0x4878, 3, 0x42a7, 0x7004, 0x4e40,
        0x4878, 32, 0x4878, 0x2000, 0x4878, 4, 0x42a7, 0x7003, 0x4e40, // one cooked line
        0x2f00, 0x4878, 0x2000, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // to stdout
        0x4878, 3, 0x4878, 0x2000, 0x4878, 4, 0x42a7, 0x7004, 0x4e40, // to master
        0x4878, 4, 0x42a7, 0x7006, 0x4e40, // close slave before draining master
        0x4878, 32, 0x4878, 0x2000, 0x4878, 3, 0x42a7, 0x7003, 0x4e40,
        0x2f00, 0x4878, 0x2000, 0x4878, 1, 0x42a7, 0x7004, 0x4e40,
        0x4878, 1, 0x4878, 0x2000, 0x4878, 3, 0x42a7, 0x7003, 0x4e40, // drained master
        0x6502, 0x7000, // BCS past MOVEQ only for an error
        0x2f00, 0x42a7, 0x7001, 0x4e40
    })));
    for (int pass = 0; pass < 2; ++pass)
    {
        ASSERT_EQ("", r.start({"/test"}));
        r.run(64);
        EXPECT_EQ(5, r.status()) << r.error();
        EXPECT_EQ("ac\nab\b \bc\r\nd\r\nac\r\n", r.output());
    }
}

TEST(Aux68k, PtySelectDoesNotExposeAnUnfinishedLine)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", ptyProgram({
        0x42a7, 0x4878, 2, 0x4878, 0x0400, 0x42a7, 0x7005, 0x4e40,
        0x42a7, 0x4878, 2, 0x4878, 0x0410, 0x42a7, 0x7005, 0x4e40,
        0x4878, 2, 0x4878, 0x0420, 0x4878, 3, 0x42a7, 0x7004, 0x4e40,
        0x21fc, 0, 24, 0x2000, // both descriptors in the read mask
        0x4878, 0x2010, 0x42a7, 0x42a7, 0x4878, 0x2000, 0x4878, 5, 0x42a7, 0x7052, 0x4e40,
        0x2f38, 0x2000, 0x42a7, 0x7001, 0x4e40
    })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(32);
    EXPECT_EQ(8, r.status()) << r.error(); // master echo only
}

TEST(Aux68k, PtyHangupOnLastMasterClose)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", ptyProgram({
        0x42a7, 0x4878, 2, 0x4878, 0x0400, 0x42a7, 0x7005, 0x4e40, // master = 3
        0x42a7, 0x4878, 2, 0x4878, 0x0410, 0x42a7, 0x7005, 0x4e40, // slave = 4
        0x307c, 3, 0x7029, 0x4e4f, // dup(3) = 5
        0x307c, 3, 0x7006, 0x4e4f, // first close must not hang up
        0x307c, 1, 0x223c, 0, 0x0420, 0x327c, 1, 0x7004, 0x4e4f, // write "a"
        0x307c, 5, 0x7006, 0x4e4f, // final close sends SIGHUP
        0x4afc
    })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(32);
    EXPECT_EQ("a", r.output());
    EXPECT_EQ(129, r.status()) << r.error();
}

TEST(Aux68k, KillGuestGroupAndProbeAfterWait)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", program({
        0x7002, 0x4e4f, 0x4a01, 0x670a, // fork, parent skips the child
        0x203c, 0, 146, 0x4e4f, // child starts group 2
        0x60fe, // spin in user mode
        0x307c, 0xfffe, 0x7200, 0x7025, 0x4e4f, // kill(-2, 0)
        0x6402, 0x4afc, // success
        0x307c, 0xfffe, 0x7209, 0x7025, 0x4e4f, // kill(-2, SIGKILL)
        0x7007, 0x4e4f, 0x0c81, 0, 9, 0x6702, 0x4afc, // wait status
        0x307c, 2, 0x7200, 0x7025, 0x4e4f, // kill(2, 0)
        0x6502, 0x4afc, 0x2040, 0x7001, 0x4e4f // exit(errno)
    })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(64);
    EXPECT_EQ(3, r.status()) << r.error(); // ESRCH
}

TEST(Aux68k, ChildSignalInterruptsReadAndRestoresCarry)
{
    // Install a handler which records signo and clobbers D0/CCR before RTS.
    // Parent parks in read before the child exits. No input can wake it.
    Runtime r;
    ASSERT_TRUE(r.put("/test", program({
        0x21fc, 0x21ef, 4, 0x2100, 0x21fc, 0x2010, 0x7000, 0x2104, 0x31fc, 0x4e75, 0x2108,
        0x307c, 18, 0x223c, 0, 0x2100, 0x7030, 0x4e4f, // signal(SIGCLD, $2100)
        0x7002, 0x4e4f, 0x4a01, 0x670a, // fork
        0x7014, 0x4e4f, 0x91c8, 0x7001, 0x4e4f, // child yields at getpid, then exits
        0x91c8, 0x223c, 0, 0x2000, 0x327c, 1, 0x7003, 0x4e4f, // read(0, $2000, 1)
        0x6502, 0x4afc, 0x0c80, 0, 4, 0x6702, 0x4afc, // carry and EINTR
        0x2078, 0x2010, 0x7001, 0x4e4f // exit(saved signo)
    })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(32);
    EXPECT_EQ(18, r.status()) << r.error();
}

TEST(Aux68k, MaskedPtyInterruptReturnsToSameProcess)
{
    Runtime r;
    ASSERT_TRUE(r.put("/test", ptyProgram({
        0x42a7, 0x4878, 2, 0x4878, 0x0400, 0x42a7, 0x7005, 0x4e40,
        0x42a7, 0x4878, 2, 0x4878, 0x0410, 0x42a7, 0x7005, 0x4e40,
        0x21fc, 0x52b8, 0x2010, 0x2100, 0x31fc, 0x4e75, 0x2104, // increment counter, RTS
        0x307c, 2, 0x223c, 0, 0x2100, 0x7030, 0x4e4f, // signal(SIGINT, $2100)
        0x203c, 0, 130, 0x4e4f, // block SIGINT
        0x11fc, 3, 0x2000, 0x4878, 1, 0x4878, 0x2000, 0x4878, 3, 0x42a7,
        0x7004, 0x4e40, 0x7004, 0x4e40, // two VINTR bytes coalesce
        0x4ab8, 0x2010, 0x6702, 0x4afc, // no handler yet
        0x91c8, 0x203c, 0, 131, 0x4e4f, // unblock
        0x7004, 0x4e40, // again after sigcleanup restored the mask
        0x2078, 0x2010, 0x7001, 0x4e4f
    })));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(64);
    EXPECT_EQ(2, r.status()) << r.error();
}

TEST(Aux68k, ForkSharesOpenFilePosition)
{
    Runtime r;
    // Prepare read(3, $2000, 1) before fork. The child consumes the first
    // byte. After wait the parent must see the second, even in a new core.
    auto image = program({
        0x21fc, 0x2f66, 0,      0x2100,                 // "/f" at $2100
        0x42a7, 0x4878, 0x2100, 0x42a7, 0x7005, 0x4e40, // open
        0x4878, 1,      0x4878, 0x2000, 0x4878, 3,
        0x42a7, 0x7002, 0x4e40, 0x4a01, 0x6708,        // fork, parent skips child
        0x7003, 0x4e40, 0x7001, 0x4e40,                // child: read, exit
        0x7007, 0x4e40, 0x7003, 0x4e40,                // parent: wait, read
        0x7000, 0x1038, 0x2000, 0x2040, 0x7001, 0x4e4f // exit(byte)
    });
    ASSERT_TRUE(r.put("/f", "AB"));
    ASSERT_TRUE(r.put("/test", image));
    ASSERT_EQ("", r.start({"/test"}));
    r.run(20);
    EXPECT_EQ('B', r.status()) << r.error();
}

// High text leaves address zero available for tLOW. Use the same TRAP #0
// stack layout as libmac1_s, including the slot for a return address.
static std::string hybrid(std::initializer_list<unsigned> body, const std::string &coff = {})
{
    auto image = program({
        0x42a7, 0x4878, 2, 0x4879, 0x1000, 0x0100, 0x42a7, 0x7005, 0x4e40, // open uinter0
        0x4878, 0x2000, 0x2f3c, 0x8004, 0x5132, 0x4878, 3, 0x42a7, 0x7036, 0x4e40, // UI_SYNC
        0x4878, 0x180, 0x42a7, 0x2f3c, 0x744c, 0x4f57, 0x4878, 3, 0x42a7, 0x7034, 0x4e40, // shmget
        0x4878, 0x2000, 0x4878, 1, 0x2f00, 0x42a7, 0x42a7, 0x7034, 0x4e40, // shmat
    });
    for (int off : {36, 40, 56, 60}) put(image, off, 0x10000000);
    auto append = [&](std::initializer_list<unsigned> words) {
        for (unsigned w : words)
        {
            image.push_back(w >> 8);
            image.push_back(w);
        }
    };
    if (!coff.empty())
        append({0x4879, 0x1000, 0x0117, 0x2f3c, 0xc00a, 0x513f, 0x4878, 3, 0x42a7, 0x7036, 0x4e40}); // UI_SETCOFFNAME
    append({
        0x4878, 0x2000, 0x2f3c, 0x800a, 0x5125, 0x4878, 3, 0x42a7, 0x7036, 0x4e40, // UI_ATTACHLAYER
        0x4878, 1, 0x2f3c, 0x2000, 0x5101, 0x4878, 3, 0x42a7, 0x7036, 0x4e40, // UI_SET
        0x2a78, 0x0904, 0x7034, 0xa11e, // movea.l CurrentA5,a5; NewPtr(52)
    });
    append(body);
    image.resize(88 + 256);
    image.append("/dev/uinter0\0", 14);
    image.append("\x08/mac/bin", 9);
    if (!coff.empty())
    {
        image.append(10, 0);
        put(image, 88 + 0x117, 1); // pid, path pointer and length
        put(image, 88 + 0x11b, 0x10000121);
        put(image, 88 + 0x11f, coff.size(), 2);
        image.append(coff.c_str(), coff.size() + 1);
    }
    put(image, 64, image.size() - 88);
    put(image, 24, image.size() - 88);
    return image;
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
TEST(Aux68k, WorkerStopsBeforeMacCallbacks)
{
    static std::thread::id sampled;
    sampled = {};
    Runtime job([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, [] {
        sampled = std::this_thread::get_id();
        return Runtime::EventState{};
    }, [](uint16_t, uint8_t (&)[Runtime::qdSize]) { return true; });
    ASSERT_TRUE(job.put("/hybrid", hybrid({0x91c8, 0x7001, 0x4e4f})));
    ASSERT_EQ("", job.start({"/hybrid"}));
    aux68k::Worker worker;
    worker.submit(job);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    worker.take(job);
    ASSERT_TRUE(job.running());
    ASSERT_EQ("COFF", job.coffName());
    EXPECT_FALSE(job.runnable());
    EXPECT_EQ(std::thread::id{}, sampled);
    job.run(32);
    EXPECT_EQ(std::this_thread::get_id(), sampled);
    EXPECT_EQ(0, job.status()) << job.error();
}
#endif

TEST(Aux68k, HybridMemory)
{
    static std::shared_ptr<uint8_t> allocation;
    Runtime r([](uint32_t size) {
        EXPECT_EQ(52u, size);
        allocation.reset(new uint8_t[53](), std::default_delete<uint8_t[]>());
        return allocation;
    });
    for (bool overrun : {false, true})
    {
        auto image = hybrid({
            0x214d, 18,                      // store A5 at the PB's unaligned ioNamePtr
            0x217c, 0x4142, 0x4344, 48,      // last four bytes
            0x117c, 0x45, overrun ? 52u : 51u,
            0x4878, 4, 0x4868, 48, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write(1,ptr+48,4)
            0x2068, 18, 0x2008, 0xe088, 0x2040, 0x7001, 0x4e4f // exit(A5 >> 8) via #15
        });
        ASSERT_TRUE(r.put("/hybrid", image));
        ASSERT_EQ("", r.start({"/hybrid"}));
        r.run(32);
        ASSERT_NE(nullptr, allocation) << r.error();
        EXPECT_EQ(1, allocation.use_count());
        EXPECT_EQ(0, allocation.get()[52]);
        EXPECT_EQ(0x80, allocation.get()[20]);
        if (overrun)
        {
            EXPECT_EQ(139, r.status());
            EXPECT_NE(std::string::npos, r.error().find("unmapped address 00e00034"));
        }
        else
        {
            EXPECT_EQ(128, r.status()) << r.error();
            EXPECT_EQ("ABCE", r.output());
        }
        allocation.reset();
    }
}

TEST(Aux68k, HybridWorkingDirectory)
{
    static std::shared_ptr<uint8_t> pb;
    Runtime r([](uint32_t size) {
        pb.reset(new uint8_t[size](), std::default_delete<uint8_t[]>());
        return pb;
    });
    for (bool badName : {false, true})
    {
        auto image = hybrid({
            0x217c, badName ? 0x2000u : 0x1000u, 0x010e, 18, // Pascal /mac/bin or unmapped
            0x7001, 0xa260, 0x2140, 32, // PBOpenWD, save D0 in unused bytes
            0xa01f,                 // DisposePtr
            0x1010                  // read after dispose must fault
        });
        ASSERT_TRUE(r.put("/mac/bin/test", image));
        ASSERT_EQ("", r.start({"/mac/bin/test"}));
        r.run(32);
        ASSERT_NE(nullptr, pb);
        EXPECT_EQ(1, pb.use_count());
        EXPECT_EQ(0xff, pb.get()[16]);
        EXPECT_EQ(uint8_t(badName ? -50 : -43), pb.get()[17]);
        EXPECT_EQ(pb.get()[17], pb.get()[35]);
        EXPECT_EQ(0, pb.get()[22]);
        EXPECT_EQ(0, pb.get()[23]);
        EXPECT_NE(std::string::npos, r.error().find("unmapped address 00e00000")) << r.error();
        pb.reset();
    }
}

// Check the Pascal result slots as guest code sees them. The first poll
// excludes OS events, so the startup notification must still be pending.
TEST(Aux68k, HybridStartup)
{
    static std::shared_ptr<uint8_t> bytes;
    Runtime r([](uint32_t size) {
        bytes.reset(new uint8_t[size](), std::default_delete<uint8_t[]>());
        return bytes;
    }, [] { return Runtime::EventState{0x12345678, -2, 45, 0x80}; });

    auto image = hybrid({
        0x2448, // save allocation in a2
        0x70ff, 0x2f00, 0x3f3c, 47, 0x42a7, 0xabf9, 0x255f, 32, // attach timer
        0x70ff, 0x2f00, 0x3f3c, 46, 0x42a7, 0xabf9, 0x255f, 36, // begin application
        0x4267, 0x3f3c, 0x13, 0xa88f, 0x355f, 40, // task word
        0x70ff, 0x2f00, 0x3f2a, 40, 0x3f3c, 0x11, 0xa88f, 0x201f, // pass it back
        0x4267, 0x4267, 0x2f0a, 0xa971, 0x355f, 42, // mask 0
        0x4267, 0x3f3c, 0xffff, 0x2f0a, 0xa971, 0x355f, 44, // suspend
        0x4267, 0x3f3c, 0xffff, 0x486a, 16, 0xa971, 0x355f, 46, // null
        0x2578, 0x016a, 48, // low-memory ticks
        0x91c8, 0x7001, 0x4e4f // exit(0)
    });
    ASSERT_TRUE(r.put("/hybrid", image));
    ASSERT_EQ("", r.start({"/hybrid"}));
    r.run(32);
    ASSERT_EQ(0, r.status()) << r.error();
    ASSERT_NE(nullptr, bytes);
    std::string expected(52, 0);
    put(expected, 0, 15, 2);
    put(expected, 2, 0x01000002);
    for (int offset : {0, 16})
    {
        put(expected, offset + 6, 0x12345678);
        put(expected, offset + 10, 0xfffe002d);
        put(expected, offset + 14, 0x80, 2);
    }
    put(expected, 40, 1, 2);
    put(expected, 44, 0x0100, 2);
    put(expected, 48, 0x12345678);
    EXPECT_EQ(expected, std::string(reinterpret_cast<char *>(bytes.get()), 52));
    bytes.reset();
}

TEST(Aux68k, HybridGraf)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t op, uint8_t (&qd)[Runtime::qdSize]) {
        EXPECT_EQ(0xa86e, op);
        // Mark the first two pattern bytes the guest prints.
        qd[178] = 'Q';
        qd[179] = 'D';
        return true;
    });
    auto image = hybrid({
        0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f, // attach timer
        0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f, // begin application
        0x4878, 7, 0x486d, 0xfffc, 0xa86e, // sentinel under InitGraf(&qd.thePort)
        0x241f, 0x2055,                   // pop sentinel, follow A5 to thePort
        0x4878, 2, 0x4868, 0xffe8, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write gray[0..1]
        0x2042, 0x7001, 0x4e4f // exit(sentinel)
    });
    ASSERT_TRUE(r.put("/graf", image));
    ASSERT_EQ("", r.start({"/graf"}));
    r.run(64);
    ASSERT_TRUE(r.running());
    ASSERT_EQ("COFF", r.coffName());
    r.run(64);
    EXPECT_EQ(7, r.status()) << r.error();
    EXPECT_EQ("QD", r.output());
}

TEST(Aux68k, HybridMenuKey)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    });
    auto image = hybrid({
        0x2448, // save NewPtr block in A2
        0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f,
        0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f,
        0x203c, 0, 0x13e, 0xa146, 0x2648, // save original in A3
        0x207c, 0x1000, 0x0118, 0x224a, 0x700c, 0xa02e, // copy patch to A2
        0x204a, 0x203c, 0, 0x13e, 0xa047,
        0x42a7, 0x3f3c, 65, 0xa93e, 0x241f, // MenuKey('A') result
        0x204b, 0x203c, 0, 0x13e, 0xa047,
        0x2042, 0x7001, 0x4e4f
    });
    image.resize(88 + 0x118);
    // Pop return PC and key, write long result 42 and return.
    for (unsigned w : {0x205f, 0x548f, 0x2ebc, 0, 42, 0x4ed0})
    {
        image.push_back(w >> 8);
        image.push_back(w);
    }
    put(image, 64, image.size() - 88);
    put(image, 24, image.size() - 88);
    ASSERT_TRUE(r.put("/menu", image));
    ASSERT_EQ("", r.start({"/menu"}));
    r.run(64);
    EXPECT_EQ(42, r.status()) << r.error();
}

TEST(Aux68k, HybridDefaultDirectory)
{
    static std::shared_ptr<uint8_t> pb;
    Runtime r([](uint32_t size) {
        pb.reset(new uint8_t[size](), std::default_delete<uint8_t[]>());
        return pb;
    });
    auto image = hybrid({
        0x7001, 0xa260,                    // PBOpenWD(nil) opens default directory
        0x3168, 22, 36,                   // retain WD ref for inspection
        0x217c, 0, 0x2100, 18,            // output string
        0x7007, 0xa260,                    // PBGetWDInfo using returned reference
        0x3178, 0x2100, 38,               // retain Pascal volume name
        0x2040, 0x7001, 0x4e4f
    });
    ASSERT_TRUE(r.put("/wd", image));
    ASSERT_EQ("", r.start({"/wd"}));
    r.run(32);
    ASSERT_EQ(0, r.status()) << r.error();
    ASSERT_NE(nullptr, pb);
    std::string expected(52, 0);
    put(expected, 4, 0x0005a260);
    put(expected, 18, 0x2100);
    put(expected, 22, 0xffff, 2);
    put(expected, 32, 0xffff, 2);
    put(expected, 36, 0x8003012f);
    put(expected, 48, 2);
    EXPECT_EQ(expected, std::string(reinterpret_cast<char *>(pb.get()), 52));
    pb.reset();
}

// An AppleSingle v1 container with one TEST resource, ID 7, named "hi".
static std::string resourceFile()
{
    const unsigned fork = 38, map = fork + 24;
    std::string data(map + 53, 0);
    put(data, 0, 0x51600);
    put(data, 4, 0x10000);
    put(data, 24, 1, 2);
    put(data, 26, 2);
    put(data, 30, fork);
    put(data, 34, data.size() - fork);
    put(data, fork, 16);
    put(data, fork + 4, 24);
    put(data, fork + 8, 8);
    put(data, fork + 12, 53);
    put(data, fork + 16, 4);
    data.replace(fork + 20, 4, "read");
    put(data, map + 24, 28, 2);
    put(data, map + 26, 50, 2);
    data.replace(map + 30, 4, "TEST");
    put(data, map + 36, 10, 2);
    put(data, map + 38, 7, 2);
    data.replace(map + 50, 3, "\002hi");
    return data;
}

#ifdef EXECUTOR_TEST_EXT2
// The exit status identifies the executable. Get1Resource reads its % companion.
static void checkExt2Fork(const char *image, const std::string &changes)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t, uint8_t (&)[Runtime::qdSize]) { return true; });
    ASSERT_EQ("", r.mount(image, changes));
    const std::string path = "/tmp/via/../app";
    for (bool sub : {false, true})
    {
        std::string dir = sub ? "/tmp/sub/" : "/tmp/";
        auto file = resourceFile();
        put(file, 0, 0x51607); // AppleDouble
        file.replace(58, 4, sub ? "good" : "root");
        ASSERT_TRUE(r.put(dir + "%app", file));
        ASSERT_TRUE(r.put(dir + "app", hybrid({
            0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f, // attach timer
            0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f, // begin application
            0x486d, 0xfffc, 0xa86e, 0xa912, // InitGraf, InitWindows
            0x42a7, 0x2f3c, 0x5445, 0x5354, 0x3f3c, 7, 0xa81f, // Get1Resource('TEST', 7)
            0x245f, 0x4878, 4, 0x2f12, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write(1,*h,4)
            0x307c, sub ? 42u : 43u, 0x7001, 0x4e4f
        }, path)));
    }
    ASSERT_EQ("", r.start({path}));
    r.run(64);
    r.run(64);
    EXPECT_EQ(42, r.status()) << r.error();
    EXPECT_EQ("good", r.output());
    ASSERT_EQ("", r.sync());
}
#endif

TEST(Aux68k, HybridExitToShell)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t, uint8_t (&)[Runtime::qdSize]) { return true; });
    for (bool bad : {false, true})
    {
        auto image = hybrid({
            0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f,
            0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f,
            0x21fc, 0x206f, 4, 0x3100, // handler reads the first C argument into A0
            0x21fc, 0x7001, 0x4e4f, 0x3104, // exit(signo)
            0x21fc, 0, bad ? 0x3101u : 0x3100u, 0x3000,
            0x307c, 15, 0x223c, 0, 0x3000, 0x93c9, // SIGTERM, action, no old action
            0x203c, 0, 129, 0x4e4f, 0xa9f4, 0x4afc
        });
        ASSERT_TRUE(r.put("/signal", image));
        ASSERT_EQ("", r.start({"/signal"}));
        r.run(64);
        r.run(64);
        r.run(64);
        EXPECT_EQ(bad ? 139 : 15, r.status()) << r.error();
        if (bad) EXPECT_NE(std::string::npos, r.error().find("ExitToShell"));
        else EXPECT_TRUE(r.coffName().empty());
    }
}

TEST(Aux68k, HybridHandleResize)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t, uint8_t (&)[Runtime::qdSize]) { return true; });
    auto image = hybrid({
        0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f,
        0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f,
        0x486d, 0xfffc, 0xa86e, 0xa912,
        0x7004, 0xa122, 0x2448, 0x2250, // NewHandle(4), save master in A2
        0x22bc, 0x4142, 0x4344, 0xa02a, // write ABCD and unlock
        0x7007, 0xa024, 0x204a, 0x70ff, 0xa024, // grow then fail an oversized request
        0x4878, 4, 0x2f12, 0x4878, 1, 0x42a7, 0x7004, 0x4e40,
        0x204a, 0xa025, 0x2040, 0x7001, 0x4e4f // exit(GetHandleSize(original master))
    });
    ASSERT_TRUE(r.put("/grow", image));
    ASSERT_EQ("", r.start({"/grow"}));
    r.run(64);
    r.run(64);
    EXPECT_EQ(7, r.status()) << r.error();
    EXPECT_EQ("ABCD", r.output());
}

TEST(Aux68k, HybridResources)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t, uint8_t (&)[Runtime::qdSize]) { return true; });
    auto image = hybrid({
        0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f,
        0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f,
        0x486d, 0xfffc, 0xa86e, 0xa912, // InitGraf, InitWindows
        0x4267, 0x4879, 0x1000, 0x0117, 0xa997, 0x548f, // OpenResFile
        0x42a7, 0x2f3c, 0x5445, 0x5354, 0x3f3c, 7, 0xa81f, // Get1Resource
        0x201f, 0x6608, 0x3078, 0x0a60, 0x7001, 0x4e4f, // exit(ResErr) if nil
        0x2440, // save master in A2. GetNamedResource("TEST","hi") must return it too.
        0x42a7, 0x2f3c, 0x5445, 0x5354, 0x4879, 0x1000, 0x011b, 0xa9a1,
        0xb5df, 0x6708, 0x307c, 1, 0x7001, 0x4e4f, // fail via exit(nonzero) if different
        0x4878, 4, 0x2f12, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write(1,*h,4)
        0x2f0a, 0xa9a3, // ReleaseResource
        0x2052, 0x7001, 0x4e4f // exit(*oldMaster)
    });
    image.append("\003/:R\002hi", 7);
    put(image, 24, image.size() - 88);
    put(image, 64, image.size() - 88);
    ASSERT_TRUE(r.put("/read", image));
    for (unsigned bad : {0u, 30u, 34u, 38u + 4, 38u + 16, 62u + 24, 62u + 36, 62u + 43})
    {
        auto file = resourceFile();
        if (bad) put(file, bad, 0xffffffff);
        ASSERT_TRUE(r.put("/R", file));
        ASSERT_EQ("", r.start({"/read"}));
        r.run(64);
        r.run(64);
        EXPECT_EQ(bad ? 64 : 0, r.status()) << bad << " " << r.error(); // -192 as exit byte
        EXPECT_EQ(bad ? "" : "read", r.output()) << bad;
    }
}

// A one-entry CODE segment. Execute it, unload it, and reload through
// the original table entry. A bad entry offset must fail before dispatch.
TEST(Aux68k, HybridLoadSeg)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t, uint8_t (&)[Runtime::qdSize]) { return true; });
    auto file = resourceFile();
    file.replace(58, 4, "\x00\x00\x00\x01\x70\x2a\x4e\x75", 8);
    put(file, 34, file.size() - 38);
    put(file, 42, 28);
    put(file, 46, 12);
    put(file, 54, 8);
    file.replace(66 + 30, 4, "CODE");
    ASSERT_TRUE(r.put("/R", file));
    for (bool bad : {false, true})
    {
        auto image = hybrid({
            0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f,
            0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f,
            0x486d, 0xfffc, 0xa86e, 0xa912,
            0x4267, 0x4879, 0x1000, 0x0117, 0xa997, 0x548f,
            0x31fc, 32, 0x934, // CurJTOffset
            0x2b7c, bad ? 8u : 0u, 0x3f3c, 32,
            0x2b7c, 7, 0xa9f0, 36,
            0x4ead, 34, 0x486d, 34, 0xa9f1,
            0x7000, 0x4ead, 34, 0x2040, 0x7001, 0x4e4f
        });
        image.append("\003/:R", 4);
        put(image, 24, image.size() - 88);
        put(image, 64, image.size() - 88);
        ASSERT_TRUE(r.put("/seg", image));
        ASSERT_EQ("", r.start({"/seg"}));
        r.run(64);
        r.run(64);
        EXPECT_EQ(bad ? 139 : 42, r.status()) << r.error();
        if (bad) EXPECT_NE(std::string::npos, r.error().find("trap a9f0"));
    }
}

TEST(Aux68k, HybridOpenPort)
{
    Runtime r([](uint32_t size) {
        return std::shared_ptr<uint8_t>(new uint8_t[size](), std::default_delete<uint8_t[]>());
    }, nullptr, [](uint16_t op, uint8_t (&data)[Runtime::qdSize]) {
        if (op == 0xa86f)
        {
            const uint8_t regions[] = {
                0, 10, 0, 0, 0, 0, 1, 224, 2, 128,
                0, 10, 128, 1, 128, 1, 127, 255, 127, 255
            };
            std::copy_n(regions, sizeof regions, data + Runtime::portSize);
        }
        return true;
    });
    for (bool bad : {false, true})
    {
        auto image = hybrid({
            0x42a7, 0x3f3c, 47, 0x42a7, 0xabf9, 0x588f,
            0x42a7, 0x3f3c, 46, 0x42a7, 0xabf9, 0x588f,
            0x486d, 0xfffc, 0xa86e, 0xa912,
            0x486d, 0xf1cc, 0xa86e, // nested InitGraf, thePort at A5 - $e34
            0x4879, bad ? 0x2000u : 0u, 0x3000, 0xa86f,
            0x2055, 0x2050, 0x2268, 24, // follow A5 to current port and visRgn
            0x4878, 10, 0x2f11, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write(1,*vis,10)
            0x2055, 0x2050, 0x2268, 28,
            0x4878, 10, 0x2f11, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write(1,*clip,10)
            0x91c8, 0x7001, 0x4e4f
        });
        ASSERT_TRUE(r.put("/port", image));
        ASSERT_EQ("", r.start({"/port"}));
        r.run(64);
        r.run(64);
        if (bad)
        {
            EXPECT_EQ(139, r.status());
            EXPECT_NE(std::string::npos, r.error().find("trap a86f"));
            EXPECT_TRUE(r.output().empty());
            continue;
        }
        ASSERT_EQ(0, r.status()) << r.error();
        std::string expected(20, 0);
        put(expected, 0, 10, 2);
        put(expected, 6, 0x01e00280);
        put(expected, 10, 10, 2);
        put(expected, 12, 0x80018001);
        put(expected, 16, 0x7fff7fff);
        EXPECT_EQ(expected, r.output());
    }
}
} // namespace

// Only the watchdog invokes the pathological input. Running the gtests
// directly, even with a wildcard filter, must always be safe.
int main(int argc, char **argv)
{
    if (argc == 2 && std::string(argv[1]) == "--probe-fsinh")
    {
        if (fpuSlice(false) != 0) return 1;
        return fpuSlice(true);
    }
#ifndef __EMSCRIPTEN__
    // tools/aux311/commands.py runs each trusted guest program in its
    // own process. Never parse a catalogue path as shell source.
    if (argc == 5 && std::string(argv[1]) == "--probe-command")
    {
        Runtime r;
        if (!r.mount(argv[2], argv[3]).empty() ||
            !r.start({"/bin/sh", "-c", "exec \"$0\"", argv[4]}).empty())
            return 1;
        r.input("", true);
        for (int i = 0; i < 160 && r.runnable(); ++i)
        {
            r.run(256, 512);
            r.output();
        }
        std::printf("%d\n", r.status());
        return 0;
    }
#endif
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
