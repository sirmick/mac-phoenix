// Tiny big-endian COFF images. No System, Apple binaries, guest compiler or ROM.
#include "../core/aux68k/runtime.h"
#include <gtest/gtest.h>
#include <algorithm>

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
static std::string hybrid(std::initializer_list<unsigned> body)
{
    auto image = program({
        0x42a7, 0x4878, 2, 0x4879, 0x1000, 0x0100, 0x42a7, 0x7005, 0x4e40, // open uinter0
        0x4878, 0x2000, 0x2f3c, 0x8004, 0x5132, 0x4878, 3, 0x42a7, 0x7036, 0x4e40, // UI_SYNC
        0x4878, 0x180, 0x42a7, 0x2f3c, 0x744c, 0x4f57, 0x4878, 3, 0x42a7, 0x7034, 0x4e40, // shmget
        0x4878, 0x2000, 0x4878, 1, 0x2f00, 0x42a7, 0x42a7, 0x7034, 0x4e40, // shmat
        0x4878, 0x2000, 0x2f3c, 0x800a, 0x5125, 0x4878, 3, 0x42a7, 0x7036, 0x4e40, // UI_ATTACHLAYER
        0x4878, 1, 0x2f3c, 0x2000, 0x5101, 0x4878, 3, 0x42a7, 0x7036, 0x4e40, // UI_SET
        0x2a78, 0x0904, 0x7034, 0xa11e, // movea.l CurrentA5,a5; NewPtr(52)
    });
    for (int off : {36, 40, 56, 60}) put(image, off, 0x10000000);
    for (unsigned w : body)
    {
        image.push_back(w >> 8);
        image.push_back(w);
    }
    image.resize(88 + 256);
    image.append("/dev/uinter0\0", 14);
    image.append("\x08/mac/bin", 9);
    put(image, 64, image.size() - 88);
    put(image, 24, image.size() - 88);
    return image;
}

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
        0x2440, 0x4878, 4, 0x2f12, 0x4878, 1, 0x42a7, 0x7004, 0x4e40, // write(1,*h,4)
        0x2f0a, 0xa9a3, 0x2052, 0x7001, 0x4e4f // release, exit(*h)
    });
    image.append("\003/:R", 4);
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
