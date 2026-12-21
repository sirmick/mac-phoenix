# Our changes to MAME's cores

`src/cpu/mame` is MAME source; this is what differs from MAME master and why.
On a sync from MAME, copy the files, then re-apply what is still listed here.

## Local, permanent

| Where | What |
|---|---|
| `m68000/m68kcpu.h` (`/* MacPhoenix */`) | `m68ki_host_op()` and `m68ki_trap_op()`: host ops (`$71xx`) and A/F-line traps reach the `cpu::Core` adapter (`mame_68k_core.cpp`) |

## Sent upstream (MAME master fae79e2a)

Patches in MAME's paths (`git am` in a MAME checkout). Applied here: in
our paths `src/devices/cpu/m68000` is `m68000/`, `3rdparty/softfloat3`
is `third_party/softfloat3`. Drop a patch here once MAME has merged it.

| Patch | Fault | Status |
|---|---|---|
| `0001` odd PC-relative word reads masked to 16 bits | MOVE.W/ADD.W/... (d16,PC) at an odd address put 8 stray bits in the upper word | not yet submitted |
| `0002` rejected FPU encodings take the F-line exception | `fatalerror()` ended emulation on predicates $20-$3F, invalid EAs, undefined opmodes | not yet submitted |
| `0003` FMOVECR's undefined offsets load +0.0 (68040 FPSP) | `fatalerror()` | not yet submitted |
| `0004` softfloat3 e^x, 2^x, 10^x of huge arguments | FETOX & co. of e.g. 1e30 with FPCR round-to-zero never returned | not yet submitted |

Proof, both sides:

- MAME: `m68k_fixes.lua` on `macqd700`, one test per patch: FAIL, fatal
  error, or no return on master; PASS with the patches.
- Here: `ctest -R m68k_diff_sanity` (the PC-relative read must agree with
  UAE; the FPU must neither throw nor hang), and the full sweep in
  `docs/cpu/M68kDiff.md` (1,175 aborts and 86 hangs before, none after).
