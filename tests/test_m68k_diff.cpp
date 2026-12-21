/*
 * test_m68k_diff.cpp - the two 68k cores, UAE and mame-68k (Musashi),
 * against each other, one instruction at a time; and how fast each runs.
 * No ROM, no Mac OS (docs/cpu/M68kDiff.md).
 *
 * Each case is one instruction at $1000 with random extension words and a
 * random machine: D0-D7, A0-A6, the three stack pointers, SR (supervisor
 * or user, M, CCR), SFC/DFC, FP0-FP7, FPCR (rounding and precision, no
 * exception enables), FPSR, FPIAR, and 64KB of RAM (data, stacks, FP
 * values among the bytes). Both cores get the same machine, step() once,
 * and are compared: registers, SR, PC, the exception taken, RAM, writes
 * outside RAM, and the FPU (dumped by guest FMOVEM, so both cores' own
 * conversions are part of it; an FP register that does not survive the
 * load-and-dump on its own is left out of the comparison and counted
 * separately).
 *
 * Memory: 64KB at 0; the rest of the 4GB answers reads with a hash of the
 * address and keeps what is written there (compared too), so any address
 * is safe for data. UAE fetches instructions through a host pointer, so
 * nothing ever executes outside RAM: one step per case, then the dump
 * routine from a known state.
 *
 *   $0000  vectors: vector v -> $0400 + 2v, host op $7100|v there (the
 *          exception taken is the PC after the step)
 *   $0600  setup: FMOVEM the FP state in from $2000, dump it to $2200
 *   $0700  dump:  FMOVEM the FP state out to $2100
 *   $1000  the instruction, then random words
 *   $2000  FP in / $2100 FP out / $2200 FP after setup
 *   $4000  data ($4000-$BFFF, address registers mostly point here)
 *   $D000  USP, $E000 ISP, $F000 MSP (each minus a random amount)
 *
 *   test_m68k_diff [--out DIR] [--seed N] [--per-op N] [--fpu N] [--ops LO-HI]
 *                  [--model 68020|68030|68040] [--examples N] [--skip OP,...]
 *                  [--known CAT,...]  (categories reported once; default fpiar,ccr-undef)
 *                  [--msp] [--raw-ext]   (M set in some cases; reserved index encodings)
 *   test_m68k_diff --sanity             basic instructions must agree (ctest)
 *   test_m68k_diff --fp-roundtrip [N]   FMOVEM.X in and out: which values survive
 *   test_m68k_diff --replay KEY:W0,W1,... [--model M]   one case, both states
 *   test_m68k_diff --bench [--minsns N] MIPS per core and loop
 */
#include "config/emulator_config.h"
#include "cpu_core.h"
#include "platform_cpu.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <csetjmp>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unistd.h>
#include <unordered_map>
#include <vector>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>

/* UAE's globals that the ROM machine's driver defines (uae_wrapper.cpp,
 * main.cpp). */
int CPUType = 4, FPUType = 1;
bool TwentyFourBitAddressing;
volatile bool PendingInterrupt;

namespace cpu {
std::unique_ptr<Core> create_uae(const Config &, GuestMemory &, Host &);
std::unique_ptr<Core> create_mame_68k(const Config &, GuestMemory &, Host &);
}

namespace {

using cpu::Core;
namespace R = cpu::m68k;

const uint32_t RAM_BYTES = 0x10000;
const uint32_t STUBS = 0x0400;
const uint32_t SETUP = 0x0600, SETUP_END = 0x0618;
const uint32_t DUMP = 0x0700, DUMP_END = 0x070C;
const uint32_t CODE = 0x1000;
const uint32_t FP_IN = 0x2000, FP_OUT = 0x2100, FP_PRE = 0x2200;
const uint32_t FP_BLOCK = 8 * 12 + 12;  /* FP0-FP7, FPCR FPSR FPIAR */
const uint32_t DATA = 0x4000, DATA_END = 0xC000;
const uint32_t USP0 = 0xD000, ISP0 = 0xE000, MSP0 = 0xF000;
const int WORDS = 11;  /* the longest 68k instruction */

/* fmovem.x $2000.w,fp0-fp7 ; fmovem.l $2060.w,fpcr/fpsr/fpiar ;
 * fmovem.x fp0-fp7,$2200.w ; fmovem.l fpcr/fpsr/fpiar,$2260.w ; host op */
const uint16_t SETUP_CODE[] = { 0xF238, 0xD0FF, 0x2000, 0xF238, 0x9C00, 0x2060,
                                0xF238, 0xF0FF, 0x2200, 0xF238, 0xBC00, 0x2260, 0x7100 };
/* fmovem.x fp0-fp7,$2100.w ; fmovem.l fpcr/fpsr/fpiar,$2160.w ; host op */
const uint16_t DUMP_CODE[] = { 0xF238, 0xF0FF, 0x2100, 0xF238, 0xBC00, 0x2160, 0x7100 };

/* ---------------------------------------------------------------------- */

uint64_t splitmix(uint64_t &s)
{
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

struct Rng
{
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() { return splitmix(s); }
    uint32_t u32() { return (uint32_t)next(); }
    uint32_t below(uint32_t n) { return (uint32_t)((next() >> 32) * n >> 32); }
    bool chance(int percent) { return below(100) < (uint32_t)percent; }
};

uint8_t hash8(uint32_t a)
{
    uint32_t x = a * 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return (uint8_t)(x >> 24);
}

void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = (uint8_t)v; }
void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, (uint16_t)v); }
uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* Outside RAM: reads are a hash of the address unless written. */
struct HashIo final : cpu::GuestMemory::Io
{
    std::unordered_map<uint32_t, uint8_t> written;
    uint8_t byte(uint32_t a) const
    {
        auto it = written.find(a);
        return it != written.end() ? it->second : hash8(a);
    }
    uint32_t read(uint32_t a, int size) override
    {
        uint32_t v = 0;
        for(int i = 0; i < size; i++)
            v = v << 8 | byte(a + i);
        return v;
    }
    void write(uint32_t a, uint32_t v, int size) override
    {
        for(int i = 0; i < size; i++)
            written[a + i] = (uint8_t)(v >> (8 * (size - 1 - i)));
    }
    std::vector<std::pair<uint32_t, uint8_t>> sorted() const
    {
        std::vector<std::pair<uint32_t, uint8_t>> v(written.begin(), written.end());
        std::sort(v.begin(), v.end());
        return v;
    }
};

/* Every host op stops run(), the PC left on it. */
struct StopHost final : cpu::Host
{
    OpResult host_op(Core &core, uint32_t, uint32_t op_pc) override
    {
        core.set_pc(op_pc);
        return OpResult::Stop;
    }
};

/* The fixed part of RAM: vectors, stubs, setup and dump. */
void base_image(uint8_t *ram)
{
    put32(ram + 0, ISP0);   /* reset SSP */
    put32(ram + 4, SETUP);  /* reset PC */
    for(uint32_t v = 2; v < 256; v++)
    {
        put32(ram + 4 * v, STUBS + 2 * v);
        put16(ram + STUBS + 2 * v, (uint16_t)(0x7100 | v));
    }
    for(size_t i = 0; i < std::size(SETUP_CODE); i++)
        put16(ram + SETUP + 2 * i, SETUP_CODE[i]);
    for(size_t i = 0; i < std::size(DUMP_CODE); i++)
        put16(ram + DUMP + 2 * i, DUMP_CODE[i]);
}

/* Guest RAM in the low 2GB, as the emulator has it (cpu_context.cpp):
 * UAE's JIT needs it there. */
struct LowRam
{
    uint8_t *p;
    LowRam()
    {
        void *m = mmap(nullptr, RAM_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if(m == MAP_FAILED)
            m = mmap(nullptr, RAM_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        p = (uint8_t *)m;
    }
    ~LowRam() { munmap(p, RAM_BYTES); }
    uint8_t *data() { return p; }
    const uint8_t *data() const { return p; }
};

struct Machine
{
    std::string name;
    LowRam ram;
    cpu::GuestMemory mem;
    HashIo io;
    StopHost host;
    std::unique_ptr<Core> core;
    std::vector<uint8_t> clean;

    Machine()
    {
        mem.map(0, RAM_BYTES, ram.data());
        mem.set_io(&io);
    }

    bool create(const std::string &which, const cpu::Config &config)
    {
        name = which;
        base_image(ram.data());
        if(which == "uae")
        {
            cpu::platform_set_memory(&mem);  /* UAE's data accesses */
            core = cpu::create_uae(config, mem, host);
            cpu::platform_set_core(core.get());
        }
        else
            core = cpu::create_mame_68k(config, mem, host);
        if(!core)
            return false;
        core->reset();
        core->set_reg(R::SR, 0x2700);
        core->set_reg(R::ISP, ISP0);
        core->set_pc(SETUP);
        clean.resize(core->context_size());
        core->save_context(clean.data());
        return true;
    }

    ~Machine()
    {
        if(name == "uae")
        {
            core.reset();
            cpu::platform_set_core(nullptr);
        }
    }
};

/* ---------------------------------------------------------------------- */
/* Cases                                                                  */
/* ---------------------------------------------------------------------- */

struct Case
{
    uint64_t key;
    uint16_t words[WORDS];
    uint32_t d[8], a[7], usp, isp, msp, sr, sfc, dfc;
    int fp_class[8];
    uint8_t image[RAM_BYTES];
};

/* An instruction shape: words[i] = (w[i] & ~m[i]) | (random & m[i]);
 * words past n are random. */
struct Template
{
    uint16_t w[3];
    uint16_t m[3];
    int n;
    int cases;
    bool agree = false;  /* --sanity: the cores must agree (all: neither may throw or hang) */
};

uint32_t gen_int(Rng &r)
{
    static const uint32_t special[] = { 0, 1, 2, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF,
                                        0x10000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFFE,
                                        0x80000001, 0x00FF00FF, 0x99999999, 0x12345678 };
    switch(r.below(5))
    {
        case 0: return r.u32();
        case 1: return special[r.below(std::size(special))] + (r.chance(30) ? r.below(3) - 1 : 0);
        case 2: return r.below(64);                              /* counts, widths, small indices */
        case 3: return (uint32_t)(int32_t)(int8_t)r.u32();
        default: return (uint32_t)(int32_t)(int16_t)r.u32();
    }
}

/* What gen_fp() made. */
const char *const FP_CLASSES[] = { "ordinary", "integer", "zero", "infinity", "quiet NaN",
                                   "signalling NaN", "denormal", "range end", "unnormal" };

/* An extended-precision value: sign/exponent, then the 64-bit mantissa
 * with its explicit integer bit. Returns its FP_CLASSES index. */
int gen_fp(Rng &r, uint8_t *p)
{
    uint16_t se;
    uint64_t m;
    int cls;
    uint16_t sign = r.chance(50) ? 0x8000 : 0;
    switch(r.below(12))
    {
        case 0: case 1: case 2: case 3:  /* ordinary */
            se = sign | (uint16_t)(0x3FFF + (int)r.below(81) - 40);
            m = 0x8000000000000000ull | r.next();
            cls = 0;
            break;
        case 4: case 5: {  /* small integers and halves: exact results */
            uint64_t k = 1 + r.below(1000);
            int e = 63;
            while(!(k >> e))
                e--;
            se = sign | (uint16_t)(0x3FFF + e - (r.chance(30) ? 1 : 0));
            m = k << (63 - e);
            cls = 1;
            break;
        }
        case 6: se = sign; m = 0; cls = 2; break;                                  /* zero */
        case 7: se = sign | 0x7FFF; m = 0; cls = 3; break;                         /* infinity */
        case 8:                                                                    /* NaN */
            cls = r.chance(50) ? 4 : 5;
            se = sign | 0x7FFF;
            m = (cls == 4 ? 0xC000000000000000ull : 0x8000000000000000ull) | (r.next() >> 3) | 1;
            break;
        case 9: se = sign; m = r.next() >> (1 + r.below(62)); cls = 6; break;      /* denormal */
        case 10:  /* near the ends of the range */
            se = sign | (uint16_t)(r.chance(50) ? 0x7FFE - r.below(4) : 1 + r.below(4));
            m = 0x8000000000000000ull | r.next();
            cls = 7;
            break;
        default:  /* unnormal (exponent set, integer bit clear) */
            se = sign | (uint16_t)(1 + r.below(0x7FFE));
            m = r.next() >> 1;
            cls = 8;
            break;
    }
    put16(p, se);
    put16(p + 2, 0);
    put32(p + 4, (uint32_t)(m >> 32));
    put32(p + 8, (uint32_t)m);
    return cls;
}

/* How cases are made (--msp, --raw-ext). */
struct GenOptions
{
    bool msp = false;      /* M set in a quarter of the cases (Mac OS never sets it) */
    bool raw_ext = false;  /* random words as they come, reserved encodings too */
} g_gen;

/* A random word that may be a full-format index extension (bit 8) made a
 * valid one: Motorola reserves bit 3 = 1, base displacement size 00, and
 * I/IS 100 (IS 0) or 1xx (IS 1), and the cores do different undefined
 * things with them. Other uses of the word (immediates, masks) lose a
 * little variety. */
uint16_t valid_ext(uint16_t w)
{
    if(g_gen.raw_ext || !(w & 0x0100))
        return w;
    w &= ~0x0008;
    if(!(w & 0x0030))
        w |= 0x0010;
    if(w & 0x0040)
        w &= ~0x0004;  /* IS: I/IS 0-3 */
    else if((w & 7) == 4)
        w &= ~0x0004;  /* I/IS 100 -> 000 */
    return w;
}

void make_case(Case &c, uint64_t key, const Template &t)
{
    c.key = key;
    Rng wr(key ^ 0x5DEECE66Dull);
    for(int i = 0; i < WORDS; i++)
    {
        uint16_t rnd = (uint16_t)wr.u32();
        c.words[i] = i < t.n ? (uint16_t)((t.w[i] & ~t.m[i]) | (rnd & t.m[i])) : valid_ext(rnd);
    }

    Rng r(key);
    uint8_t *ram = c.image;
    for(uint32_t i = 0; i < RAM_BYTES; i += 8)
    {
        uint64_t v = r.next();
        memcpy(ram + i, &v, 8);
    }
    /* Data: some 16-byte chunks start with an FP value or an integer
     * special. */
    for(uint32_t p = DATA; p < DATA_END; p += 16)
    {
        switch(r.below(8))
        {
            case 0: case 1: gen_fp(r, ram + p); break;
            case 2: put32(ram + p, gen_int(r)); break;
            default: break;
        }
    }
    base_image(ram);
    for(int i = 0; i < WORDS; i++)
        put16(ram + CODE + 2 * i, c.words[i]);

    for(int i = 0; i < 8; i++)
        c.fp_class[i] = gen_fp(r, ram + FP_IN + 12 * i);
    uint32_t fpcr = r.chance(50) ? 0 : (r.u32() & 0xF0);  /* precision, rounding; no enables */
    uint32_t fpsr = r.chance(50) ? 0 : (r.u32() & 0x0FFFFFF8);
    put32(ram + FP_IN + 96, fpcr);
    put32(ram + FP_IN + 100, fpsr);
    put32(ram + FP_IN + 104, r.chance(50) ? 0 : r.u32());

    for(int i = 0; i < 8; i++)
        c.d[i] = gen_int(r);
    for(int i = 0; i < 7; i++)
    {
        if(r.chance(75))
        {
            uint32_t p = DATA + r.below(DATA_END - DATA);
            c.a[i] = r.chance(50) ? p & ~15u : p;
        }
        else
            c.a[i] = gen_int(r);
    }
    c.usp = USP0 - 2 * r.below(64);
    c.isp = ISP0 - 2 * r.below(64);
    c.msp = MSP0 - 2 * r.below(64);
    bool m = r.chance(25);  /* drawn either way: keys replay the same */
    c.sr = (r.chance(75) ? 0x2000 : 0) | (g_gen.msp && m ? 0x1000 : 0) | 0x0700 | (r.u32() & 0x1F);
    c.sfc = r.below(8);
    c.dfc = r.below(8);
}

/* ---------------------------------------------------------------------- */
/* Running a case                                                         */
/* ---------------------------------------------------------------------- */

struct Result
{
    uint32_t r[16], sr, usp, isp, msp, vbr, sfc, dfc, cacr, pc;
    int vector;  /* exception taken, -1 none */
    bool setup_ok, dump_ok;
    uint8_t pre[FP_BLOCK], fp[FP_BLOCK];
    std::string crash;  /* what the core threw (MAME's fatalerror) */
};

/* A core that throws (MAME's fatalerror() on encodings it does not
 * handle) would end the emulator; here it is a result. The next case
 * restores the whole context. */
template <typename F> bool guarded(Result &res, F f)
{
    try
    {
        f();
        return true;
    }
    catch(const std::exception &e)
    {
        res.crash = e.what();
        while(!res.crash.empty() && res.crash.back() == '\n')
            res.crash.pop_back();
        return false;
    }
}

/* A case that runs for seconds is a hang (mame-68k's softfloat FETOX
 * loops forever on a large argument when rounding toward zero): SIGALRM
 * jumps out of the core, and the next case restores its whole context. */
sigjmp_buf g_hang_jump;
volatile sig_atomic_t g_in_case;
const int HANG_SECONDS = 2;

void arm_hang_timer(int secs)
{
    itimerval t{};
    t.it_value.tv_sec = secs;
    setitimer(ITIMER_REAL, &t, nullptr);
}

void run_case_inner(Machine &m, const Case &c, Result &res);

void run_case(Machine &m, const Case &c, Result &res)
{
    if(sigsetjmp(g_hang_jump, 1))
    {
        g_in_case = 0;
        res.setup_ok = res.dump_ok = false;
        res.crash = "hang: no result in " + std::to_string(HANG_SECONDS) + " s";
        return;
    }
    g_in_case = 1;
    arm_hang_timer(HANG_SECONDS);
    run_case_inner(m, c, res);
    arm_hang_timer(0);
    g_in_case = 0;
}

void run_case_inner(Machine &m, const Case &c, Result &res)
{
    Core &core = *m.core;
    memcpy(m.ram.data(), c.image, RAM_BYTES);
    m.io.written.clear();
    res.crash.clear();
    core.restore_context(m.clean.data());
    core.invalidate(0, RAM_BYTES);

    core.set_pc(SETUP);
    res.setup_ok = guarded(res, [&] { core.run(); }) && core.pc() == SETUP_END;
    memcpy(res.pre, m.ram.data() + FP_PRE, FP_BLOCK);

    core.set_reg(R::SR, c.sr);
    core.set_reg(R::USP, c.usp);
    core.set_reg(R::ISP, c.isp);
    core.set_reg(R::MSP, c.msp);
    for(int i = 0; i < 8; i++)
        core.set_reg(R::D0 + i, c.d[i]);
    for(int i = 0; i < 7; i++)
        core.set_reg(R::A0 + i, c.a[i]);
    core.set_reg(R::VBR, 0);
    core.set_reg(R::SFC, c.sfc);
    core.set_reg(R::DFC, c.dfc);
    core.set_reg(R::CACR, 0);
    core.set_pc(CODE);

    guarded(res, [&] { core.step(); });

    for(int i = 0; i < 16; i++)
        res.r[i] = core.reg(R::D0 + i);
    res.sr = core.reg(R::SR);
    res.usp = core.reg(R::USP);
    res.isp = core.reg(R::ISP);
    res.msp = core.reg(R::MSP);
    res.vbr = core.reg(R::VBR);
    res.sfc = core.reg(R::SFC);
    res.dfc = core.reg(R::DFC);
    res.cacr = core.reg(R::CACR);
    res.pc = core.pc();
    res.vector = res.pc >= STUBS + 4 && res.pc < STUBS + 512 && !(res.pc & 1) ? (int)(res.pc - STUBS) / 2 : -1;

    core.set_reg(R::SR, 0x2700);
    core.set_reg(R::VBR, 0);
    core.set_reg(R::CACR, 0);
    core.set_reg(R::ISP, ISP0);
    core.set_pc(DUMP);
    res.dump_ok = guarded(res, [&] { core.run(); }) && core.pc() == DUMP_END;
    memcpy(res.fp, m.ram.data() + FP_OUT, FP_BLOCK);
}

/* ---------------------------------------------------------------------- */
/* Comparing                                                              */
/* ---------------------------------------------------------------------- */

struct Fp80
{
    uint16_t se;
    uint64_t m;
};

Fp80 fp80(const uint8_t *p)
{
    return { (uint16_t)(p[0] << 8 | p[1]), (uint64_t)get32(p + 4) << 32 | get32(p + 8) };
}

bool fp_is_nan(Fp80 f) { return (f.se & 0x7FFF) == 0x7FFF && (f.m << 1) != 0; }

std::string fp_str(Fp80 f)
{
    char buf[96];
    int e = f.se & 0x7FFF;
    long double v;
    if(e == 0x7FFF)
        v = (f.m << 1) ? NAN : INFINITY;
    else
        v = ldexpl((long double)f.m, (e ? e : 1) - 16383 - 63);
    if(f.se & 0x8000)
        v = -v;
    snprintf(buf, sizeof buf, "%04X:%016" PRIX64 " (%.20Lg)", f.se, f.m, v);
    return buf;
}

/* The distance between two extended values in units of the last place,
 * saturated (both finite, same sign). */
uint64_t fp_ulps(Fp80 a, Fp80 b)
{
    if((a.se ^ b.se) & 0x8000)
        return UINT64_MAX;
    unsigned __int128 x = (unsigned __int128)(a.se & 0x7FFF) << 64 | a.m;
    unsigned __int128 y = (unsigned __int128)(b.se & 0x7FFF) << 64 | b.m;
    unsigned __int128 d = x > y ? x - y : y - x;
    return d > 0xFFFFFFFFull ? UINT64_MAX : (uint64_t)d;
}

struct Diff
{
    std::vector<std::string> cats;
    std::string text;
    uint32_t ccr = 0;   /* CCR bits that differ */
    bool fp_load = false;  /* some FP state did not survive the load alike */
    bool pc_unknown = false;  /* the PC left RAM: UAE can't say where to */
    std::string crash;     /* what a core threw */
    void add(const std::string &cat, const char *fmt, ...) __attribute__((format(printf, 3, 4)))
    {
        if(std::find(cats.begin(), cats.end(), cat) == cats.end())
            cats.push_back(cat);
        char buf[256];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        text += "    ";
        text += buf;
        text += "\n";
    }
};

const char *const REG_NAMES[16] = { "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7",
                                    "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7" };

/* CCR bits Motorola leaves undefined after this instruction (the
 * M68000 Family Programmer's Reference Manual): a difference only there
 * is "ccr-undef". */
uint32_t undefined_ccr(const std::string &mn, const Result &a, const Result &b)
{
    auto is = [&](const char *p) { return mn.compare(0, strlen(p), p) == 0; };
    const uint32_t C = 1, V = 2, Z = 4, N = 8;
    if(is("abcd") || is("sbcd") || is("nbcd"))
        return N | V;
    if(is("chk2") || is("cmp2"))
        return N | V;
    if(is("chk"))
        return Z | V | C | N;  /* N: only defined at the two bounds */
    if((is("divu") || is("divs")) && (a.sr & b.sr & V))
        return N | Z;  /* overflow */
    return 0;
}

void compare(const Machine &ma, const Result &a, const Machine &mb, const Result &b, Diff &d,
             uint32_t undef_ccr = 0)
{
    const char *na = ma.name.c_str(), *nb = mb.name.c_str();
    if(!a.crash.empty() || !b.crash.empty())
    {
        for(auto *p : { &a, &b })
            if(!p->crash.empty())
                d.add("crash", "%s threw: %s", p == &a ? na : nb, p->crash.c_str());
        d.crash = !a.crash.empty() ? a.crash : b.crash;
        return;
    }
    if(!a.setup_ok || !b.setup_ok)
        d.add("setup", "FP setup did not finish: %s %d, %s %d", na, a.setup_ok, nb, b.setup_ok);
    for(int i = 0; i < 16; i++)
        if(a.r[i] != b.r[i])
            d.add(i < 8 ? "dreg" : i < 15 ? "areg" : "sp", "%s: %s %08X  %s %08X", REG_NAMES[i], na, a.r[i], nb, b.r[i]);
    if(a.usp != b.usp)
        d.add("sp", "USP: %s %08X  %s %08X", na, a.usp, nb, b.usp);
    if(a.isp != b.isp)
        d.add("sp", "ISP: %s %08X  %s %08X", na, a.isp, nb, b.isp);
    if(a.msp != b.msp)
        d.add("sp", "MSP: %s %08X  %s %08X", na, a.msp, nb, b.msp);
    if((a.sr ^ b.sr) & 0x1F)
    {
        d.ccr |= (a.sr ^ b.sr) & 0x1F;
        bool undef = !((a.sr ^ b.sr) & 0x1F & ~undef_ccr);
        d.add(undef ? "ccr-undef" : "ccr", "CCR: %s %02X  %s %02X", na, a.sr & 0x1F, nb, b.sr & 0x1F);
    }
    if((a.sr ^ b.sr) & 0xFFE0)
        d.add("sr", "SR: %s %04X  %s %04X", na, a.sr, nb, b.sr);
    /* UAE keeps its PC as a host pointer: outside mapped memory it reads
     * back as 0, so a jump out of RAM can't be checked there. */
    bool pc_unknown = a.pc == 0 && b.pc >= RAM_BYTES && ma.name == "uae";
    d.pc_unknown = pc_unknown;
    if(a.vector != b.vector)
        d.add("vector", "exception: %s %d  %s %d", na, a.vector, nb, b.vector);
    else if(a.pc != b.pc && !pc_unknown)
        d.add("pc", "PC: %s %08X  %s %08X", na, a.pc, nb, b.pc);
    if(a.vbr != b.vbr || a.sfc != b.sfc || a.dfc != b.dfc || a.cacr != b.cacr)
        d.add("ctrl", "VBR/SFC/DFC/CACR: %s %08X/%X/%X/%08X  %s %08X/%X/%X/%08X", na, a.vbr, a.sfc, a.dfc,
              a.cacr, nb, b.vbr, b.sfc, b.dfc, b.cacr);

    /* RAM (the dump buffers are compared as FP state). */
    const uint8_t *ra = ma.ram.data(), *rb = mb.ram.data();
    if(memcmp(ra, rb, RAM_BYTES) != 0)
    {
        int shown[2] = { 0, 0 };
        for(uint32_t i = 0; i < RAM_BYTES; i++)
        {
            if(ra[i] == rb[i] || (i >= FP_OUT && i < FP_OUT + FP_BLOCK) || (i >= FP_PRE && i < FP_PRE + FP_BLOCK))
                continue;
            int stack = i >= 0xC000;
            if(shown[stack]++ < 6)
                d.add(stack ? "ram-stack" : "ram", "RAM %04X: %s %02X  %s %02X", i, na, ra[i], nb, rb[i]);
        }
    }
    auto wa = ma.io.sorted(), wb = mb.io.sorted();
    if(wa != wb)
    {
        auto show = [](const std::vector<std::pair<uint32_t, uint8_t>> &w) {
            std::string s;
            char buf[24];
            for(size_t i = 0; i < w.size() && i < 8; i++)
            {
                snprintf(buf, sizeof buf, " %08X=%02X", w[i].first, w[i].second);
                s += buf;
            }
            return s;
        };
        d.add("io-writes", "writes outside RAM: %s%s  %s%s", na, show(wa).c_str(), nb, show(wb).c_str());
    }

    if(!a.dump_ok || !b.dump_ok)
    {
        d.add("dump", "FP dump did not finish: %s %d, %s %d", na, a.dump_ok, nb, b.dump_ok);
        return;
    }
    for(int i = 0; i < 8; i++)
    {
        if(memcmp(a.pre + 12 * i, b.pre + 12 * i, 12) != 0)
        {
            d.fp_load = true;  /* loaded differently: not this instruction's doing */
            continue;
        }
        Fp80 x = fp80(a.fp + 12 * i), y = fp80(b.fp + 12 * i);
        if(x.se == y.se && x.m == y.m)
            continue;
        const char *cat = fp_is_nan(x) && fp_is_nan(y) ? "fp-nan"
                          : fp_ulps(x, y) <= 2         ? "fp-ulp"
                                                       : "fp-value";
        d.add(cat, "FP%d: %s %s  %s %s", i, na, fp_str(x).c_str(), nb, fp_str(y).c_str());
    }
    static const char *const ctrl[3] = { "FPCR", "FPSR", "FPIAR" };
    for(int i = 0; i < 3; i++)
    {
        uint32_t pa = get32(a.pre + 96 + 4 * i), pb = get32(b.pre + 96 + 4 * i);
        uint32_t x = get32(a.fp + 96 + 4 * i), y = get32(b.fp + 96 + 4 * i);
        if(pa != pb)
        {
            d.fp_load = true;
            continue;
        }
        if(x == y)
            continue;
        if(i == 1)
        {
            uint32_t dx = x ^ y;
            const char *cat = (dx & 0x0F000000) ? "fpsr-cc" : (dx & 0x00FF0000) ? "fpsr-quot"
                              : (dx & 0x0000FF00) ? "fpsr-exc" : "fpsr-aexc";
            d.add(cat, "FPSR: %s %08X  %s %08X", na, x, nb, y);
        }
        else
            d.add(i == 0 ? "fpcr" : "fpiar", "%s: %s %08X  %s %08X", ctrl[i], na, x, nb, y);
    }
}

std::string input_text(const Case &c)
{
    std::string s;
    char buf[160];
    snprintf(buf, sizeof buf, "    in: SR=%04X USP=%08X ISP=%08X MSP=%08X SFC=%X DFC=%X\n", c.sr, c.usp, c.isp,
             c.msp, c.sfc, c.dfc);
    s += buf;
    s += "        ";
    for(int i = 0; i < 8; i++)
    {
        snprintf(buf, sizeof buf, "D%d=%08X ", i, c.d[i]);
        s += buf;
    }
    s += "\n        ";
    for(int i = 0; i < 7; i++)
    {
        snprintf(buf, sizeof buf, "A%d=%08X ", i, c.a[i]);
        s += buf;
    }
    s += "\n";
    snprintf(buf, sizeof buf, "        FPCR=%08X FPSR=%08X FPIAR=%08X\n", get32(c.image + FP_IN + 96),
             get32(c.image + FP_IN + 100), get32(c.image + FP_IN + 104));
    s += buf;
    for(int i = 0; i < 8; i++)
    {
        snprintf(buf, sizeof buf, "        FP%d=%s\n", i, fp_str(fp80(c.image + FP_IN + 12 * i)).c_str());
        s += buf;
    }
    return s;
}

/* ---------------------------------------------------------------------- */
/* The sweep                                                              */
/* ---------------------------------------------------------------------- */

struct Group
{
    uint64_t tests = 0, diffs = 0, fp_load = 0;
    uint32_t ccr = 0;
    std::map<std::string, uint64_t> cats;
    std::vector<std::string> examples;
};

/* For the watchdog and crash handler. */
volatile uint64_t g_cur_key;
int g_err_fd = 2;  /* stderr before the cores' noise was sent away */
volatile uint16_t g_cur_words[3];

void on_fatal(int sig)
{
    char buf[200];
    int n = snprintf(buf, sizeof buf, "\ntest_m68k_diff: %s in case --replay %016" PRIx64 ":%04X,%04X,%04X\n",
                     sig == SIGALRM ? "no progress" : strsignal(sig), (uint64_t)g_cur_key,
                     (unsigned)g_cur_words[0], (unsigned)g_cur_words[1], (unsigned)g_cur_words[2]);
    if(write(g_err_fd, buf, n) < 0) {}
    _exit(2);
}

void on_alarm(int sig)
{
    if(g_in_case)
        siglongjmp(g_hang_jump, 1);
    on_fatal(sig);
}

std::string mnemonic_of(const std::string &dis)
{
    size_t e = dis.find_first_of(" \t");
    std::string m = dis.substr(0, e);
    return m.empty() ? "?" : m;
}

std::string words_text(const uint16_t *w, int n)
{
    std::string s;
    char buf[8];
    for(int i = 0; i < n; i++)
    {
        snprintf(buf, sizeof buf, "%s%04X", i ? "," : "", w[i]);
        s += buf;
    }
    return s;
}

struct Options
{
    uint64_t seed = 1;
    int per_op = 8;
    int fpu = 4;
    uint32_t lo = 0, hi = 0xFFFF;
    int model = 68040;
    int examples = 6;
    std::string out;
    std::vector<uint16_t> skip;
    /* Differences already understood, reported once, not per case. */
    std::vector<std::string> known = { "fpiar", "ccr-undef" };
};

std::vector<Template> build_templates(const Options &o, bool sanity)
{
    std::vector<Template> t;
    if(sanity)
    {
        /* Defined by Motorola, flags and all: the cores must agree. */
        static const uint16_t ops[][2] = {
            { 0x4E71, 0x0000 },  /* nop */
            { 0x7000, 0x0EFF },  /* moveq #d,Dn */
            { 0xD080, 0x0E07 },  /* add.l Dn,Dm */
            { 0x9080, 0x0E07 },  /* sub.l */
            { 0xC080, 0x0E07 },  /* and.l */
            { 0x8080, 0x0E07 },  /* or.l */
            { 0xB180, 0x0E07 },  /* eor.l */
            { 0xB080, 0x0E07 },  /* cmp.l */
            { 0x2000, 0x0E07 },  /* move.l Dn,Dm */
            { 0x2010, 0x0E07 },  /* move.l (An),Dm */
            { 0x41D0, 0x0E07 },  /* lea (An),Am */
            { 0x4480, 0x0007 },  /* neg.l */
            { 0x4840, 0x0007 },  /* swap */
        };
        for(auto &op : ops)
            t.push_back({ { op[0] }, { op[1] }, 1, 64, true });
        /* move.w (d16,PC),Dn at an odd address: a whole word, nothing above */
        t.push_back({ { 0x303A, 0x0FFF }, { 0x0E00, 0 }, 2, 64, true });
        /* e^x and its relatives on huge operands in every rounding mode
         * must end; then every FPU shape once (below). */
        for(uint16_t opmode : { 0x02, 0x08, 0x09, 0x10, 0x11, 0x12, 0x19 })
            t.push_back({ { 0xF200, opmode }, { 0, 0x1F80 }, 2, 128 });
    }
    else
    {
        for(uint32_t op = o.lo; op <= o.hi; op++)
        {
            if((op & 0xFF00) == 0x7100 || op == 0x4E72)  /* host ops; STOP waits forever in UAE's step */
                continue;
            if(std::find(o.skip.begin(), o.skip.end(), (uint16_t)op) != o.skip.end())
                continue;
            t.push_back({ { (uint16_t)op }, { 0 }, 1, o.per_op });
        }
    }
    int fpu = sanity ? 1 : o.fpu;
    if(fpu <= 0 || (!sanity && (o.lo > 0xF200 || o.hi < 0xF200)))
        return t;
    /* The FPU's general instructions with every opmode, register and
     * memory sources in each format; FMOVE out in each format (packed
     * with a k-factor); FMOVECR; FScc with each predicate. */
    static const uint16_t eas[] = { 0x00, 0x10, 0x18, 0x20, 0x28, 0x38, 0x3C };  /* D0 (A0) (A0)+ -(A0) d16(A0) abs.W #imm */
    for(uint16_t opmode = 0; opmode < 0x80; opmode++)
    {
        t.push_back({ { 0xF200, opmode }, { 0, 0x1F80 }, 2, fpu });
        for(uint16_t fmt = 0; fmt < 7; fmt++)
            for(uint16_t ea : eas)
            {
                if(ea == 0 && (fmt == 2 || fmt == 3 || fmt == 5))  /* X, P, D: not from Dn */
                    continue;
                uint16_t reg = ea < 0x38 ? 0x0007 : 0;  /* the register of the mode */
                t.push_back({ { (uint16_t)(0xF200 | ea), (uint16_t)(0x4000 | fmt << 10 | opmode) }, { reg, 0x0380 }, 2,
                              fpu });
            }
    }
    for(uint16_t fmt = 0; fmt < 8; fmt++)
        for(uint16_t ea : { 0x00, 0x10, 0x28, 0x38 })
        {
            if(ea == 0 && (fmt == 2 || fmt == 3 || fmt == 5 || fmt == 7))
                continue;
            t.push_back({ { (uint16_t)(0xF200 | ea), (uint16_t)(0x6000 | fmt << 10) }, { 0, 0x03FF }, 2, fpu * 8 });
        }
    t.push_back({ { 0xF200, 0x5C00 }, { 0, 0x03FF }, 2, fpu * 64 });   /* fmovecr */
    for(uint16_t pred = 0; pred < 0x40; pred++)
        t.push_back({ { 0xF240, pred }, { 0x0007, 0 }, 2, fpu });     /* fscc Dn */
    return t;
}

int sweep(const Options &o, bool sanity)
{
    cpu::Config config;
    config.model = o.model;
    config.fpu = true;
    std::unique_ptr<Machine> ua(new Machine), mb(new Machine);
    if(!ua->create("uae", config) || !mb->create("mame-68k", config))
    {
        fprintf(stderr, "test_m68k_diff: could not create both cores\n");
        return 1;
    }

    FILE *log = nullptr;
    if(!o.out.empty())
    {
        mkdir(o.out.c_str(), 0777);
        log = fopen((o.out + "/diffs.tsv").c_str(), "w");
        if(log)
            fprintf(log, "key\twords\tdisassembly\tcategories\n");
    }
    /* The cores' own complaints (UAE's on stdout, illegal instructions,
     * ...) to cores.log, or nowhere; the report and the watchdog keep the
     * real stdout and stderr. */
    fflush(stdout);
    fflush(stderr);
    int report_fd = dup(1);
    g_err_fd = dup(2);
    int noise = open(o.out.empty() ? "/dev/null" : (o.out + "/cores.log").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(noise, 1);
    dup2(noise, 2);
    close(noise);

    signal(SIGSEGV, on_fatal);
    signal(SIGBUS, on_fatal);
    signal(SIGFPE, on_fatal);
    signal(SIGALRM, on_alarm);

    std::vector<Template> templates = build_templates(o, sanity);
    std::map<std::string, Group> groups;
    std::unique_ptr<Case> c(new Case);
    Result a, b;
    uint64_t total = 0, total_diffs = 0, fp_load = 0, pc_unknown = 0;
    std::map<std::string, std::pair<uint64_t, std::string>> crashes;  /* message: count, first case */
    std::map<std::string, uint64_t> known_counts;
    uint64_t agree_diffs = 0;  /* --sanity */
    std::vector<std::string> agree_examples;
    auto t0 = std::chrono::steady_clock::now();
    for(size_t ti = 0; ti < templates.size(); ti++)
    {
        const Template &t = templates[ti];
        for(int k = 0; k < t.cases; k++)
        {
            uint64_t s = o.seed * 0x100000001B3ull ^ (uint64_t)t.w[0] << 32 ^ (uint64_t)t.w[1] << 16 ^ ti << 40 ^ (uint64_t)k;
            uint64_t key = splitmix(s);
            make_case(*c, key, t);
            g_cur_key = key;
            for(int i = 0; i < 3; i++)
                g_cur_words[i] = c->words[i];

            /* disassemble() reads the machine's RAM: the case's words first. */
            char dis[128] = "";
            memcpy(mb->ram.data() + CODE, c->image + CODE, 2 * WORDS);
            int len = mb->core->disassemble(CODE, dis, sizeof dis);
            if(len < 2 || len > 2 * WORDS)
                len = 2;

            run_case(*ua, *c, a);
            run_case(*mb, *c, b);
            Diff d;
            compare(*ua, a, *mb, b, d, undefined_ccr(mnemonic_of(dis), a, b));
            for(auto &k : o.known)
            {
                auto it = std::find(d.cats.begin(), d.cats.end(), k);
                if(it != d.cats.end())
                {
                    known_counts[k]++;
                    d.cats.erase(it);
                }
            }

            std::string mn = mnemonic_of(dis);
            Group &g = groups[mn];
            g.tests++;
            total++;
            if(d.fp_load)
            {
                g.fp_load++;
                fp_load++;
            }
            pc_unknown += d.pc_unknown;
            if(d.cats.empty())
                continue;
            g.diffs++;
            total_diffs++;
            g.ccr |= d.ccr;
            std::string cats;
            for(auto &cat : d.cats)
            {
                g.cats[cat]++;
                cats += (cats.empty() ? "" : ",") + cat;
            }
            std::string words = words_text(c->words, len / 2);
            if(t.agree)
            {
                agree_diffs++;
                if(agree_examples.size() < 8)
                    agree_examples.push_back(std::string(dis) + "   --replay " + std::to_string(key) + "\n" + d.text);
            }
            if(!d.crash.empty())
            {
                auto &cr = crashes[d.crash];
                if(!cr.first++)
                {
                    char buf[200];
                    snprintf(buf, sizeof buf, "%s   --replay %016" PRIx64 ":%s", dis, key, words.c_str());
                    cr.second = buf;
                }
            }
            if(log)
                fprintf(log, "%016" PRIx64 "\t%s\t%s\t%s\n", key, words.c_str(), dis, cats.c_str());
            if((int)g.examples.size() < o.examples)
            {
                char head[256];
                snprintf(head, sizeof head, "  %-40s %s   --replay %016" PRIx64 ":%s\n", dis, cats.c_str(), key,
                         words.c_str());
                g.examples.push_back(head + input_text(*c) + "    differs:\n" + d.text);
            }
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    fflush(stdout);
    fflush(stderr);
    dup2(report_fd, 1);
    dup2(g_err_fd, 2);
    close(report_fd);

    /* The report: groups with differences, most first. */
    std::vector<std::pair<std::string, Group *>> order;
    for(auto &g : groups)
        order.push_back({ g.first, &g.second });
    std::sort(order.begin(), order.end(), [](auto &x, auto &y) {
        return x.second->diffs != y.second->diffs ? x.second->diffs > y.second->diffs : x.first < y.first;
    });
    auto ccr_text = [](uint32_t m) {
        std::string s;
        const char *f = "CVZNX";
        for(int i = 4; i >= 0; i--)
            if(m & (1u << i))
                s += f[i];
        return s;
    };
    auto report = [&](FILE *f, bool markdown) {
        fprintf(f, "%s68k cores: uae vs mame-68k, %d, seed %" PRIu64 "\n\n", markdown ? "# " : "", o.model, o.seed);
        fprintf(f, "%" PRIu64 " cases, %" PRIu64 " differ (%.2f%%); %zu mnemonics, %.1f s. FP state that loads differently "
                   "(left out of the FP comparison): %" PRIu64 " cases. PC left RAM (unknown on UAE): %" PRIu64 " cases.\n\n",
                total, total_diffs, total ? 100.0 * total_diffs / total : 0.0, groups.size(), secs, fp_load, pc_unknown);
        for(auto &[k, n] : known_counts)
            fprintf(f, "Known, not counted below: %s in %" PRIu64 " cases.\n\n", k.c_str(), n);
        if(!crashes.empty())
        {
            fprintf(f, "%sA core threw (the emulator would end):\n\n", markdown ? "## " : "");
            for(auto &[msg, cr] : crashes)
                fprintf(f, "%s%6" PRIu64 "  %s\n          e.g. %s\n", markdown ? "    " : "  ", cr.first, msg.c_str(),
                        cr.second.c_str());
            fprintf(f, "\n");
        }
        if(markdown)
            fprintf(f, "| mnemonic | cases | differ | categories |\n|---|---:|---:|---|\n");
        for(auto &[mn, g] : order)
        {
            if(!g->diffs)
                continue;
            std::string cats;
            for(auto &[cat, n] : g->cats)
            {
                char buf[64];
                snprintf(buf, sizeof buf, "%s%s %" PRIu64, cats.empty() ? "" : ", ",
                         cat == "ccr" ? ("ccr(" + ccr_text(g->ccr) + ")").c_str() : cat.c_str(), n);
                cats += buf;
            }
            if(markdown)
                fprintf(f, "| `%s` | %" PRIu64 " | %" PRIu64 " | %s |\n", mn.c_str(), g->tests, g->diffs, cats.c_str());
            else
                fprintf(f, "  %-12s %7" PRIu64 " %7" PRIu64 "  %s\n", mn.c_str(), g->tests, g->diffs, cats.c_str());
        }
        uint64_t agree = 0;
        for(auto &[mn, g] : order)
            agree += !g->diffs;
        fprintf(f, "\n%" PRIu64 " mnemonics agree in every case.\n", agree);
    };
    if(!o.out.empty())
    {
        if(FILE *f = fopen((o.out + "/summary.md").c_str(), "w"))
        {
            report(f, true);
            fclose(f);
        }
        if(FILE *f = fopen((o.out + "/examples.txt").c_str(), "w"))
        {
            for(auto &[mn, g] : order)
            {
                if(g->examples.empty())
                    continue;
                fprintf(f, "== %s: %" PRIu64 " of %" PRIu64 " differ\n", mn.c_str(), g->diffs, g->tests);
                for(auto &e : g->examples)
                    fprintf(f, "%s\n", e.c_str());
            }
            fclose(f);
        }
        if(log)
            fclose(log);
    }
    report(stdout, false);
    if(sanity)
    {
        if(agree_diffs || !crashes.empty())
        {
            for(auto &e : agree_examples)
                printf("%s\n", e.c_str());
            if(agree_diffs)
                printf("FAIL: the cores disagree on basic instructions\n");
            if(!crashes.empty())
                printf("FAIL: a core threw or hung (list above)\n");
            return 1;
        }
        printf("test_m68k_diff --sanity: ok\n");
    }
    return 0;
}

/* One case, both cores' whole state. */
int replay(const Options &o, const std::string &spec)
{
    size_t colon = spec.find(':');
    if(colon == std::string::npos)
    {
        fprintf(stderr, "--replay KEY:W0,W1,...\n");
        return 1;
    }
    uint64_t key = strtoull(spec.substr(0, colon).c_str(), nullptr, 16);
    Template t{};
    std::string ws = spec.substr(colon + 1);
    uint16_t w[WORDS];
    int n = 0;
    for(size_t p = 0; p < ws.size() && n < WORDS;)
    {
        w[n++] = (uint16_t)strtoul(ws.c_str() + p, nullptr, 16);
        size_t q = ws.find(',', p);
        p = q == std::string::npos ? ws.size() : q + 1;
    }
    std::unique_ptr<Case> c(new Case);
    make_case(*c, key, t);
    for(int i = 0; i < n; i++)
    {
        c->words[i] = w[i];
        put16(c->image + CODE + 2 * i, w[i]);
    }

    cpu::Config config;
    config.model = o.model;
    std::unique_ptr<Machine> ua(new Machine), mb(new Machine);
    if(!ua->create("uae", config) || !mb->create("mame-68k", config))
        return 1;
    memcpy(mb->ram.data(), c->image, RAM_BYTES);
    char dis[128] = "";
    mb->core->disassemble(CODE, dis, sizeof dis);
    printf("%s   (%s)\n%s", dis, words_text(c->words, n).c_str(), input_text(*c).c_str());
    fflush(stdout);
    signal(SIGALRM, on_alarm);
    Result a, b;
    run_case(*ua, *c, a);
    run_case(*mb, *c, b);
    for(auto *p : { &a, &b })
    {
        const Machine &m = p == &a ? *ua : *mb;
        printf("  %s: PC=%08X SR=%04X vector=%d USP=%08X ISP=%08X MSP=%08X\n       ", m.name.c_str(), p->pc, p->sr,
               p->vector, p->usp, p->isp, p->msp);
        for(int i = 0; i < 16; i++)
            printf("%s=%08X%s", REG_NAMES[i], p->r[i], i == 7 ? "\n       " : " ");
        printf("\n       FPCR=%08X FPSR=%08X FPIAR=%08X\n", get32(p->fp + 96), get32(p->fp + 100), get32(p->fp + 104));
        for(int i = 0; i < 8; i++)
        {
            std::string loaded;
            if(memcmp(p->pre + 12 * i, c->image + FP_IN + 12 * i, 12))
                loaded = "   (loaded as " + fp_str(fp80(p->pre + 12 * i)) + ")";
            printf("       FP%d=%s%s\n", i, fp_str(fp80(p->fp + 12 * i)).c_str(), loaded.c_str());
        }
    }
    Diff d;
    compare(*ua, a, *mb, b, d);
    printf("%s", d.cats.empty() ? "  agree\n" : ("  differs:\n" + d.text).c_str());
    return 0;
}

/* FMOVEM.X in and out with a NOP between: the 80 bits must come back
 * (FMOVEM moves registers unconverted on the 68881, 68882 and 68040).
 * Per class of value, how many each core keeps, and one it changed. */
int fp_roundtrip(const Options &o, int cases)
{
    cpu::Config config;
    config.model = o.model;
    std::unique_ptr<Machine> m[2] = { std::unique_ptr<Machine>(new Machine), std::unique_ptr<Machine>(new Machine) };
    if(!m[0]->create("uae", config) || !m[1]->create("mame-68k", config))
        return 1;
    signal(SIGALRM, on_alarm);
    const Template nop = { { 0x4E71 }, { 0 }, 1, 1 };
    struct Tally
    {
        uint64_t n = 0, kept[2] = { 0, 0 };
        std::string example[2];
    };
    Tally tally[std::size(FP_CLASSES)];
    std::unique_ptr<Case> c(new Case);
    Result res[2];
    for(int k = 0; k < cases; k++)
    {
        uint64_t s = o.seed ^ 0xF0F0F0F000000000ull ^ (uint64_t)k;
        make_case(*c, splitmix(s), nop);
        for(int j = 0; j < 2; j++)
            run_case(*m[j], *c, res[j]);
        for(int i = 0; i < 8; i++)
        {
            Tally &t = tally[c->fp_class[i]];
            t.n++;
            const uint8_t *in = c->image + FP_IN + 12 * i;
            for(int j = 0; j < 2; j++)
            {
                /* The two pad bytes are not part of the value. */
                const uint8_t *out = res[j].pre + 12 * i;
                if(!memcmp(in, out, 2) && !memcmp(in + 4, out + 4, 8))
                    t.kept[j]++;
                else if(t.example[j].empty())
                    t.example[j] = fp_str(fp80(in)) + " -> " + fp_str(fp80(out));
            }
        }
    }
    printf("FMOVEM.X in, FMOVEM.X out (%d cases, 8 registers each): values kept bit for bit\n\n", cases);
    printf("| value | n | uae | mame-68k |\n|---|---:|---:|---:|\n");
    for(size_t i = 0; i < std::size(FP_CLASSES); i++)
        printf("| %s | %" PRIu64 " | %.1f%% | %.1f%% |\n", FP_CLASSES[i], tally[i].n,
               tally[i].n ? 100.0 * tally[i].kept[0] / tally[i].n : 0.0,
               tally[i].n ? 100.0 * tally[i].kept[1] / tally[i].n : 0.0);
    printf("\nOne value each core changed, per class:\n");
    for(size_t i = 0; i < std::size(FP_CLASSES); i++)
        for(int j = 0; j < 2; j++)
            if(!tally[i].example[j].empty())
                printf("  %-15s %-9s %s\n", FP_CLASSES[i], m[j]->name.c_str(), tally[i].example[j].c_str());
    return 0;
}

/* ---------------------------------------------------------------------- */
/* Speed                                                                  */
/* ---------------------------------------------------------------------- */

/* Each loop starts move.l #N,d7 (N patched in) and ends at a $7100. */
struct BenchProg
{
    const char *name;
    std::vector<uint16_t> code;
    double insns_per_iter;
};

const BenchProg BENCH[] = {
    { "alu",  /* add.l d1,d0 ; eor.l d0,d2 ; rol.l #1,d1 ; addq.l #1,d3 ; subq.l #1,d7 ; bne */
      { 0x2E3C, 0, 0, 0xD081, 0xB182, 0xE399, 0x5283, 0x5387, 0x66F4, 0x7100 },
      6 },
    { "memory",  /* 1024 x (move.l (a0)+,d0 ; add.l d0,(a1)+ ; dbra) per iteration */
      { 0x2E3C, 0, 0, 0x41F8, 0x4000, 0x43F8, 0x5000, 0x3C3C, 0x03FF, 0x2018, 0xD199, 0x51CE, 0xFFFA, 0x5387, 0x66E8,
        0x7100 },
      3 * 1024 + 5 },
    { "call",  /* bsr.w ; (addq.l #1,d0 ; rts) ; subq.l #1,d7 ; bne */
      { 0x2E3C, 0, 0, 0x6100, 0x000A, 0x5387, 0x66F8, 0x7100, 0x4E71, 0x5280, 0x4E75 },
      5 },
    { "muldiv",  /* muls.w d1,d0 ; divu.w d2,d3 ; addq.l #1,d1 ; subq.l #1,d7 ; bne (d2 = 7 first) */
      { 0x2E3C, 0, 0, 0x7407, 0xC1C1, 0x86C2, 0x5281, 0x5387, 0x66F6, 0x7100 },
      5 },
    { "fpu",  /* fmul fp1,fp0 ; fadd fp1,fp2 ; fdiv fp1,fp3 ; fsqrt fp1,fp4 ; subq ; bne */
      { 0x2E3C, 0, 0, 0xF23C, 0x4400, 0x3F80, 0x0000, 0xF23C, 0x4480, 0x3F80, 0x0001, 0xF23C, 0x4500, 0x4000, 0x0000,
        0xF23C, 0x4580, 0x4040, 0x0000, 0xF200, 0x0423, 0xF200, 0x0522, 0xF200, 0x05A0, 0xF200, 0x0604, 0x5387, 0x66EC,
        0x7100 },
      6 },
    { "fpu-trans",  /* fsin fp1,fp5 ; fetox fp1,fp6 ; flogn fp2,fp7 ; fatan fp2,fp3 ; subq ; bne */
      { 0x2E3C, 0, 0, 0xF23C, 0x4480, 0x3F00, 0x0000, 0xF23C, 0x4500, 0x4000, 0x0000, 0xF200, 0x068E, 0xF200,
        0x0710, 0xF200, 0x0B94, 0xF200, 0x098A, 0x5387, 0x66EC, 0x7100 },
      6 },
};

double bench_one(const std::string &core_name, bool jit, bool mmu, const BenchProg &p, uint64_t min_insns)
{
    cpu::Config config;
    config.model = 68040;
    config.jit = jit;
    config.mmu = mmu;
    config::EmulatorConfig::instance().jit = jit;  /* UAE's JIT asks here */
    std::unique_ptr<Machine> m(new Machine);
    /* vm_init() talks on stdout: keep the table clean. */
    fflush(stdout);
    int saved = dup(1);
    if(freopen("/dev/null", "w", stdout)) {}
    bool made = m->create(core_name, config);
    fflush(stdout);
    dup2(saved, 1);
    close(saved);
    if(!made)
        return -1;
    uint32_t n = (uint32_t)std::max<uint64_t>(1, (uint64_t)(min_insns / p.insns_per_iter));
    std::vector<uint16_t> code = p.code;
    code[1] = (uint16_t)(n >> 16);
    code[2] = (uint16_t)n;
    for(size_t i = 0; i < code.size(); i++)
        m->mem.write16(CODE + 2 * i, code[i]);
    m->core->invalidate(0, RAM_BYTES);
    double best = 0;
    for(int rep = 0; rep < 3; rep++)
    {
        m->core->restore_context(m->clean.data());
        m->core->set_reg(R::ISP, ISP0);
        m->core->set_pc(CODE);
        auto t0 = std::chrono::steady_clock::now();
        m->core->run();
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if(m->core->pc() != CODE + 2 * (uint32_t)(std::find(code.begin() + 3, code.end(), 0x7100) - code.begin()))
            return -2;  /* did not get to the end */
        best = std::max(best, n * p.insns_per_iter / s / 1e6);
    }
    return best;
}

int bench(uint64_t min_insns)
{
    struct Col { const char *label, *core; bool jit, mmu; };
    /* No UAE --jit: it crashes in its first block here (memory notes:
     * known-dodgy, not pursued). */
    const Col cols[] = { { "uae", "uae", false, false },
                         { "mame-68k", "mame-68k", false, false },
                         { "mame-68k pmmu", "mame-68k", false, true } };
    printf("MIPS (millions of 68040 instructions a second, best of 3, %.0fM instructions per run)\n\n",
           min_insns / 1e6);
    printf("| loop |");
    for(auto &c : cols)
        printf(" %s |", c.label);
    printf("\n|---|");
    for(size_t i = 0; i < std::size(cols); i++)
        printf("---:|");
    printf("\n");
    for(auto &p : BENCH)
    {
        printf("| %s |", p.name);
        fflush(stdout);
        for(auto &c : cols)
        {
            double mips = bench_one(c.core, c.jit, c.mmu, p, min_insns);
            if(mips < 0)
                printf(" %s |", mips == -1 ? "n/a" : "fail");
            else
                printf(" %.1f |", mips);
            fflush(stdout);
        }
        printf("\n");
    }
    return 0;
}

}  // namespace

int main(int argc, char **argv)
{
    Options o;
    std::string replay_spec;
    bool sanity = false, do_bench = false;
    int roundtrip = 0;
    uint64_t min_insns = 50000000;
    for(int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        auto next = [&]() -> const char * {
            if(i + 1 >= argc)
            {
                fprintf(stderr, "%s needs a value\n", a.c_str());
                exit(1);
            }
            return argv[++i];
        };
        if(a == "--seed")
            o.seed = strtoull(next(), nullptr, 0);
        else if(a == "--per-op")
            o.per_op = atoi(next());
        else if(a == "--fpu")
            o.fpu = atoi(next());
        else if(a == "--ops")
        {
            const char *v = next();
            o.lo = (uint32_t)strtoul(v, nullptr, 16);
            const char *dash = strchr(v, '-');
            o.hi = dash ? (uint32_t)strtoul(dash + 1, nullptr, 16) : o.lo;
        }
        else if(a == "--model")
            o.model = atoi(next());
        else if(a == "--examples")
            o.examples = atoi(next());
        else if(a == "--out")
            o.out = next();
        else if(a == "--skip")
        {
            std::string v = next();
            for(size_t p = 0; p < v.size();)
            {
                o.skip.push_back((uint16_t)strtoul(v.c_str() + p, nullptr, 16));
                size_t q = v.find(',', p);
                p = q == std::string::npos ? v.size() : q + 1;
            }
        }
        else if(a == "--sanity")
            sanity = true;
        else if(a == "--msp")
            g_gen.msp = true;
        else if(a == "--raw-ext")
            g_gen.raw_ext = true;
        else if(a == "--known")
        {
            o.known.clear();
            std::string v = next();
            for(size_t p = 0; p < v.size();)
            {
                size_t q = v.find(',', p);
                o.known.push_back(v.substr(p, q == std::string::npos ? std::string::npos : q - p));
                p = q == std::string::npos ? v.size() : q + 1;
            }
        }
        else if(a == "--fp-roundtrip")
        {
            roundtrip = 20000;
            if(i + 1 < argc && argv[i + 1][0] != '-')
                roundtrip = atoi(argv[++i]);
        }
        else if(a == "--replay")
            replay_spec = next();
        else if(a == "--bench")
            do_bench = true;
        else if(a == "--minsns")
            min_insns = strtoull(next(), nullptr, 0);
        else
        {
            fprintf(stderr, "usage: see the comment at the top of tests/test_m68k_diff.cpp\n");
            return 1;
        }
    }
    /* With vm.mmap_min_addr 0 (the kpx machine's need) a low mapping can
     * land at address 0: UAE's JIT, compiled without HAVE_MMAP_VM, takes
     * that for VM_MAP_FAILED, and RAM there would be a null host pointer.
     * The emulator has page 0 taken by then; take it here. */
    mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    cpu::platform_install(&g_platform);
    if(do_bench)
        return bench(min_insns);
    if(!replay_spec.empty())
        return replay(o, replay_spec);
    if(roundtrip)
        return fp_roundtrip(o, roundtrip);
    return sweep(o, sanity);
}
