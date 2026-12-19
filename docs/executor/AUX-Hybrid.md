# Apple cmdo startup on A/UX 3.1.1

**Original H1 baseline (506ef4cc5)** — at return PC `47f03b48` both machines
reach `open("/dev/uinter0", 2)`. Executor reports ENOENT and exits 1.
On the Q800 it returns fd 3. Apple then attaches shared Macintosh low
memory and calls NewPtr. The unmodified program displayed **ls Options**
under QEMU, accepted Return, printed the directory in CommandShell and
returned to its prompt. See [H2](#h2--the-first-toolbox-allocation) for the current stopping point.

## Replay

Use a private raw copy of the installed LEMU Q800 disk from the
[reference setup](../cpu/AUX311.md#repeat-the-measurement). The
[ten SHA-256 pins](../../tools/aux311/hybrid.sha256) identify the
native replay inputs. They do not identify a retail install. Keep local
images and logs outside Git.

```sh
root=$(mktemp -d)/hybrid
python3 tools/aux311/extract.py --hybrid build/auxdisk/original.raw "$root"
manifest=$PWD/tools/aux311/hybrid.sha256
(cd "$root" && sha256sum -c "$manifest")
executor/tests/desktop_hybrid.sh build/executor-desktop "$root"
```

The last command succeeds when **both** original binaries reproduce the
current PBOpenWD stop after a successful allocation. Add an Apple System
disk as the optional third argument to also assert Finder is still active. This uses
the Qt request interface with argv separated by a newline. No placeholder
devices or account files. Both programs reach their AppleDouble companions.
Default extraction still yields 25 files. Hybrid adds seven, including
/shlib/libmac1_s. Terminal continues to package only PROGRAMS.

For the success trace use QEMU 10.0.13 q800, 128 MiB, Quadra 800 ROM,
68040, 1152×870, no network, disposable `-snapshot` with a private
`-gdb unix:/absolute/path/gdb,server=on,wait=off`. Boot to Finder,
open CommandShell from the Apple menu and wait for the prompt in /.
From the worktree, substitute the socket path below.

```sh
gdb-multiarch -nx -batch -ex 'set pagination off' -ex 'set confirm off' \
  -ex 'set architecture m68k' -ex 'set endian big' \
  -ex 'target remote /absolute/path/gdb' \
  -ex 'source tools/aux311/hybrid_trace.py' -ex detach >cmdo.log 2>&1
```

While GDB (tested with 16.3) waits, type `/mac/bin/cmdo ls` in
CommandShell. Press Return in the dialog. The observer finishes at
exit entry. It assumes this kernel's vectors at VBR zero and captures
URP at cmdo entry 100001ee. Launch only this workload. It follows the
address space through exec while URP is unchanged. This is a targeted
startup observer, not a complete syscall audit. It reads only resident
direct 4 KiB pages. An empty memory sample is inconclusive. Avoid user
breakpoints on TRAP instructions. In a control run TRAP #15 selectors
came back unchanged and cmdo exited early. Kernel vector breakpoints
repeatedly preserved the successful UI path.

## Differential trace

Hex values below. Compare by return PC, selector, path and order.
Treat fds, PIDs, shared memory IDs and pointers as run-local roles.
The tracer logs D0, D1, carry, A0 and up to 64 bytes per ioctl direction.
TRAP #0 reads arguments from USP+4. TRAP #15 starts with A0,D1,A1.

* Earlier differences are real. Apple's #127 returns 403 and #128
  sets 41f while returning 403. Executor starts with zero and returns
  zero on set. #100 succeeds on Apple and is unsupported here. Apple
  reads /etc/passwd and //.aux_prefs. It misses //System Folder and
  /mac/sys/System Folder/%System but opens /mac/sys/System Folder/System.
  Executor lacks these inputs. Both still open /mac/bin/%cmdo.
* The reference stack is near 40000000. Executor uses the top of the
  32-bit address space. The library trap sites match across both.

| Q800 operation | Measured result, carry clear |
|---|---|
| open /dev/uinter0 and /dev/console read/write | fds 3 and 4 |
| #54 fd 3 UI_GETVERSION 20005100, arg 0 | D0=5 D1=ffffffff |
| UI_SYNC 80045132, pointed word 00000000 | D0=0 |
| #52 shmsys (3, 744c4f57, 0, 180) | shmget key tLOW, mode 0600, id 12c |
| #52 shmsys (0, 12c, 1, 2000) | shmat returns **0**, CurrentA5 at 904 readable as 00f0c8b0 |
| getpid, reopen /dev/uinter0 | task id, fd 5 |
| fd 5 UI_SETCOFFNAME c00a513f | task id, path pointer 47ec2334, length 000d unchanged, close fd 5 |
| fd 3 UI_ATTACHLAYER 800a5125 | layer 0, size 00070000, flags 5880 |
| fd 3 UI_SET 20005101 | immediate arg **1**, D0=0 |
| 47e08352 A11E NewPtr | D0=34 bytes in, A5=00e768a4, resumes at 47e08354 with D0=0 A0=00e00a20 |

The first A-line wrapper saves A5, loads it from 904 and moves A0 to
D0 on return. CurrentA5 changed between attach and the call. UI_SET
did not supply a user code pointer in this run. No explicit UI_ROM or
UI_MAP preceded NewPtr. The trace establishes access to low memory,
not the full extent or lifetime of the shared segment.

After NewPtr the observer restricts logging to open, execve and exit.
It saw //mac/lib/cmdo/l/ls and //mac/bin/Commando opened with 80000002
returning fd 94, plus a plain open of /mac/lib/cmdo/l/ls returning 5.
Return led to execve /bin/sh at 47f05e84 and exit(0) at 00009cb2.

## H2 — The first Toolbox allocation

Both original cmdo and CommandShell now run through the measured device
sequence and NewPtr on Qt and WASM via aux-exec. With /dev/uinter0
enabled the A-line exception parks the COFF CPU at vector 10, like the
syscall gates. The runtime reads the opcode at the saved PC, allocates
a cleared nonrelocatable block with ROMlib NewPtrSysClear and resumes
the COFF wrapper at PC+2 with A0, D0 and its own MemErr updated.

| Executor observation | Value |
|---|---|
| libmac1_s NewPtr at 47e08352 | D0=52 decimal, A0 returns 00e00000, MemErr=0 |
| Next A-line at 47e09264 | A260, D0=1 (PBOpenWD), A0=00e00000 |
| WDPBRec at A0 | ioNamePtr points to Pascal /mac/bin on the UNIX stack, ioVRefNum=0, ioWDDirID=0 |

The two address spaces remain separate. The Macintosh block stays
in the System heap, released with DisposePtr on machine destruction.
Directly reusing a Macintosh address worked on Apple System 7.6.1 but
failed in the default configuration. The COFF CPU reserves page zero.
It now sees bounded aliases in a 64 KiB window at 00e00000, with at
most 64 live blocks. The slow memory path translates only live bytes.
A nested pointer in those bytes still belongs to COFF. Never pass the
whole parameter block straight through to ROMlib.

The synthetic Aux68k.HybridMemory test writes through A0, reads via a
UNIX syscall, checks release and faults on byte 53. The desktop replay
checks both original binaries and the pathname. The browser tab_aux.mjs
test includes them when given a hybrid extraction. A separate Chromium
check opened Macintosh HD by double-click after both failures. A Qt
diagnostic run with System 7.6.1 showed the same A5, SP, CurrentA5,
TheZone, ApplZone, MemErr and FreeMem before and after each launch.

Limits for this experiment:

* Only the automation runtime provides the allocator. The packaged
  Terminal still runs the shell set. Console open is supported without
  console I/O. UI state models the observed startup sequence only.
* tLOW uses the private low page with a provisional CurrentA5 of 8000.
  It does not share Finder globals or implement task switching. Fork
  after attach is unsupported. The bridge has no general shared memory,
  application heap, DisposePtr trap, or window/event support yet.
* Unsupported Toolbox calls stop the UNIX job (status 139 with diagnostic).
  The first window milestone remains open. No Finder launch association yet.

Next measure the same PBOpenWD on the reference. Extend the GDB observer
past the first A-line and capture the 52 bytes before and after, D0 and
the WD reference consumed next. Test the smallest working-directory
translation against the imported tree before committing to a volume format.
