# A/UX API coverage

Open **Libraries → A/UX API coverage** in MacDecode or open the generated
`aux-coverage.html` directly. It runs offline. The default view shows
the gaps in the successful Q800 workload in order of first use. Select a
row for its sources, aliases, Qt hits, Q800 PC, matching CFM-68K exports
and limitations. Filter by family, search a wrapper name, or export the
filtered list as CSV. **Generated Pascal** lists the 83 adapters,
including 65 whose trap words Qt reached on cmdo. **New in grep**
shows the 13 entries added by grep with stdin and selected files.

## Combined ls -a and grep et runs

| Family | Routed / inventory | Routed / Q800 union |
|---|---:|---:|
| Toolbox trap words | 151 / 860 | 125 / 125 |
| AUXDispatch | 2 / 61 | 2 / 2 |
| OSDispatch | 2 / 80 | 2 / 2 |
| HFSDispatch sync | 2 / 47 | 2 / 2 |
| HFSDispatch async | 0 / 42 | — |
| UNIX syscall slots | 44 / 148 | 18 / 20 |
| uinter0 | 5 / 67 | 5 / 5 |
| Other observed ioctl requests | 0 / 1 | 0 / 1 |
| **Total** | **206 / 1,306 (15.8%)** | **154 / 157 (98.1%)** |

On the individual Q800 workloads, Qt reached 141/144 entries with
routes for ls -a and 148/151 for grep et. Combining the runs counts
each API once and sums the hits. The first PC is the first occurrence
in trace order. Check Sources in a row for the individual runs. Each
Qt log also includes CommandShell, so its startup is counted three times.

The first ls run covered 129 entries. The checkbox and nested drawing
trace brought it to 144. The grep run added 12 entries, including
TEKey, clipping and text drawing. Selecting /tmp/lines added the
auto-pop ADEA form of Pack3. It counts as one trap word even though
only Commando selector 4 and DITL 4000 are supported. All runs lack routes for
getdomainname (#100), _gettimeofday (#136) and TCGETA (40125401).
All completed despite these gaps. Qt also recorded
fork, wait, utssys and sigblock outside the Q800 census.
The observer filters by address space and code address, so syscall
counts across exec and child processes are not directly comparable.
CommandShell is a separate Qt consumer, still blocked at A08B.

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
  including compiled switch arms in pascal.inc. The generated path
  precedes the graphics fallback for TENew. The initial private port
  still uses the snapshot path.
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

From the worktree with local builds and fixtures already prepared, run

```sh
set -e
d=build/auxdisk
python3 tools/aux311/bridge.py --check
ninja -C build executor-desktop executor_tests
ctest --test-dir build -R '^executor.Exports.WriteTable$'
AUX_ALL=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/ls-all-qt.log
AUX_COMMAND=grep executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/grep-qt.log
AUX_COMMAND=grep AUX_FILES=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h3" \
  ~/storage/web-library/boot-7.6.1.img >build/picker-qt.log
python3 -B tools/macdecode/libraries.py --aux \
  --raw "$d/original.raw" --system71 "$d/gh" \
  --qemu "$d/trace/option.log" --qt build/ls-all-qt.log \
  --qemu "$d/trace/grep.log" --qt build/grep-qt.log \
  --qemu "$d/trace/picker.log" --qt build/picker-qt.log
python3 -B tools/macdecode/test_aux_coverage.py
```

MacDecode reads `$MACEMU_STORAGE/macdecode/aux-coverage.html` (default
storage root ~/storage) at /libraries?scope=aux. Use --out for another
standalone destination. The private devel server serves screenshots and a copy
at ~/storage/work/aux311-coverage/site/index.html on port 8313. Refresh
that file after regenerating. Keep the reference disk, Apple sources,
Ghidra output and raw logs outside the served directory and out of Git.
