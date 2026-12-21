# Apple cmdo startup on A/UX 3.1.1

**Original H1 baseline (506ef4cc5)** — at return PC `47f03b48` both machines
reach `open("/dev/uinter0", 2)`. Executor reports ENOENT and exits 1.
On the Q800 it returns fd 3. Apple then attaches shared Macintosh low
memory and calls NewPtr. The unmodified program displayed **ls Options**
under QEMU, accepted Return, printed the directory in CommandShell and
returned to its prompt. See [redirection](#h4--output-and-error) for current behavior.

## Replay

Use a private raw copy of the installed LEMU Q800 disk from the
[reference setup](../cpu/AUX311.md#repeat-the-measurement). The
[twelve SHA-256 pins](../../tools/aux311/hybrid.sha256) identify the
native replay inputs. They do not identify a retail install. Keep local
images and logs outside Git.

```sh
root=$(mktemp -d)/hybrid
python3 tools/aux311/extract.py --hybrid build/auxdisk/original.raw "$root"
manifest=$PWD/tools/aux311/hybrid.sha256
(cd "$root" && sha256sum -c "$manifest")
executor/tests/desktop_hybrid.sh build/executor-desktop "$root"
```

The last command checks CommandShell through the interactive prompt and echo, then
brings cmdo forward, sends Return and checks execution and exit.
Prefix it with `AUX_KEY=command-period` for the cancellation path.
Use `AUX_ALL=1` to select List all files first or `AUX_COMMAND=grep` for the search field. Add an Apple System
disk as the optional third argument to also assert Finder is still active. This uses
the Qt request interface with argv separated by a newline. No placeholder
devices or account files. Both programs reach their AppleDouble companions.
Default extraction still yields 25 files. Hybrid adds eight, including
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
startup observer, not a complete syscall audit. It samples the first 500 outer A-lines and reads only resident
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
in the System heap, released on DisposePtr or machine destruction.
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
  UNIX access to the Mac application heap, window support or general event queue yet.
* Unsupported Toolbox calls stop the UNIX job (status 139 with diagnostic).
  The first window milestone remains open. No Finder launch association yet.

## H2 — Working directory and application resource fork

Three Q800 runs of cmdo ls returned **fnfErr (-43)** for the Pascal
string /mac/bin, despite the directory existing in UNIX. The dialog
still appeared. Return led to /bin/sh and exit 0. This startup path
does not require mounting the UNIX tree as a Macintosh volume.

* At 47e09264 the 52-byte WDPBRec contained ioWDProcID ???? and zero
  ioVRefNum and ioWDDirID. The return had D0=ffffffd5, SR=0008, A0
  unchanged and ioResult=ffd5 at offset 16. No WD reference was issued.
  qType became 5 and ioTrap a260. The reference also wrote a private
  ioCmdAddr, which Executor leaves alone. libmac1_s reads ioResult at
  47e06360 and copies ioVRefNum at 47e063a2.
* At 47e083ac DisposePtr freed that allocation. D0 returned zero,
  SR=0004. Executor removes the alias and releases the backing block.
  HybridWorkingDirectory checks the signed error, unchanged vRefNum,
  an unmapped name and a fault on use after disposal.
  See the later default directory trace below for the nil-name case.
* During UI_ATTACHLAYER the Q800 changed CurApRefNum at 0900 from
  0294 to 040c and CurrentA5 from 00f0c8b0 to 00e768a4 in one run.
  At 47e03b8e the library tests CurApRefNum. With zero, Executor took
  OpenRFPerm at 47e0c12a. With the application fork bound, it follows
  the Q800 branch. UI_SETCOFFNAME locates the imported v1 AppleDouble
  companion. UI_ATTACHLAYER publishes a machine-local refnum 2 for
  its resource entry (334 bytes for cmdo, 75360 for CommandShell).
  Zero means no usable entry. This is a private copy with basic range
  checks. There is no general Resource Manager or shared Finder refnum.
  The Q800 trace establishes the nonzero refnum, not its underlying file.

## H2 — AUXDispatch and the first event polls

Both binaries reach ABF9 at 47e03bf0
with A0=0900 and D0=2. The A/UX header /usr/include/mac/aux.h calls
this AUXDispatch. The selector comes from the stack. On QEMU cmdo
passes a null pointer and 002f (AUX_ATTACHTIMER), then a null pointer
and 002e (AUX_BEGINAPPLICATION) at 47e03c0e. Each consumes six bytes
and leaves a zero long in the Pascal result slot. D0 holds A5 on return.
OSDispatch A88F selectors 0013 and 0011 follow, then EventAvail A971.

The Q800 already had CurApName set to cmdo at 0910 and Ticks at 016a
before selector 47. Ticks advanced from 111e to 111f across the call
and reached 1120 by the first event. The observer samples before and
after each ABF9 and records the 16 bytes written by EventAvail.
The trace establishes observable startup state, not how Apple delivers
asynchronous callbacks.

Executor writes the COFF leaf name to private low memory and samples
Executor's clock at layer attachment. After selector 47 the scheduler
refreshes ticks, global mouse position and modifiers before each run.
Selector 46 marks the application started. These Pascal traps advance
USP and leave the caller's result slot in place. They do not use the
UNIX carry/errno convention.

| Q800 cmdo after AUX_BEGINAPPLICATION | Executor behavior |
|---|---|
| A88F 0013 at 47e09d82 returned 7ffc in a word slot on one boot | Returns the guest PID as an opaque word. The reference value changes across runs. |
| A88F 0011 at 47e09d6a received that word and returned a zero long | Accepts the matching word. Both calls repeat once. The archive identifies a foreground request. Executor has no hybrid foreground switching yet. |
| A971 at 47e0778a with mask ffff returned true, what=15, message=01000002 | One private suspend notification. A mask excluding OS events leaves it pending. |
| Three more polls returned false with null events | Writes timestamp, mouse and modifiers for every result. Finder retains its input queue. |

The synthetic HybridStartup test checks the Pascal slots, masked poll,
suspend and null records, and Ticks against a supplied clock. These
startup events do not implement normal window input or timer interrupts.

## H2 research — COFF process ownership

Apple's [A/UX 3.0 Toolbox manual, Appendix C](https://mirrors.apple2.org.za/www.bitsavers.org/pdf/apple/mac/a_ux/aux_3.0/AUX_3.0_AUX_Toolbox_Macintosh_ROM_Interface_1992.pdf#page=130)
describes the Finder session, maccrt0, uinter0, memory mappings and A-line
dispatch. The following is architectural evidence from an archived System
7.1 tree, conditional on HAS_AUX_PROCESSMGR. The exact build used on the
3.1.1 disk is unverified. Use the Q800 to settle differences.

* [AUX_MakeLayer](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Aux.c#L404-L441) resolves the COFF file, requests
  a Mac process and associates it with the UNIX task. [Switch.c](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Switch.c#L200-L211)
  distinguishes a Mac context switch from switching underlying UNIX tasks.
  [AUX_CoffLaunch](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Aux.c#L128-L142) returns the current Mac PID. Its
  comment describes more work than that implementation performs.
* [Process setup](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Processes.c#L664-L678) opens the resource fork,
  then bypasses CODE 0 for COFF. The [COFF layout](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Processes.c#L590-L598)
  reserves 32 bytes above A5, sizeof(qd) below it and no jump table.
* The [dispatch table](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Data.c#L334-L357) identifies hex 13 as
  [TWGetPID](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/OSDispatch.c#L160-L172) and hex 11 as
  [TWFGSwitch](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/OSDispatch.c#L110-L124), which requests SetFrontProcess.
  Track the Mac identity separately from the UNIX PID. The trace's
  word round trip is only the visible part of the foreground request.

### Ghidra check against the installed files

Ghidra 12.1.4 headless did not auto-detect cmdo. In a temporary project,
compile the [MacOS68k language](../../tools/macdecode/ghidra/MacOS68k)
with that installation's SLEIGH and stock 68000 includes. Use BinaryLoader
with processor 68000:BE:32:MacOS. For the pinned inputs, cmdo text has
matching file offsets at base 10000000. For libmac1_s use file offset
a8, length da90 at 47e00000. This covers text only. No automatic linking.
Check disassembly against QEMU because the A-line p-code does not model
each trap's Pascal stack effect.

* libmac1_s startup at 47e03b70 stores CurrentA5 minus ce in 47ec2204.
  The installed /usr/include/mac/quickdraw.h defines qd via __tb_qdVars.
* cmdo at 1000095c pushes the address at that base plus ca. Its call to
  47e02984 jumps to 47e0a5b4. The wrapper saves D2/A5, loads CurrentA5
  from 0904, passes the pointer to A86E and restores the registers.
  Thus the 206-byte globals end at A5, with thePort at A5 minus four.
  The Q800 argument 00e768a0 and A5 00e768a4 match.

## H2 — COFF process and InitGraf

### Process ownership

* [Runtime](../../executor/core/aux68k/runtime.cpp) finishes UI_ATTACHLAYER
  and stops before the next user instruction. [The host](../../executor/host/auxiliary.cpp)
  switches only from event calls and requests. A CPU slice hook can run
  inside another Toolbox call and must never switch the Mac process.
* [process_coff_step](../../executor/core/romlib/process.cpp) uses the
  existing process list, coroutine, partition, save/restore and exit paths.
  A background COFF process gets 32 bytes above A5 and 206 below. It
  uses the default partition size and skips HFS lookup for SIZE and CODE 0.
  The UNIX CPU and user stack stay private. A bounded turn can yield and
  return to its caller. Reset also unwinds a parked process.
* One hybrid job is supported in automation. Foreground activation,
  resource-map registration, Finder launch, multiple hybrid jobs and
  callbacks from the Mac CPU into UNIX remain open. The Mac partition
  exists, but COFF NewPtr still uses the bounded System heap bridge.

### QuickDraw measurements

The [GDB observer](../../tools/aux311/hybrid_trace.py) samples the QD globals
relative to the supplied thePort slot and the pointer at A5. On the Q800, cmdo passed 00e768a0 at USP to InitGraf
and returned with USP advanced by four. The first long at A5 pointed to
thePort, but thePort itself remained nil. Preserve that distinction.
The [ROMlib call](../../executor/core/romlib/quickdraw/qGrafport.cpp)
runs inside the COFF process without replacing the Window Manager ports.

| Field after InitGraf | Q800 | Executor COFF view |
|---|---|---|
| A5 and pointer stored there | 00e768a4 → 00e768a0 | 00008000 → 00007ffc |
| thePort | nil | nil |
| randSeed | 1 | 1 |
| screenBits rowBytes | 144 for width 1152 | 80 for width 640 |
| gray, first long | aa55aa55 | aa55aa55 |

The guest receives a snapshot of value fields, not a direct mapping.
Private QuickDraw bytes and screenBits.baseAddr are zeroed. The Q800
contains pointers there. Revisit before implementing direct drawing or
making the two views writable by both CPUs. A86E register side effects
beyond stack and PC are not emulated.

### What the tests prove

* Aux68k.HybridGraf executes synthetic COFF, parks at attach, follows
  the A5 pointer after InitGraf and writes two pattern bytes via UNIX.
  It checks the argument was popped and the caller's stack survived.
* QuickDraw.CoffProcessSwitch initializes ROMlib in the child, returns
  to the parent and then resumes the child. It checks two pixels drawn
  into an offscreen port in the child and checks parent drawing, A5,
  application heap and Window Manager port identity after each switch.
  This drawing is driven from the test, not by cmdo.
* The Qt and Chromium fixture replays exercise both original binaries.
  In a separate Chromium check Finder opened Macintosh HD by double-click
  after both jobs stopped. No hybrid application window yet.


## H2 — Manager startup

GetMenuBar (A93B at 47e08692) returns an empty list handle in a
four-byte Pascal result slot. The bridge copies only a verified empty
ROMlib menu bar. A populated menu contains nested Mac pointers and
still needs translation.

The original CommandShell stop at 1002825a was InitCTBUtilities.
[CommandShell startup](AUX-Coverage.md#commandshell-startup) now covers
the Q800 trace, three CTB initialization calls, menu setup and the interactive pseudo-terminal path.

### Measurements and implementation

* On the Q800, thePort stayed nil through InitFonts. InitWindows set it
  to WMgrPort (002b891c in one run), cleared WindowList and established
  MenuList. It stayed there through InitMenus, TEInit, InitDialogs and
  InitCursor. The tracer records both Window Manager ports for comparison.
* Executor uses ROMlib in the background process. InitWindows already
  initializes menus. A second InitMenus checks the list. COFF gets a
  value snapshot of the monochrome port at 8100 with pointer fields
  cleared. The host keeps the actual port. Background startup avoids
  drawing or installing shared system menus. Dialog strings use the
  process heap. Only a nil resume procedure is supported. FlushEvents
  and InitCursor operate on private guest state.
* At 10000588 cmdo calls BlockMove to copy eight bytes from 10003f1c
  into NewPtr(24). GetTrapAddress and SetTrapAddress use index 013e,
  MenuKey (A93E). The vector is private to the UNIX machine. The test
  HybridMenuKey copies and executes a guest handler, returns a Pascal
  result and restores the saved vector. The original unpatched MenuKey
  implementation and chaining through it remain unsupported.
* Later PBOpenWD with no name succeeds and returns a local WD refnum
  (8043 on the Q800, 8003 in Executor). Opening the slash string still
  returns -43. PBGetWDInfo with default inputs returns volume /, vRefNum
  and ioWDVRefNum -1, directory ID 2. HybridDefaultDirectory checks
  the private root reference and the output fields. No shared volume yet.

### Bridge size

Use `git diff --numstat 506ef4cc5 HEAD -- executor/core executor/host`
and subtract removals. This measures net production growth since the
pre-bridge replay, including comments and diagnostics. The earlier UNIX
runtime, test programs, documentation and GDB tooling are excluded.
At 098f83153 this was 509 lines. Through the GetMenuBar stop it is
692 net lines (724 added and 32 removed).

In the [archived System 7.1 Process Manager](https://github.com/Arquivotheca/System_7.1/tree/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr),
65 top-level .c, .h and .a sources total 30,903 lines. The three Aux
files have about 837 lines. Counting those plus C preprocessor blocks
guarded by HAS_AUX_PROCESSMGR in other files gives 1,073 lines including
comments, directives and alternate branches. This estimate excludes
the A/UX kernel, libmac and out-of-directory code. It does not measure
how much of the Toolbox is implemented.


### Qt launch stress

Run the desktop replay above with a private System 7.6.1 image as
argument three and 15 as argument four. This issues 15 cmdo and
CommandShell pairs plus Finder checks in a single process. Repeat
across fresh sessions. Keep stderr. The desktop can report success
even when the guest logs an illegal instruction, so the replay checks
both the log and the exact number of replies.

**Finder 00004d76 fixed, 2026-12-21.** Executor recorded the Mac
process lending a scheduling turn to a COFF job as its launcher. On
exit the Process Manager sent that caller an `aevt/obit` event. During
startup Finder could receive this before it had an object to handle
the notification. In all 23 instrumented failures the event was
`obit`, the first argument at A6+8 was nil and the handler loaded it
into A4. The indirect call took its target from low memory at 011c,
entered 20d0 and eventually hit the illegal word at 4d76. The last
GetResource returned STR# 17000 successfully.

[Process Manager](../../executor/core/romlib/process.cpp) now gives
these jobs the system launcher and resumes the saved COFF caller.
Only a live launcher that accepts application-death events receives
the notification. A desktop fallback does not inherit it.
[ResourceTest.CoffExitDoesNotNotifyCaller](../../executor/tests/resources.cpp)
opts the caller into notifications and checks both the launcher PSN and
its event queue. It failed on the original code and with only the
launcher PSN corrected. Run it without Apple media.

```sh
ctest --test-dir build -R 'CoffExitDoesNotNotifyCaller|CoffProcessSwitch' --output-on-failure
```

Twelve ordinary redirection runs passed before the fix. To expose the
timing window on devel, five independent offscreen Qt sessions shared
two logical CPUs with `taskset -c 1,2`. Each used a fresh data directory,
the same read-only 7.6.1 image and the private hybrid fixtures. Repeat
each row twice within a session and launch the five rows together for
12 batches. Count sessions logging 4d76 even if the exit code is zero.

| Work per session, repeated twice | Before | After |
|---|---:|---:|
| Import fixtures once, query Finder | 0/12 | 0/12 |
| Start CommandShell, immediately aux-stop, query Finder | 9/12 | 0/12 |
| CommandShell with prompt and echo before aux-stop | 0/12 | 0/12 |
| CommandShell and cmdo pairs, final plain ls | 9/12 | 0/12 |
| Same pairs, final ls with redirection | 8/12 | 0/12 |

Three further 15-pair redirection replays passed with the fix.
These are emulated launches. No startup delay or CPU affinity change
is needed in the product.

## H2 — Commando resources and segments

The original COFF
program has launched a second, classic Macintosh program on the same
UNIX CPU. Its executable segments run on Qt and WASM. CommandShell
still stops at CommToolboxDispatch. No visible hybrid dialog yet.

### Trace of the original cmdo ls

1. GetMenuBar returns a guest handle to an empty menu list. OpenResFile
   on `/:mac:lib:cmdo:l:ls` returns -1, ResErr -39 (eofErr), leaving
   CurMap unchanged. The guest opens /mac/lib/cmdo/l/ls through UNIX.
2. NewPtr reserves 200000 bytes, InitZone requests 64 master pointers,
   SetZone selects it, and Apple parses the definition. The guest makes
   33 StringWidth calls during layout. All 33 results matched in order
   between the Q800 and Qt with System 7.6.1. Compare the first word
   on the stack at 47e0b3fc with each traced StringWidth result.
3. OpenResFile on `/:mac:bin:Commando` opens the AppleSingle resource
   fork. CurMap changes to the local refnum. Get1Resource loads the
   1952-byte CODE 0. Apple copies the 1936-byte jump table, changes A5
   and the stack, and patches RecoverHandle. The UNIX CPU executes the
   jump table and all loaded code. No Mac CPU trap vector is replaced.
4. CODE 1 (26838 bytes, 120 entries) calls CODE 14 (2574 bytes, one
   entry). GetNamedResource misses the optional static constructor list.
   After TickCount and UnloadSeg, CODE 2 (15722 bytes, 21 entries) calls
   InitGraf with thePort at A5 minus 0xe34, then OpenPort. The original
   COFF wrapper used A5 minus four. Follow the pointer at A5.
5. The [tracer](../../tools/aux311/hybrid_trace.py) breaks at the JMP
   installed four bytes before each LoadSeg instruction. Waiting for
   the following PC misses entry into the newly loaded code.

### Port handoff

In the Q800 trace, the inner InitGraf wrote 00e4024c at A5=00e41080.
OpenPort at 00e315e0 took a pointer to 108 zero bytes at 00e3f6f6.
On return that address was in thePort. The record contained the screen
bitmap, full screen portRect, visRgn and clipRgn handles 00e10c10 and
00e10c0c. The guest port is distinct from the shared Window Manager port. The following
calls include LoadSeg 3, GetScrap and trap availability checks.
The 500-call observer stopped with the dialog visible. Return executed
the command and exit(0) was recorded.

### Implementation boundaries

[resources.cpp](../../executor/core/aux68k/resources.cpp) reads v1
AppleSingle and % AppleDouble forks in session files. Refnums, handles,
zone allocations and segment targets are guest-local. Names match
exact bytes. The private list of open forks is limited to 16. There
is no Finder file access, resource writeback or general map chain.

Small outer allocations retain the System heap bridge. One large guest
allocation of up to 256 KiB backs the parsing zone. An external live
allocation map reuses gaps. No guest-supplied heap links go to ROMlib.
Guest master pointers are fixed and limited to 1024 per invocation.
HLock and MoveHHi only validate a live handle. The initial PixPat
models the pattern bytes, not nested color handles. StringWidth uses
a temporary ROMlib port with guest font and size. The port snapshot
and rectangle operations remain private to the COFF process. The
generated StringWidth adapter accepts all 255 Pascal string bytes. Only
uncompressed short-format segment tables have been exercised.

HybridResources covers reading through a handle, clearing the master
pointer on release and rejecting invalid offsets. HybridLoadSeg runs
a synthetic segment, unloads and reloads it, and rejects a bad jump
offset. Four extra bytes cover 68040 prefetch at the end of executable
segments. The desktop and browser replays poll across bounded turns.
Six 15-pair desktop batches passed after this change. The intermittent
Qt issue above remains open.


## H2 — Commando port and dialog handoff

**Earlier checkpoint at NewDialog (A97D).** Both Qt and WASM execute Apple's
original cmdo ls through building a 28-item dialog list. The guest stops
at the trap. No window has been created. CommandShell still stops at
CommToolboxDispatch. Use the [replay](#replay) and keep the running
demos separate.

### Port and environment

* The Q800 OpenPort returned two ten-byte rectangular regions. visRgn
  covers the screen (1152 × 870). clipRgn runs from -32767 to 32767
  in both directions. Qt at 640 × 480 produced the corresponding screen
  bounds. The host opens a temporary ROMlib GrafPort, copies value
  fields and both regions, then closes it and restores the previous port.
  [The COFF CPU](../../executor/core/aux68k/graphics.cpp) owns the port
  record and two handles. Follow CurrentA5 → thePort slot → port for
  text metrics and TENew. No framebuffer pointer crosses the boundary.
* The private scrap returns noTypeErr (-102) for a size probe, as
  measured on the Q800. GetKeys returns no keys while in the background.
  SysEnvirons v1 uses Executor's machine information and local volume.
  GetCursor copies a cursor resource, and SetCursor only changes private
  memory. The availability probes for SysEnvirons and StripAddress
  compare private guest thunks with the unimplemented trap address.
* A/UX reports HWCfgFlags 7a00 at 0b22. CODE 2 tests bit 0200 at
  segment offset e6. Without it, the same binary tries to find a cmdo
  resource named ls and proceeds to PBGetFInfo. Setting just that bit in
  private low memory selects the UNIX path, which reads cmdl 129 (506
  bytes) and matches QEMU. Finder's flags stay untouched.

### TextEdit and dialog

The measured TENew call supplies two zero rectangles. The bridge copies
the initial ROMlib text record, removes host pointers, then supplies
private guest text and port references. It does not yet synchronize
edits or hook functions. TextWidth calls for zero and two bytes returned
0 and 11, matching the Q800. After switching back to the application
resource map, the guest calls PtrToHand on 682 bytes starting with 001b.

On QEMU the 30-byte Pascal argument area for NewDialog holds the DITL
handle, refCon, goAway, behind, procID, visible, title, bounds and
storage, followed by the four-byte result slot. The initial call uses
nil storage, procID 1, behind -1 and visible false. The first item is
a radio button titled No marking (ctrlItem + radCtrl = 6). Executor's diagnostic walked all 28
items and measured bounds (top 80, left 80, bottom 375, right 560).
Only the count and total size have been compared
with Apple. That diagnostic did not validate the allocation.

The plan at that checkpoint was to validate every item against the handle's
actual allocation. Translate nested handles, control resources and any
guest callbacks. Trace the original GetDialogItem, NewControl, SetDialogItem and
HiliteControl sequence after NewDialog. Preserve the hidden setup phase
and find the first call that displays the window. Check cancellation,
process exit, Finder redraw and a second launch.

HybridOpenPort checks both region records via guest handle reads and UNIX
write, and rejects an invalid destination. The fixture replays check
OpenPort, cmdl, TENew and the NewDialog stop. Six batches of 15 pairs
passed on Qt. See the later [Finder fix](#qt-launch-stress).

## H2 — Hidden dialogs

**Earlier checkpoint at ShowWindow (A915).** The original /mac/bin/cmdo
with argv ls builds three hidden ROMlib dialogs. Executor measured 28, 25
and 16 items in 682, 608 and 248 bytes. Q800 agrees on the three counts.
The first control on Qt has type 6, title length 10 and initial value 0.
The Q800 log shows type 6 and the ten-byte title No marking.

Between the first NewDialog inclusive and ShowWindow exclusive the saved
Q800 trace has 460 outer A-lines and Qt has 444. Removing EqualString
leaves **436 trap words in identical order**. Both runs search the environment
twice. Q800 reaches a five-byte match on comparison 12. Qt looked for SHELL
and originally exhausted PATH, HOME and TERM. The root account on the
reference disk uses /bin/sh. Adding SHELL=/bin/sh makes Qt match on the
fourth comparison in both loops. Avoid padding the environment to fit
a trace. Matching order says nothing about every output or pixel.

[The generator](../../tools/aux311/bridge.py) produces 27 direct ROMlib
adapters and nine with explicit object policy. See [the handover](AUX-Handover.md)
for extension rules. The COFF process owns the live objects. Guest master
pointers identify private records. ROMlib gets independent objects and
checked copies. A DITL is checked against the logical handle length, down
to each padded item. Only plain controls, text and user items are accepted.
A guest user-item address stays in the private list. Repeated control
lookups cross-check the live ROMlib identity. A failed launch disposes
the objects in the COFF partition. Explicit reset runs there too.

The five observed custom procedure IDs 1010, 1024 and 1028–102A (hex)
use standard backing controls during hidden setup. Their high bits select
CDEFs 257 and 258. The substitutes cannot establish the correct variant,
drawing or tracking. The initial standalone TENew remains a snapshot.
Dialog TENew objects are live with partial selection synchronization.
The guest sees menu headers and partial window records. Direct guest
edits, full regions, nested text references and callbacks remain open.
SetHandleSize copies regular allocations, keeps the master stable and
rejects pinned records, zero sizes and some cross-zone cases. HUnlock
assumes a noncompacting heap. That checkpoint stopped before display.

The synthetic [COFF test](../../executor/tests/aux_dialog.s) runs on the
built-in System with m68k GNU binutils. It checks a word result, signed
long, string, Rect output, by-value Point, Boolean padding, stack balance
and control disposal. It exposed a byte-order error in the first generator.
Point has native fields and requires GUEST<Point>. Rect already contains
guest fields. The test rejects a list one byte short between two successful
launches. HybridHandleResize separately checks data and size after a failed
growth. The private Qt fixture checks call counts and the two successful
lookups. Chromium runs cmdo twice around CommandShell, then a shell pipeline.

## H2 — Foreground dialog

The unmodified cmdo ls shows its first dialog in [Qt](http://devel.home.arpa:8311/cmdo-qt.png)
and [Chromium](http://devel.home.arpa:8311/cmdo.png). The other two stay
hidden. Finder returns after aux-stop. This is a host cancellation.
Return, Cancel, clicking a control and executing ls are still open.

* The Q800 trace shows A915 with 00e15a5c, the first NewDialog result.
  A924 returns that same pointer. On Qt those three values were 00e20a9c.
  The fixture checks identity without fixing the address. The real program
  changes windowKind from dialogKind (2) to 256. Missing that write made
  ROMlib classify the window as a standard dialog and the guest went
  through DialogSelect. Respecting it led to Apple's BeginUpdate →
  UpdateDialog → EndUpdate path as on Q800. Guest visRgn has a stable
  private handle and bounding box. UpdateDialog accepts that identity
  inside a matching update and uses the live ROMlib clipping region.
* ShowWindow requests promotion and yields with its USP, PC and trap
  intact. In the caller's world the Process Manager checks modal and
  switch holds, then runs its existing bring_to_front. The resumed trap
  shows the window. The session supplies bounded turns at event polls
  and explicit requests. An automatic turn runs at most once a tick.
  The front COFF process stays out of ordinary background scheduling.
  Cleanup runs inside the owner partition. aux-stop preserves imported
  files. aux-reset also discards them.
* WaitNextEvent uses ROMlib's event selection without recursively
  invoking host polling. Only activation, update and null events are
  supported. Window messages translate both ways. A timed wait keeps
  its trap frame until an event or deadline. Even a zero-sleep null
  poll yields. Qt asked for zero ticks where Q800 used 32. Qt also
  called TEActivate and handled two updates. Investigate that difference
  before relying on event timing. No keyboard, clicks or mouse regions.
* The title overlaps the radio group. The help and command preview
  are incomplete and the menu bar is blank. Custom CDEFs still use
  ordinary controls. Neither user-item drawing nor callback dispatch
  into the UNIX CPU has been implemented. Do not infer interactivity
  or pixel parity from the API count.
* The synthetic COFF fixture now shows, checks visibility and FrontWindow,
  updates through the guest port, hides, checks FrontWindow is nil and
  disposes. The private Qt replay checks the first dialog's identity
  through redraw. The web test runs two foreground launches, stops both,
  checks Finder and then runs the shell pipeline. Set SHOTS to an existing
  directory for a browser screenshot. A separate Chromium check opened
  Macintosh HD by double-click after both launches.


## H3 — Return and Cancel

The stock cmdo ls program now accepts Return, closes the Toolbox
session, runs /bin/sh and executes /bin/ls. The browser returned
the following combined output on the private fixture, including the
command echo. The shell and ls both exited zero.

```text
ls
bin
dev
mac
shlib
tmp
```

The Cancel equivalent verified on Q800 is Command-period. It leaves
output empty and exits 1 without executing the shell. Both paths
returned to Finder twice on Qt with System 7.6.1 and twice in one
Chromium session. The browser uses the mapped Command modifier and
actual keyboard events on the focused canvas. Qt automation uses
aux-key to post a keyDown to the Mac event queue after checking
foreground ownership. Neither path supplies a command string to sh.

### Differential evidence

The isolated Q800 snapshot produced private logs in
build/auxdisk/trace. Keep census.log as the original successful run.
return.log and cancel.log include WaitNextEvent records. In signal.log
the observer also printed the 12-byte action at argument b of
sigaction (#129, a = 15) and stopped at the installed handler address
after A9F4 to inspect USP. The snapshot has been stopped.

* The Return message was 0000240d with modifiers 0080. Command-period
  was 00002f2e with 0180. Commando highlighted item 26 or 25 respectively
  and delayed eight ticks. The bridge parks on that trap until its deadline.
* Both paths disposed three dialogs, closed the Commando map, released
  handles, restored the previous zone, disposed the parsing heap, restored
  the empty bar and trap vectors, then reached ExitToShell. Return also
  called HideWindow. The zone base originally failed DisposePtr with
  MemErr -110. The private allocator now retires inactive zone pages and
  their remaining handles together after checking for live pinned objects.
* A9F4 at 47e0c500 did not resume at 47e0c502. The Q800 ran the handler
  installed for signal 15 at 10000496. USP moved from 3ffffbf8 to
  3ffffb34, a 196-byte frame. Its first four longs held a return address
  at USP+36, signal 15, zero and a context address at USP+44.
  The bridge takes the target from the guest disposition. It supplies
  those arguments and only supports handlers that exit or exec.
  The saved context is empty and returning hits an illegal instruction.
  This is not general UNIX signal support.
* The Mac partition closes before the UNIX handler runs. Return went
  through the guest execve syscall to /bin/sh. Executor observed a fork,
  /bin/ls exec, write, wait and zero exits. Command-period reached the
  guest exit syscall with status 1. The synthetic HybridExitToShell test
  also checks the first handler argument and rejects an odd address.

That checkpoint used aux-exec. Finder launch, Terminal integration,
mouse input, custom CDEFs, user-item drawing, faithful help and preview
and nonempty menu restoration remain open. No CommandShell or Apple ROM
is needed for this Executor replay. The original A/UX files are required.


## H3 — Mouse and callbacks

[Qt checkbox](http://devel.home.arpa:8311/cmdo-qt-all.png) ·
[Chromium checkbox](http://devel.home.arpa:8311/cmdo-all.png) ·
[Chromium radio](http://devel.home.arpa:8311/cmdo-long.png)

The isolated Q800 observer followed a click at global (387,441).
FindWindow returned inContent. GlobalToLocal produced (51,146).
FindDialogItem returned zero-based 3. DialogSelect returned true.
The preview became ls -a and Return led to execve with /bin/sh,
-fc and ls -a, then exit 0. The observer now logs the first four argv
strings in census mode. Keep the output private. The VM was stopped.

The Qt replay clicked (107,221) on its smaller screen. Both targets
identified item 4. In Chromium, Playwright clicked the checkbox, checked
the command drawn by QuickDraw and verified that the actual guest ls
output included . and .. before bin, dev, mac, shlib and tmp. A press
on Cancel released outside left the dialog running. Clicking Cancel
exited 1 with no output. Selecting Long format and clicking the ls
button ran ls -l and exited 0. This last browser case supplies synthetic
/etc/passwd and /etc/group with one root entry each. Without those files
ls -l reported that passwd could not be opened and exited 2. The images,
host accounts and packaged filesystem are unchanged.

### Implementation and limits

* The host passes mouse events to the front process. DialogSelect uses
  ROMlib hit tests and highlights standard controls. It yields with the
  guest trap intact until mouse-up, checks the release point and returns
  the selected item. The guest decides which option or action that means.
* The Q800 outer trace hid QuickDraw and TextEdit work done during
  UpdateDialog. With AUX_NESTED the observer keeps the A-line breakpoint
  armed and records those entries without losing the outer return.
  In this reference, CDEF 258 and user items 21 and 23 account for the
  guest drawing calls. The procedures paint group frames and titles,
  help and command text. Their Pascal calls include nested TESetText,
  EraseRect, TEUpdate and TETextBox. The initial help has 83 bytes and
  the preview changes from two bytes to five for ls -a.
* ROMlib draws standard items. The bridge hides the backing controls for
  the guest frames during that draw and queues intersecting drawCntl and
  user-item procedures on the UNIX CPU. Each returns through a private
  AFFF trap at 8230. The bridge verifies Pascal stack cleanup, restores
  integer registers, USP, PC and SR, then continues the remaining draws.
  The existing CPU slice budget applies. A synthetic dialog calls GetPort
  inside a user item and checks the arguments, register and stack state.
* Current support assumes a matching active dialog port, one update at a
  time and CDEF 258's measured drawing variants. It does not implement
  general control definition messages, CDEF 257 popup tracking, arbitrary
  nested drawing, or direct text editing. TE text bytes and length are
  mirrored through private handles. The Mac menu bar is still empty.
  Rendering and event counts can differ from Q800.

## H3 — grep

[Browser screenshot](http://devel.home.arpa:8311/cmdo-grep.png) ·
[Combined coverage](AUX-Coverage.md) · [Retro](AUX-Retro.md)

The second definition is /mac/lib/cmdo/g/grep. Extract a fresh
`--hybrid` directory for 33 files. bin/grep was already a base tool.
The browser test still accepts the earlier ls-only fixture and only
runs the grep cases with the new definition. The native grep test
requires it.

* Q800 ran `/mac/bin/cmdo grep </tmp/lines` with alpha and beta on
  separate lines. WaitNextEvent delivered 0e65 and 1174 to the field.
  The accepted command was `/bin/sh -fc 'grep et'`. The result was
  beta and status 0. The snapshot has been stopped.
* Qt uses the same two ADB key messages and supplies the two lines via
  aux-input followed by aux-eof. The trace checks a 30-item, 604-byte
  dialog, two TEKey returns, the seven-byte preview, exec of sh and grep,
  five bytes written to stdout and both exits. Command-period cancels
  without exec. The Qt automation accepts a hex key message as well as
  the named Return and Command-period requests.
* Chromium types etx into the focused form and checks the drawn preview,
  deletes x, presses Return and checks the entire result including the
  echo. It repeats with zzx, deletes x and checks grep zz returns status
  1 with only the echo. Both return to Finder.

CDEF 257 now draws the Output and Error controls on the guest CPU.
CDEF 258 variant 10 needs a saved clip region, font metrics, a pen
position and text drawing. Each temporary region has a private handle.
GetClip copies the live region to the guest. SetClip restores the saved
Mac object. Direct changes to the guest region are ignored. TextEdit
edits update the guest text bytes, logical size, selection, activation
and length. This matters because Commando calls GetHandleSize after a key
and reads the bytes itself. The generator emits the same synchronization
for TEDelete. Free-form text selection, popup tracking and arbitrary
region mutation have not been verified.

## H3 — Files to search

[Picker](http://devel.home.arpa:8311/cmdo-files.png) ·
[Command preview](http://devel.home.arpa:8311/cmdo-selected.png)

On the isolated Q800 snapshot, grep item 19 opened dialog 4000.
The CODE 1 stub at offset 6772 executed ADEA with the return address
on top of the selector word 4 (SFPGetFile). The frame is 38 bytes.
The modal filter, hook and file filter were A5+1450, A5+1442 and
A5+1458. The reply pointer was A5−3982. The observer now resumes
at the stacked return address. With /tmp/lines containing alpha and
beta on separate lines, Add and Done gave the command
`grep et /tmp/lines`, matching beta and exiting zero.

The important state was outside SFReply. CODE 4's hook built a linked
list at A5−4222. Each 22-byte record contains a parent ID, volume,
Pascal leaf, two independent C string pointers and next pointer at +18.
The observed path strings were both /tmp/lines. The application frees
all four objects separately. Executor calls the guest's C allocator via
its A5+666 jump-table slot, saving registers and retrying across normal
CPU slices. A private return trap checks stack cleanup. The original
guest command builder handles quoting and execution.

This is a compatibility adapter for the measured Commando layout.
It checks the selector, resource ID and hook slots and recreates the
hook's result. It does not run arbitrary Standard File hooks. The
original DITL supplies the window items. Executor implements browsing
and selection with ROMlib controls, Up and Root, keyboard navigation,
typeahead, Add, Remove, Done and Cancel. The picker and getdirentries
use FileTree::children, including empty guest directories. A path can
only be selected from the session file map. There is no host file
picker or host path lookup. The current SFReply uses a provisional
working directory and TEXT type. It limits names to 63 bytes and paths
to 255 bytes. File filters, aliases, other selectors and volumes remain
open. Verify before generalizing to another Commando build.

Run the desktop replay with AUX_COMMAND=grep AUX_FILES=1. It imports
one file and checks the guest open, five-byte write and zero exits.
Chromium creates both files using the original shell, closes stdin,
cancels and reopens the picker, tests removing and adding files, and
checks exact output. Selecting /tmp/lines and /tmp/two words produced

```text
grep et /tmp/lines '/tmp/two words'
/tmp/lines:beta
/tmp/two words:zeta
```

The Q800 reference covers single selection. Multiple selection and
cancellation are Executor tests. The disposable reference VM is stopped.

## H4 — Output and Error

**Verified on the Q800 reference, Qt and Chromium.** In Commando ls,
open Output & Error, hold Output, drag to New File and release. Enter
h4out in the private root. Do the same with Error and h4err. Continue
and run. The preview and the command passed to Apple's sh agree.

```sh
ls >/h4out 2>/h4err
```

On Q800, wc reported 30 lines in h4out and zero bytes in h4err. The
Executor fixture has different files. Chromium read both files back
with Apple's cat and checked the exact listing, including the two files
created by the shell before ls ran. Invalid grep pattern `[` exited 2
and wrote the bracket diagnostic only to the selected error file.
Existing File plus append kept the original line. Same as Stdout
generated `2>&1`. Null Device discards writes and reads EOF. Console
writes go to the session output. Reading the console is still unsupported.

### How the call returns

* HandToHand copies guest handles in the UNIX machine. The temporary
  screen port used for the opening animation has its own ROMlib port
  and clip region. FixRatio, FixMul and FixRound use the existing Toolbox.
* DialogSelect sends testCntl and autoTrack to the guest CDEF 257 on
  the UNIX CPU. The reference showed InsertMenu with −1, PopUpMenuSelect,
  DeleteMenu and SetItemMark. The original CDEF applies the result.
  ROMlib draws the flat menu and tracks mouse positions across host
  turns. Stop while held restores the saved screen and removes the menu.
  Arbitrary hierarchical tracking and other CDEF actions remain open.
* Pack3 selector 3 at A9EA returns in place after 28 bytes. Selector 4
  at ADEA pops the glue return and arguments, 38 bytes total. Commando
  uses DITL 4006 for a new file and 4003 for an existing one. Both
  return one 74-byte SFReply. Only DITL 4000 calls the guest allocator
  for a multi-file list. New File rejects an existing name. Use Existing
  File for the explicit truncate or append choice. Leaf names are limited
  to 63 bytes and these pickers limit the complete path to 255 bytes.
* PBGetWDInfo returns the directory ID. AUXDispatch 25 returns the
  private root volume reference −1 and 28 resolves a directory ID and
  C leaf to a UNIX path. Only the session tree participates. A single
  temporary working directory serves the current non-root selection.
  Commando constructs the quoted shell command itself.

### Evidence

The private logs are in `build/h4`. `post.log` contains the h4out
and h4err shell arguments. `red.log` captures both Pack3 frames and
the IDToPathRec. In the complete census trace `first-full.log`, one
keystroke was dropped, giving h4ot. The Qt coverage replay uses that
same spelling. See [coverage regeneration](AUX-Coverage.md#regenerate).
The reference VM is stopped.

For the Qt replay use `AUX_REDIRECT=1` with desktop_hybrid.sh. The
aux-drag request queues down and release at separate global coordinates.
The browser test uses real pointer events and checks cancellation,
release outside the menu, stopping with a menu open, file contents,
diagnostics and return to Finder. Both WASM configurations passed
on the configured test image and 7.6.1. The unrelated intermittent
Finder fault at 00004d76 occurred on one plain grep replay. That
replay passed on retry.
