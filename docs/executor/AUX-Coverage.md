# A/UX API coverage

Open **Libraries → A/UX API coverage** in MacDecode or open the generated
`aux-coverage.html` directly. It runs offline. The default view shows
the gaps in the successful Q800 workload in order of first use. Select a
row for its sources, aliases, Qt hits, Q800 PC, matching CFM-68K exports
and limitations. Filter by family, search a wrapper name, or export the
filtered list as CSV. **Generated Pascal** lists 159 adapters. Qt reached 85 in cmdo and 120 across the measured programs. **New in grep**
shows the 13 entries added by grep with stdin and selected files.
**New in redirection** shows 15 additional Q800 entries.

## Missing APIs by program

[Program gaps](http://devel.home.arpa:8311/#apps) combines the four
paired Commando replays and a mounted CommandShell session on Qt.
Select a program to see its calls. The CSV includes the same counts.

| Program | Routed / observed | Continued after calling |
|---|---:|---|
| CommandShell | 145 / 147 | setregid, setreuid |
| cmdo | 171 / 171 | — |
| sh | 24 / 25 | nice |
| ls | 12 / 12 | — |
| grep | 9 / 9 | — |
| cat | 8 / 8 | — |
| kill | 2 / 2 | — |
| cc | 13 / 13 | — |
| cpp | 9 / 9 | — |
| ccom | 11 / 11 | — |
| optim | 9 / 9 | — |
| as | 15 / 15 | — |
| ld | 15 / 16 | times |
| make | 20 / 21 | alarm |
| vi | 24 / 25 | alarm |

The union has 240 routes for 247 distinct calls. Seven gaps appeared
in these successful runs. Another 995 unrouted entries were absent.
The current route count includes chmod on mounted ext2 only.
A route may cover only the arguments that occurred here. Opening a
Commando definition does not launch the utility it describes.

The mounted trace records the parent and child at fork. A child inherits
its parent's image until exec succeeds. Only known executable names go
into the report. Older paired logs use the single-child convention.
The cmdo and CommandShell columns retain their original meaning of
PID 1 across exec in the four pairs. The mounted run adds per-program
hits only, so the 172-entry Q800 comparison stays comparable.

## CommandShell startup

[Startup evidence](http://devel.home.arpa:8311/#commandshell) ·
[Entries not reached by CommandShell on Qt](http://devel.home.arpa:8311/#view=CommandShell+unreached)

The extended Q800 startup sample contains 620 outer A-lines. All 87
distinct entries have a route, and the Qt CommandShell replay exercised
85. The Q800 also used SetControlValue and SetControlMaximum. The sample
excludes UNIX and device calls, which appear in the program table.

### Terminal Manager

GetString and DetachResource supply CommandShell VT102. The guest opens
the console pair C0 and forks a UNIX child for C1. The child opens the
slave and execs /bin/sh. The parent watches the master with UI_SELECT
and select. It follows the private WindowList to process output. The
keyboard replay runs echo pty and observes the next prompt.
[Launch and limits](AUX311.md#apple-commandshell).

All 14 Communications Toolbox selectors in this Q800 startup sample
returned in the Qt replay. TMKey ($0304) was also observed in a separate
Q800 keyboard trace. It runs CommandShell's Pascal sendProc on the guest
68040. Only its guest write syscall feeds the PTY. TMStream draws the
returning bytes. The bridge keeps guest TermRecords and configurations
separate from ROMlib. Text rendering is limited to a nine-point Monaco
grid and the [measured mac2cs controls](AUX311.md#edit-a-file-with-vi).

The fixture checks that reloading STR 1003 yields a distinct handle,
resizes to 80 columns by 24 rows with 6 × 11 cells and draws two lines.
Another run changes the config address and must stop. To regenerate the
optional positive Qt trace from the repository root, use a private build
directory and pass the resulting file to the report as `--terminal-probe`
alongside `--commandshell`.

```sh
t=build/scroll/shell/tm
mkdir -p "$t"
m68k-linux-gnu-as -I executor/tests --defsym truncate=10 executor/tests/aux_dialog.s -o "$t/tool.o"
m68k-linux-gnu-objcopy -O binary -j .text "$t/tool.o" "$t/program"
m68k-linux-gnu-objcopy -O binary -j .tool "$t/tool.o" "$t/T"
QT_QPA_PLATFORM=offscreen EXECUTOR_AUX_TRACE=1 build/executor-desktop \
  --data "$t/data" --timeout 30 --screenshot "$t/probe.png" --screenshot-delay 1 --quit \
  --request "aux-load /T $t/T" --request "aux-load /term $t/program" \
  --request 'aux-exec /term' --request aux-poll --request drawn >"$t/probe.log" 2>&1
```

### CommandShell menus

CommandShell setupMenus loads MENU 128, adds DRVR entries with AddResMenu,
loads 129 through 134 and inserts FONT resources at the start of menu
132. It measures fonts with GetFNum, RealFont and CharWidth and removes
items with DeleteMenuItem. It inserts all seven menus in order with
beforeID zero. DrawMenuBar still requires the foreground. This checkpoint
exercises construction and teardown in the background. Interactive
menu selection in a running CommandShell is untested.

Both systems started with nine items in MENU 132. The Q800 added 14
and removed 11, leaving 12. Executor on System 7.6.1 added nine and
removed seven, leaving 11. The font environments differ. The traces do
not isolate the reason for each individual choice.

GetMenu reuses the guest Resource Manager's master. The bridge validates
the variable-length MENU, builds a private ROMlib menu with the standard
text definition and copies back flags, title and item records. The Mac
definition handle stays private. Custom MDEFs, malformed item records
and resource menu types outside the measured cases are rejected. The
synthetic COFF fixture also covers AppendMenu and SetItemCmd, which
CommandShell calls later in the Q800 trace.

### Communications Toolbox

CommandShell initWorld calls three Communications Toolbox initialization
routines. In the Q800 observation A0 points at the big-endian selector
word. Each trap leaves A0 and USP unchanged and returns with Z set.
The caller removes the selector and takes the result from D0.

| Selector | Call | Trap PC | D0 before | D0 after |
|---|---|---|---|---|
| $0401 | InitCTBUtilities | 1002825a | 100271e0 | 10020000 |
| $0501 | InitCRM | 100280f2 | 10027390 | 10020000 |
| $0301 | InitTM | 100278d6 | 10026aa4 | 00000000 |

The bridge calls ROMlib's existing InitCRM and reproduces the other two
startup replies. The A08B inventory row counts once. Expand its selector
table to distinguish application calls from the separate guest probe.
The synthetic guest checks register, stack and flag results, and rejects
an invalid TMNew block and a wrapping address.

To reproduce, boot the isolated [Q800 snapshot](AUX-Hybrid.md#replay).
Quit the existing CommandShell so the Apple menu will launch a fresh
process. Run the GDB command there with `AUX_COMMANDSHELL=1 AUX_CENSUS=1` in its
environment and then open CommandShell from the Apple menu. Save the log
privately. Use `--commandshell build/pty/q.log` when generating
the report. The observer stops after the startup sample. The private key trace is in build/pty/keys.log.

## Where manual work remains

The 230 routed Toolbox words split into three groups.

| Report filter | Count | Who handles the call |
|---|---:|---|
| [Direct ROMlib](http://devel.home.arpa:8311/#view=Direct+ROMlib) | 126 | Generated stack or register access, checked arguments, ROMlib call and return, with shared conversion helpers |
| [Custom handlers](http://devel.home.arpa:8311/#view=Custom+handlers) | 53 | Generated stack or register access and return, handwritten behaviour for object lifetimes, private state, callbacks or waits |
| [Handwritten Toolbox](http://devel.home.arpa:8311/#view=Handwritten+Toolbox) | 51 | Guest memory, resource files, startup, trap patches, register calls, file pickers and exit |

The other 83 routed entries cover UNIX, uinter0 and selector dispatch.
The bridge generator covers none of those. Eleven handwritten Toolbox
words have simple Pascal signatures, but call private services. For example,
CurResFile reads the COFF process's resource map. Calling the Mac Resource
Manager directly would query the wrong map.

The cleanup moved ten custom handlers and three handwritten calls to
direct generation. Four more handwritten calls gained generated Pascal
wrappers around guest font and cursor operations. Both TENew modes now
share a single adapter. All 6,182 bridge trace entries matched in order
across the four Qt replays. This compares dispatch and outcomes. The
synthetic COFF test also checks results, including a 255-byte string,
a nonzero text offset and rejection of address wraparound.

## Register calls

[Generated registers](http://devel.home.arpa:8311/#view=Generated+registers)
covers 20 traps. The four Qt workloads exercised 11 formerly handwritten
routes. Eight were added in the first register batch and GetPtrSize followed for terminal configuration. The then-existing 128 Pascal cases stayed
byte-identical. The four Qt replays again matched all 6,182 bridge events
in sequence. [Register gaps](http://devel.home.arpa:8311/#view=Register+gaps)
shows 47 unrouted signatures. Of 72 ordinary register registrations in
the report, five routed ones still use hand-written dispatch. Flag traps
and aliases with special entry points are outside this count.

[The generator](../../tools/aux311/registers.py) checks register metadata
against the generated ROMlib header. Only explicitly enabled entries emit
code. Arguments come from the UNIX CPU. A pointer in A0 requires a checked
guest copy or a private handler. Out and InOut designate register results.
Only declared registers change. RTE restores condition codes from the saved
status word. No arguments are popped from USP.

* Six direct calls cover ReadDateTime, SetDateTime, SecondsToDate,
  DateToSeconds, StripAddress and SwapMMUMode. DateToSeconds rejects a
  month outside 1–12. SetDateTime returns the existing ROMlib clock-write
  error. The host clock stays unchanged.
* Delay retains its scheduler deadline across yields. D0 changes only on
  completion. Like the direct adapters, it requires the host callback.
* Thirteen private heap calls use the guest allocator. PtrToXHand, PtrAndHand
  and HandAndHand snapshot the source before resizing, including self-append.
  Existing size limits and pinned-handle checks apply. HLock, HUnlock and
  MoveHHi still only validate a live handle. GetHandleSize returns its size
  in D0 on success and MemErr on failure.

## Signature review

[Review signatures](http://devel.home.arpa:8311/#view=Review+signatures)
lists 100 unrouted calls (96 Pascal and 4 register) whose proposed arguments the generator can
express. [Missing metadata](http://devel.home.arpa:8311/#view=Missing+metadata)
lists 329 more with the first unresolved layout, mapping or policy. Search
for `unknown layout RGBColor*` to see 13 sharing one gap. Open a row for
the YAML file, prototype, ROMlib source location and pointer evidence.
These counts cover Pascal and ordinary register signatures in the candidate inventory.
A hint gives no coverage credit. [ScalePt](http://devel.home.arpa:8311/#api=A8F8)
illustrates why. Its point is inout, but zero source extents can cause division
by zero. [How to contribute](AUX-Handover.md#how-to-extend-the-generator).

The optional miner uses PyYAML and native clang++ (tested with 19). From
a configured native build with generated headers, run

```sh
cmake -S . -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
python3 -B tools/aux311/mine.py --out build/aux-signatures.json
python3 -B tools/aux311/test_bridge.py
```

It finds ROMlib definitions in the native compilation database, emits LLVM
IR at -O1 and checks noncapturing pointer arguments for readonly, writeonly
or loads and stores through the argument and field addresses. Missing
evidence or a parameter count mismatch leaves a question mark. A store
can be conditional or partial. Only reviewed YAML drives code generation.
Neither Clang nor the mined JSON is needed at runtime.

The first migration reproduced all 91 existing case bodies byte for byte.
The miner matched 7 of 9 reviewed mutable pointers in those adapters,
3 of 3 in the handwritten rectangle operations and 9 of 10 in 27 new
routes. It abstained on SetPenState, GetMouse and MapRect. This small
sample includes the development examples. The synthetic COFF test in
[aux_dialog.s](../../executor/tests/aux_dialog.s) exercises all 30 added
cases. The three rectangle operations now use the host Toolbox callback.
The standalone UNIX test harness omits that callback. After the cleanup
the miner matched 20 of 25 reviewed pointer arguments. It also abstained
on GetKeys and GetFontInfo. Adding register calls brought the totals to
21 matches and seven abstentions. The menu batch added GetFNum as an
eighth abstention. Register outputs come from the ABI fields
and are excluded from the pointer-direction comparison.

## Commando startup sweep

[Live report](http://devel.home.arpa:8311/) · [NewControl](http://devel.home.arpa:8311/#api=A954)
· [NewDialog](http://devel.home.arpa:8311/#api=A97D)
· [Unrouted UNIX calls](http://devel.home.arpa:8311/#view=All+unrouted&family=UNIX)

Two final Qt sweeps of A/UX 3.1.1 on System 7.6.1 agreed. **562 of
562 definitions drew their own Options title** with cmdo in front, up
from 436. The sweep stops before Run. The 26-command Terminal package
is unchanged. A drawn dialog proves neither full control tracking nor
execution of the underlying utility.

| Previous first stop | Definitions | What changed |
|---|---:|---|
| NewControl A954, $0010 | 82 | ROMlib's standard scroll bar, as seen in awk |
| NewControl A954, $1021 | 43 | Guest CDEF 258 variant 1 draws the frame in sort |
| NewDialog A97D | 1 | f77 reuses the same string resource across panels |

Admitting the controls brought startup to 557. cc, f77, pax, refer and
xterm ran out of space in the 200,000-byte guest zone. The Q800 returned
the same master on all 12 reads of STR# 129 in f77. Keeping one live
handle per open map entry saved eleven copies of 2,108 bytes. Named
and numbered lookups share the handle until release.

The Q800 opened nine xterm dialogs. All 90 NewControl records sampled
there had a logical size of 41 plus the title length, after subtracting
the 12-byte block header and padding. Reserving 296 bytes for every
guest control had cost another 21,975 bytes across those calls. The
bridge now sizes each guest copy to the initial title, grows it through
the same master, and keeps the full record in ROMlib. The dialog limit
is nine. The guest zone size is unchanged.

Qt and both WASM builds opened awk, sort, f77 and xterm. The sort More
options and xterm Scroll Options buttons opened secondary dialogs on all
three. New editors now have a zero-length text handle, including when
copied with HandToHand. This removes the stray awk argument and lets
cmdo save empty fields when switching panels. The startup catalogue
is separate from the four Q800 reference workloads below.

### Secondary dialog edits

On the isolated Q800, open sort → More options and type x into the
initial Field separator field. The preview changes to `sort -tx`.
Cancel restores `sort`. Continue keeps `sort -tx`. Qt and both WASM builds
also retained x after reopening, typing y and cancelling. The browser
replay repeated the edit with z and cancelled back to x. In xterm →
Scroll Options, Turn on previews `xterm -sb`. Cancel removes the switch
and Continue keeps it. Both browser tests cancelled the outer dialog
and returned to Finder without running either utility.

Commando saves a TextEdit record and its text with HandToHand. Continue
disposes the copies. Cancel disposes the original pair and uses the
copies on the next TEUpdate. The bridge checks the handle identities,
record size, owner, text length and selection before restoring ROMlib
text and reassigning dialog ownership. It tracks the latest copy per live
handle. Arbitrary TextEdit clones and multiple simultaneous snapshots
of one editor remain untested. The synthetic COFF test exercises a
mismatched pair, valid restore and subsequent editing.

For a small startup reproduction, run from the repository root. Keep the
output directory private. Use a fresh output path for each sweep.

```sh
raw=~/src/mac-phoenix-wt/aux311/build/auxdisk/original.raw
img=~/storage/web-library/boot-7.6.1.img
python3 -B tools/aux311/sweep.py build/executor-desktop "$img" "$raw" \
    build/commando-sample.json --only ls awk sort f77 xterm cc pax refer
```

Omit `--only` for the whole catalogue. The sweep reruns A954 stops
individually to associate a control procedure with the right command.
The report accepts only command names and outcome codes. Use
`--catalogue build/scroll/verified1.json` on the report generator below to
include the measured set. **Link to this API** opens a shareable row.
Filtering also updates the URL. CSV export applies to the visible APIs.

## Combined ls, grep and redirection runs

| Family | Routed / inventory | Routed / Q800 union |
|---|---:|---:|
| Toolbox trap words | 230 / 860 | 138 / 138 |
| AUXDispatch | 5 / 61 | 4 / 4 |
| OSDispatch | 2 / 80 | 2 / 2 |
| HFSDispatch sync | 2 / 47 | 2 / 2 |
| HFSDispatch async | 0 / 42 | — |
| UNIX syscall slots | 66 / 148 | 20 / 20 |
| uinter0 | 6 / 67 | 5 / 5 |
| Other ioctl requests | 10 / 10 | 1 / 1 |
| **Total** | **321 / 1,315 (24.4%)** | **172 / 172 (100%)** |

On the individual Q800 workloads, Qt reached 142/144 entries with
routes for ls -a and 149/151 for grep et. Redirection added 15 entries.
On December 26 across all four runs Qt reached 171 of the 172 reference dispatch points.
SelectWindow (A91F) has an adapter. Qt already has the dialog in front
after ShowWindow and did not call it. Combining the runs counts
each API once and sums the hits. The first PC is the first occurrence
in trace order. Check Sources in a row for the individual runs. Each
Qt log also includes CommandShell, so its startup is counted four times.

The first ls run covered 129 entries. The checkbox and nested drawing
trace brought it to 144. The grep run added 12 entries, including
TEKey, clipping and text drawing. Selecting /tmp/lines added the
auto-pop ADEA form of Pack3. It counts as one trap word for both
DITL 4000 and 4003. New File uses A9EA, selector 3 and DITL 4006. The December 26 replay includes
getdomainname (#100) and _gettimeofday (#136). Qt also recorded
fork, wait, utssys and sigblock outside the Q800 census.
The observer filters by address space and code address, so syscall
counts across exec and child processes are not directly comparable.
The four coverage runs use aux-stop after the CommandShell prompt and echo.
The separate [mounted replays](AUX311.md#mount-the-q800-disk) reach
sigcleanup, CloseWindow, TMDispose, MenuKey and HiliteMenu on exit
and reopening. They are outside these startup counts.

These are counts of unique dispatch points. WaitNextEvent handles
mouse and keyboard events. It does not handle mouse regions. The empty startup
menu is restored and drawn during foreground teardown. This says
nothing about arbitrary menu bars. A routed callback or trap still
needs behavior checks for other workloads.

## Counting rules

* Take the union of A/UX 3.1.1 and System 7.1 trap words, the wrapper
  disassembly, the bridge and the traces. Deduplicate aliases by number.
  Exclude A89F (unimplemented). Expand AUXDispatch, OSDispatch and HFS
  sync/async selectors. Exclude the optional MODSQUAD row. Replace ioctl
  with specific UI and observed non-UI request IDs. Other dispatchers
  count once, even when they have additional selectors.
* Read the installed /unix sysent table, excluding nosys and errsys.
  Network slots that point at netdown use the name from syscall.h. Include
  the UI operations in sys/uinter.h. This does not enumerate every device.
* The candidate inventory includes classic calls that may never be needed
  under A/UX. Other workloads, extensions and indirect calls can add rows.
  The archive is architectural evidence. It is not the installed System build.
* The source scan looks for literal cases and comparisons in aux68k,
  including generated Pascal and register switch arms. TENew returns a detached
  snapshot on the startup port and a live editor in a dialog.
  A stopped trap overrides a source match.
  Source-only cases may implement a subset or just delegate. Reached
  means dispatch was seen with a route in the Qt replay. Expected errors
  and limited behavior can count. The report never tests full semantics.
  Recheck the scanner after changes to dispatch structure. The Classic
  column is a name match against the built export table, including aliases
  resolved from generated trap registrations. It gives no COFF credit.
* Counts are limited to the observed URP. Include outer A-lines and
  nested calls from the pinned application's heap at 00e10000–00e3ffff
  under UpdateDialog and TrackControl. This range is specific to the
  reference layout. Check it again on another system. Exclude nested
  calls from ROM and system code and the private AFFF callback return. Ignore lower-address internal UNIX calls except the
  final exit. Repeated event counts depend on timing. The report uses
  the first libc compatibility call to split the single Qt pair and
  the AppleDouble path to recognize which job ran first. Use the
  same workload for each corresponding --qemu and --qt pair.
  The Command-period replay has no shell exec.

## Regenerate

Use the private raw disk and the [hybrid replay setup](AUX-Hybrid.md#replay).
In the directory used for `--system71`, place the following four files
from the [pinned System 7.1 tree](https://github.com/Arquivotheca/System_7.1/tree/b66c823ec294e45d01e5502925b89ef59564d451),
keeping the leaf names and case. Use ProcessMgr/Aux.h, ProcessMgr/Data.c,
Interfaces/CIncludes/Traps.h and Interfaces/CIncludes/Files.h. The scanner
uses m68k-linux-gnu-objdump on the text sections of libmac.a.

For the [QEMU GDB run](AUX-Hybrid.md#replay), prefix the gdb-multiarch
command with `AUX_CENSUS=1 AUX_NESTED=1` and redirect output to
`$d/trace/option.log`. Click List all files and verify the ls -a
preview before pressing Return. For the second trace run
`/mac/bin/cmdo grep </tmp/lines` with alpha and beta on separate lines,
type et and press Return. Save this trace as `$d/trace/grep.log`.
For the third run, use the same file and start `/mac/bin/cmdo grep`.
Type et, open Files to search, select /tmp/lines, click Add and Done
and press Return. Capture the run with AUX_CENSUS=1 in
`$d/trace/picker.log`. The reference command labels come from the pinned argv traces.
Check the listing or match and exit before
generating the report. The usual diagnostic mode cuts off after 500
A-lines. The census requires ExitToShell, /bin/sh and exit zero.

For the fourth run enable AUX_CENSUS and AUX_NESTED. In cmdo ls,
open Output & Error, drag each menu to New File, enter h4ot then h4err
in the root, Continue and run. The expected shell argument is
`ls >/h4ot 2>/h4err`. Save the trace to `build/h4/first-full.log`.
The observer temporarily drops nested breakpoints inside PopUpMenuSelect
so the ROM can track the mouse at normal speed.

Run the [signature review](#signature-review) commands first or omit `--metadata` to skip the optional hints. From the worktree with local builds and fixtures already prepared, run

```sh
set -e
d=~/src/mac-phoenix-wt/aux311/build/auxdisk
python3 tools/aux311/bridge.py --check
cmake --build build -j8 --target executor-desktop executor_tests
ctest --test-dir build -R '^executor.Exports.WriteTable$'
AUX_ALL=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/ls-all-qt.log
AUX_COMMAND=grep executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/grep-qt.log
AUX_COMMAND=grep AUX_FILES=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/picker-qt.log
AUX_REDIRECT=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/redirect-qt.log
python3 -B executor/tests/desktop_commandshell.py build/executor-desktop \
  ~/storage/web-library/boot-7.6.1.img "$d/original.raw" >build/commandshell-qt.log
python3 -B tools/macdecode/libraries.py --aux --metadata build/aux-signatures.json \
  --qt-session build/commandshell-qt.log --out build/h4/aux-coverage.html \
  --raw "$d/original.raw" --system71 "$d/gh" \
  --qemu "$d/trace/option.log" --qt build/ls-all-qt.log \
  --qemu "$d/trace/grep.log" --qt build/grep-qt.log \
  --qemu "$d/trace/picker.log" --qt build/picker-qt.log \
  --qemu build/h4/first-full.log --qt build/redirect-qt.log
python3 -B tools/macdecode/test_aux_coverage.py
```

MacDecode reads `$MACEMU_STORAGE/macdecode/aux-coverage.html` (default
storage root ~/storage) at /libraries?scope=aux. Use --out for another
standalone destination. The private devel server serves screenshots and a copy
at ~/storage/work/aux311-coverage/site/index.html on port 8311. Refresh
that file after regenerating. Keep the reference disk, Apple sources,
Ghidra output and raw logs outside the served directory and out of Git.

## UNIX command sweep

Run on a trusted, disposable Q800 raw image. The [probe](../../tools/aux311/commands.py)
executes programs including administrative tools inside the UNIX runtime.
Each path gets a new process, read-only base, private unsaved overlay,
closed stdin, no arguments and at most 160 turns of 512 slices. A host
timeout is separate from guest status −1 (still running or waiting).
Keep the JSON lines private. The harness discards guest output.

```sh
cmake --build build --target executor_aux_tests
python3 -B tools/aux311/commands.py build/executor/tests/executor_aux_tests "$raw" >"$private/commands.jsonl"
```

On December 26, 753 paths in /FILES were described as binary or shell
executables. Another 122 came from execute bits on files and links in
nine command directories, including 68 under /usr/bin/X11. The count
includes aliases and non-UNIX files. Apple sh runs scripts and may
reject an incompatible format before an exec succeeds.

* Of 875 paths, 305 exited zero, 551 returned another status and 19
  reached the turn limit or blocked. None hit the host timeout.
* 136 paths reached the default unsupported syscall case. The largest
  groups were socket (38), setreuid (26) and alarm (19). This misses
  unsupported options within partial handlers. XmacII failed to create
  listening sockets and ended with guest status 139 during cleanup.
* On /FILES alone that count fell from 180 to 117. The initial run
  reached getdomainname on 97 paths. With a fixed name of executor,
  newaliases stopped resolving its own host and exited 71. Reading the
  mounted guest's /etc/HOSTNAME restored its five aliases on raw UFS,
  including after Chromium reload in both builds. The in.rwhod daemon
  now reaches the turn limit. Socket calls still fail.
* Check command output separately. Before [statfs](#filesystem-space), /bin/df on the root reported
  Function not implemented (statfs, 117) and exited zero. /bin/ps reported
  no mem. X clients had no display. This sweep does not exercise dialogs,
  supply useful input to every tool or establish networking support.

### Identity and clock reference

In CommandShell on an isolated Q800 snapshot, hostname and uname -n
printed aux, domainname printed none, hostid printed 0 and groups printed
root. Executor reads the first host and domain fields at mount. Without
the guest file it uses executor and none. The fixed root group and host
ID do not implement identity changes.

A guest cc probe on Apple 3.1.1 filled buffers with sentinels. Short
hostname and domain reads copied the prefix without a trailing NUL.
getgroups with zero slots returned EINVAL, and one or two slots gave one
32-bit zero. Syscall 136 wrote a timeval and left the second argument
alone. A null timeval gave EFAULT. Slot 168 accepted two null pointers
and wrote both records when supplied. The Q800 reported 480 minutes west
and DST 0. Executor uses UTC (0, 0). Aux68k.Ext2DeveloperImage checks
these contracts with guest cc and the original utilities.

### Filesystem space

Run `df -B /tmp` and `df -t /` in a mounted shell. The first prints KiB,
the second 512-byte units and inode counts. The Q800 root session sees
the reserve in df. The 64-byte statfs record also reports the smaller
non-root allowance. On Apple 3.1.1 a null output gave EFAULT for /,
ENOENT for a missing path and EBADF for descriptor −1. fstatfs on
CommandShell stdin and a pipe returned the root filesystem.

| December 26 measurement | Total KiB | Free KiB | Free inodes |
|---|---:|---:|---:|
| Q800 after boot, before compiling probes | 1,369,698 | 855,371 | 669,575 |
| Executor, unchanged raw UFS | 1,369,698 | 855,365 | 669,577 |
| Executor, private ext2 developer image | 1,048,576 | 851,648 | 56,552 |

The raw superblock's aggregate counters are stale. All 357 summary
records agreed with the individual cylinder groups. Free space is the
sum of 106,598 free 8 KiB blocks and 2,581 free 1 KiB fragments. The
file overlay charges one block per private block, including overwrites,
and estimates inode use from overlay entries. Hiding a base file cannot
release its backing space. These figures do not enforce a quota.

Ext2 uses live superblock counters in 4 KiB units. When /etc/mtab is
absent, read-only opens get a single /dev/aux root entry in memory.
An existing guest file takes precedence. No mount table is written.

On both images an 8 KiB copy reduced free space by 8 KiB. A fresh mount
kept the lower count and removing the copy restored the baseline.
The 875-path sweep changed only for df. It still exited zero and now
printed a valid row, leaving 135 paths hitting an unsupported syscall.
The browser replay checks total, used and free on both sides of reload.

All eight Chromium replays passed on both WASM builds, each with raw
UFS and ext2 using server and browser-local storage.
