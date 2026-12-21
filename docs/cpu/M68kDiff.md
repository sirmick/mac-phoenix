# UAE against mame-68k, one instruction at a time

`tests/test_m68k_diff.cpp` runs the two 68k cores side by side with no ROM
and no Mac OS: the same random machine state, one instruction, and a
comparison of everything the instruction can change. It also measures how
fast each core runs. The goal (cpu/PLAN.md) is MAME cores only, so the
interesting question is where mame-68k is wrong, where UAE is wrong, and
where the manual leaves it open.

```bash
cmake --build build --target test_m68k_diff
./build/tests/test_m68k_diff --out ~/storage/tmp/m68kdiff/run   # full sweep, ~3.5 min
./build/tests/test_m68k_diff --replay KEY:W0,W1,...             # one case, both states
./build/tests/test_m68k_diff --fp-roundtrip                     # FMOVEM.X in/out per value class
./build/tests/test_m68k_diff --bench                            # MIPS per core and loop
ctest --test-dir build -R m68k_diff_sanity                      # basics must agree (labels unit, mame)
```

A sweep writes `summary.md` (per mnemonic: cases, cases that differ, the
categories), `examples.txt` (a few cases per mnemonic with the input state,
what differs and a `--replay` line), `diffs.tsv` (every differing case) and
`cores.log` (what the cores printed). `--ops LO-HI`, `--per-op N`,
`--fpu N`, `--seed N`, `--model 68020|68030|68040`, `--skip OP,...`;
`--msp` lets SR's M bit be set (Mac OS never sets it); `--raw-ext` keeps
reserved full-format index encodings; `--known CAT,...` names categories
reported once instead of per case (default `fpiar,ccr-undef`).

## How it works

- **Machine.** 64KB of RAM at 0 (low 2GB of the host, as the emulator
  has it). Everything else answers reads with a hash of the address and
  keeps what is written there; those writes are compared too. Each vector
  points at its own `$71xx` host op, so the exception taken is the PC
  after the step.
- **Case.** The instruction at `$1000` with random extension words; random
  D0-D7, A0-A6 (mostly pointers into a data area), USP/ISP/MSP, SR (user or
  supervisor, CCR), SFC/DFC, FP0-FP7 (ordinary values, integers, zeros,
  infinities, NaNs, denormals, unnormals, range ends), FPCR rounding and
  precision, FPSR, FPIAR, and the RAM. Keys are reproducible: `--replay`
  builds the same case.
- **Templates.** Every opcode `$0000-$FFFF` (8 cases each; not `$71xx`,
  not STOP, which waits forever in UAE's `step()`). For the FPU, every
  general opmode with register and memory sources in each format, FMOVE
  out in each format, FMOVECR, and FScc with every predicate.
- **Compared.** D/A registers, the stack pointers, CCR, the rest of SR,
  PC or the exception taken, VBR/SFC/DFC/CACR, RAM (the stack area apart),
  writes outside RAM, FP0-FP7, FPCR, FPSR (condition codes, quotient,
  exception, accrued bytes apart), FPIAR. The FPU is loaded and dumped
  by guest FMOVEM; a register that already loads differently is left out
  and counted (see FMOVEM below).
- **Crashes and hangs.** A C++ exception from a core (MAME's
  `fatalerror()`) is caught and reported as `crash`; a case that runs
  for 2 s is a hang (SIGALRM jumps out, the next case restores the whole
  context).
- **Known limits.** UAE keeps its PC as a host pointer: after a jump out
  of RAM it reads 0, so those cases (about 700) are not compared. Bus
  errors are not modelled (outside RAM is always readable). One step per
  case: anything that happens on the next instruction (trace) is not seen.
  UAE `--jit` is not benchmarked: it crashes in its first block here.

## Results (2026-12-19, 68040, seed 1)

547,704 cases; 32,239 differ (5.9%) once the M bit and reserved encodings
are left out, FPIAR (25,080 cases) and documented-undefined CCR bits (8,777)
counted apart. Right and wrong below is from the Motorola manuals (M68000
Family Programmer's Reference, MC68040 User's Manual, MC68881/882 User's
Manual) or, for arithmetic, from MPFR (mpmath, 400 bits).

### mame-68k

| What | Evidence | Effect on the Mac |
|---|---|---|
| **Throws and ends the process** on encodings it does not handle: FBcc/FScc/FDBcc/FTRAPcc predicates `$20-$3F` (865 cases), FMOVECR offsets outside its table (228), FMOVEM with Dn/An or invalid EAs, FMOVE/FPU ops with An or invalid EAs (`GET_EA_FPE`, `READ_EA_*`, `WRITE_EA_*`), FMOVE to FPCR with some EAs | `crash` in the summary; 33 `fatalerror()` sites in `m68kfpu.cpp`. Real hardware takes F-line (vector 11) | Guest code that executes garbage or an unusual FPU encoding kills the emulator instead of taking an exception |
| **Hangs forever** in softfloat's `extFloat80_etox`, `_2tox`, `_10tox` (FETOX, FETOXM1, FSINH, FCOSH, FTANH, FTWOTOX, FTENTOX): 86 cases | They multiply by the base once per unit of the argument until the result is infinite. Rounding toward zero or minus, overflow gives the largest finite number, never infinity: about 2e11 iterations for an argument of 2e11, and none ever ends above 2^64 (`a - 1 == a`). `third_party/softfloat3/bochs_ext/f2xm1.c` | `--replay 5829133aabb987e7:F200,0082` (FSINH of 2e11, FPCR `$A0`) |
| **Odd PC-relative word reads leak 8 bits**: `m68k_read_pcrelative_16()` returns `(w1 << 8) \| (w2 >> 8)` unmasked, so bits 16-23 end up in the destination's upper word (MOVE.W, OR.W, ...), and flags can be wrong | `--replay 4e6f77554d9e3003:303A,8AEB`: D0 `$0000001C` becomes `$002A4C03`, UAE `$00004C03` (right). Same code upstream (mame-src a025aba9) | Rare (odd PC-relative data), wrong data when it happens |
| **Transcendentals inexact**: FSIN/FCOS/FSINCOS off by a few ulps at moderate arguments, from the 10th digit for large ones | cos(-707.18...): MPFR `BFFE:F280AD553C0A24F2` = UAE; mame `...24EC` (6 ulps). sin(-1.3e12): MPFR = UAE; mame wrong at 1e-10 | Numerical results differ from a real FPU (the 68882 is within an ulp or so) |
| Accepts invalid destinations: FMOVE.L FPn,An writes An | UAE takes F-line, as hardware does | Small |
| CINV/CPUSH with scope 00 and other 68040 cache/MMU encodings: no exception where UAE takes one | not checked against hardware yet | |

### UAE (Basilisk II's fork)

| What | Evidence | Effect on the Mac |
|---|---|---|
| **FMOVEM loses -0 and every NaN**: -0 comes back +0; any NaN comes back `FFFF:FFFFFFFFFFFFFFFF` | `--fp-roundtrip`: zero 48.9% kept, NaN 0%; mame 100% everywhere. FMOVEM moves bits unconverted on every 68881/882/040 | The sign of zero and NaN payloads are lost across any FP context save/restore (interrupts, threads, SANE) |
| **Never sets FPIAR** | 25,080 cases; mame sets the instruction's address | Only FP exception handlers read it |
| **Never sets INEX** (FPSR exception byte and accrued) on transcendentals and on FMOVE to integer formats | `fpsr-exc` in fsincos, fmove.l/w/b/s ... | Programs that test inexact see it clear |
| **CHK stacks the wrong return PC**: the CHK's own address instead of the next instruction (format $2 frame) | `chk.w`/`chk.l`, 4,820 cases, only the PC byte of the frame differs | An RTE from a CHK handler re-executes the CHK |
| **BKPT and 68040 F-line MMU encodings stack PC+2** (the extension word already read when `mmu_op()` falls to `op_illg()`) | `bkpt`, `unknown $F520`: frame PC `$1002` vs `$1000` | Handler sees the wrong address |
| **Exceptions with SR's M bit set**: clears M and mixes ISP and MSP | with `--msp`: about a quarter of all exception cases | Mac OS never sets M |
| **Executes invalid encodings**: e.g. BCHG with a PC-relative destination (`$017A`) writes memory instead of the illegal-instruction exception | `dc.w`: 664 vector differences | Garbage executes instead of trapping |
| **CAS.B/CAS.W** on a failed compare replace all of Dc with the sign-extended memory operand; only the operand's size should change | `cas.b` 243, `cas.w` 205 | CAS is rare on the Mac |

### Open (needs hardware data or a closer reading)

- MULU.L/MULS.L 32-bit result with overflow: N and Z differ (65 cases).
- MOVES An,(An)+ / An,-(An): UAE stores the old An, mame the updated one.
- DIVU/DIVS: CCR and frame differences beyond the undefined flags
  (`divu.w` 118); divide-by-zero flags are undefined but land in the
  exception frame.
- FPU opmodes Motorola leaves undefined, and FMOVE.P with k-factors:
  the cores disagree on which take F-line (`FPU` 10,400 cases, `fmove.p`).
- 68040-only: the FPSP instructions (FSIN, FETOX, ... ) trap on a real
  68040 (Apple's System installs the FPSP); both cores execute them as a
  68882 would.

## Speed

`--bench`, 50M instructions per run, best of 3, 68040, this box
(x86-64), the sweep running alongside on another core:

| loop | uae | mame-68k | mame-68k pmmu |
|---|---:|---:|---:|
| alu | 482.7 | 148.9 | 146.1 |
| memory | 302.7 | 82.9 | 76.5 |
| call | 399.7 | 86.7 | 84.0 |
| muldiv | 468.5 | 143.7 | 140.6 |
| fpu | 141.8 | 51.4 | 46.3 |
| fpu-trans | 32.9 | 10.7 | 10.8 |

MIPS. UAE's interpreter is 2.8x (fpu) to 4.6x (call) mame-68k's; the
PMMU (enabled, TC off) costs mame-68k 0-10%. The loops: register ALU, a
1024-long copy-add, BSR/RTS, MULS/DIVU, FMUL/FADD/FDIV/FSQRT, and
FSIN/FETOX/FLOGN/FATAN.

## Fixed (branch m68k-core-fixes, for MAME upstream)

The core is MAME master's `m68000/` (fae79e2a) plus four changes, each a
MAME pull request; `ctest -R m68k_diff_sanity` fails without them (the
disagreeing PC-relative read, a throw, 29 hangs) and passes with them.
`~/storage/work/mame-proof/m68k_fixes.lua` shows each on MAME's own
`macqd700`: wrong value, abort or freeze on master, the right result
with the change.

| Change | Files |
|---|---|
| Odd PC-relative word reads masked to 16 bits | `m68kcpu.h` |
| Encodings the FPU rejects take the F-line exception (vector 11, the instruction's address stacked) instead of `fatalerror()`: thrown as the address-error path does, taken by the execute loop | `m68kmusashi.h`, `m68kcpu.cpp`, `m68kfpu.cpp` |
| FMOVECR's undefined offsets load +0.0, as Motorola's 68040 FPSP (`smovecr`); the 6888x return undocumented values | `m68kfpu.cpp` |
| e^x, 2^x, 10^x of arguments past 16384 / 32768 / 8192 round the overflow or underflow directly (rounding-mode correct, flags raised) instead of looping once per unit of the argument | `softfloat3/bochs_ext/f2xm1.c` |

## Next

1. The transcendentals' accuracy (FSIN/FCOS/... off by ulps, by digits
   for large arguments): argument reduction in `bochs_ext`.
2. Hardware-checked data as the referee: WinUAE's `cputester` results for
   68030/040/FPU, SingleStepTests/680x0 for 68000-era integer behaviour,
   Berkeley TestFloat for basic floatx80 arithmetic.
3. A UAE JIT column, if the JIT is worth keeping (memory notes: not
   pursued so far).
