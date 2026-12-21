// Opt-in, long-running integration test on a private A/UX 3.1.1 disk.
// Native ext2 leaves a separate XOVL with the stage 3 tools. UFS keeps
// its temporary changes in memory.
#include "../core/aux68k/runtime.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace
{
using Stage = std::map<std::string, std::string>;
const std::string source = "/usr/local/src/gcc-2.8.1";
const std::string setup = "cd " + source + " || exit 1\n"
    "PATH=/usr/local/bin:/bin:/usr/bin:/etc; export PATH\n";
// The traditional compiler cannot expand the obstack_free macro in
// c-iterate.c. GCC provides the same operation as a callable function.
const std::string appleSeed = R"(
echo '#ifndef __GNUC__' >>obstack.h
echo '#undef obstack_free' >>obstack.h
echo '#define obstack_free _obstack_free' >>obstack.h
echo '#endif' >>obstack.h
u=/usr/local/Gnu/lib/gcc/aux/2.7.2/libUTIL.a
gmake LANGUAGES=c CC=cc CFLAGS=-A4 CLIB="-lld -lPW $u" xgcc cpp cc1
)";

const std::string rebuild = R"(
rm -f *.o cccp && cp cc1 cpp xgcc /tmp/bootstrap && rm -f cc1 cpp xgcc || exit 1
c='/tmp/bootstrap/xgcc -B/tmp/bootstrap/'
libs='-lld /usr/local/Gnu/lib/gcc/aux/2.7.2/libUTIL.a'
gmake LANGUAGES=c CC="$c" CFLAGS=-O CLIB="$libs" xgcc cpp || exit 1
rm -f cccp
gmake LANGUAGES=c CC="$c" CFLAGS=-O CLIB="$libs" cc1
)";

std::string run(aux68k::Runtime &r, const std::vector<std::string> &args, int expected = 0)
{
    auto err = r.start(args);
    if (!err.empty()) throw std::runtime_error(err);
    r.input("", true);
    std::string output;
    while (r.runnable())
    {
        r.run(256, 1024);
        output += r.output();
    }
    if (r.status() != expected || !r.error().empty())
        throw std::runtime_error(args.front() + " returned " + std::to_string(r.status()) +
                                 " " + r.error() + "\n" + output.substr(output.size() > 2048 ? output.size() - 2048 : 0));
    return output;
}

Stage objects(aux68k::Runtime &r)
{
    std::istringstream names(run(r, {"/bin/sh", "-c", setup + "echo *.o"}));
    Stage files;
    for (std::string name; names >> name;)
        if (name.ends_with(".o")) files.emplace(name, "");
    if (files.size() != 92) throw std::runtime_error("expected 92 C compiler objects, got " + std::to_string(files.size()));
    for (auto name : {"xgcc", "cpp", "cc1"}) files.emplace(name, "");
    for (auto &[name, bytes] : files)
    {
        bytes = run(r, {"/bin/cat", source + "/" + name});
        if (bytes.size() < 20 || bytes[0] != 1 || bytes[1] != 0x50)
            throw std::runtime_error("invalid m68k COFF file: " + name);
        // Ignore only f_timdat. Compare the magic, section count and all
        // remaining bytes, including symbols and relocations.
        std::fill_n(bytes.begin() + 4, 4, 0);
    }
    return files;
}

void build(aux68k::Runtime &r, unsigned stage, const std::string &command)
{
    std::cout << "Building stage " << stage << std::endl;
    auto start = std::chrono::steady_clock::now();
    run(r, {"/bin/sh", "-c", setup + command});
    auto elapsed = std::chrono::steady_clock::now() - start;
    std::cout << "Stage " << stage << " built in " << std::chrono::duration<double>(elapsed).count() << " s" << std::endl;
}
}

int main(int argc, char **argv)
{
    bool apple = argc == 3 && std::string(argv[2]) == "--apple-cc";
    if (argc != 2 && !apple)
    {
        std::cerr << "usage: executor_aux_gcc DISK [--apple-cc]\n";
        return 2;
    }
    try
    {
        aux68k::Runtime r;
        auto sidecar = std::string(argv[1]) + ".gcc-test";
        if (std::filesystem::exists(sidecar)) throw std::runtime_error("refusing existing overlay: " + sidecar);
        auto err = r.mount(argv[1], sidecar);
        if (!err.empty()) throw std::runtime_error(err);
        build(r, 1, "mkdir /tmp/bootstrap && rm -f *.o cc1 xgcc cpp cccp || exit 1\n" +
                    (apple ? appleSeed : "gmake LANGUAGES=c CC=gcc272 CFLAGS=-O xgcc cpp cc1"));
        build(r, 2, rebuild);
        auto second = objects(r);
        build(r, 3, rebuild);
        auto third = objects(r);
        if (second != third)
        {
            for (auto &[name, bytes] : second)
                if (!third.count(name) || third.at(name) != bytes) std::cerr << name << " differs\n";
            return 1;
        }
        std::cout << second.size() << " files agree except for COFF timestamps\n";
        auto log = run(r, {"/bin/sh", "-c", setup +
            "rm -f *.o && cp cc1 cpp xgcc /tmp/bootstrap || exit 1\n"
            "echo 'int main(){return 42;}' >/tmp/bootstrap/t.c || exit 1\n"
            "/tmp/bootstrap/xgcc -B/tmp/bootstrap/ -v /tmp/bootstrap/t.c -o /tmp/bootstrap/t"});
        for (auto name : {"cc1", "cpp"})
            if (log.find(std::string(" /tmp/bootstrap/") + name + " ") == std::string::npos)
                throw std::runtime_error("missing stage 3 tool in verbose output: " + std::string(name));
        run(r, {"/tmp/bootstrap/t"}, 42);
        if (std::string(argv[1]).ends_with(".ext2"))
            if (auto error = r.sync(); !error.empty()) throw std::runtime_error(error);
        std::cout << "PASS stage 3 program returned 42\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
