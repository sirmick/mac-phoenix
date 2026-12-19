# H1 — Apple cmdo startup on A/UX 3.1.1

**First blocking difference** — at return PC `47f03b48` both machines
reach `open("/dev/uinter0", 2)`. Executor reports ENOENT and exits 1.
On the Q800 it returns fd 3. Apple then attaches shared Macintosh low
memory and calls NewPtr. The unmodified program displayed **ls Options**
under QEMU, accepted Return, printed the directory in CommandShell and
returned to its prompt. Executor has no hybrid UI yet.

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
known failure. Change that assertion when adding the device. This uses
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

## H2 first experiment

Use NewPtr(52) as the first bridge test. Check the returned block is
writable and accessible from the COFF CPU and that Finder's heap and
A5 survive. Test shared low memory at zero and a changing CurrentA5.
Do not assume the pointer can be passed directly to ROMlib or that the
entire Apple shared segment is required. Compare the smallest Apple
sample with this trace before broadening the driver.
