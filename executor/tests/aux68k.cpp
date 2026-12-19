// Tiny big-endian COFF images. No System, Apple binaries, guest compiler or ROM.
#include "../core/aux68k/runtime.h"
#include <gtest/gtest.h>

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
} // namespace
