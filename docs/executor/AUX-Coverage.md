# A/UX API coverage

Open **Libraries → A/UX API coverage** in MacDecode or open the generated
`aux-coverage.html` directly. It runs offline. The default view shows
the gaps in the successful Q800 workload in order of first use. Select a
row for its sources, aliases, Qt hits, Q800 PC, matching CFM-68K exports
and limitations. Filter by family, search a wrapper name, or export the
filtered list as CSV. **From ShowWindow** filters the gaps from the first display onward. **Generated Pascal**
lists the 51 adapters, including 34 whose trap words Qt reached on cmdo.

## At the visible Commando dialog

| Family | Routed / inventory | Routed / Q800 cmdo ls |
|---|---:|---:|
| Toolbox trap words | 115 / 859 | 90 / 97 |
| AUXDispatch | 2 / 61 | 2 / 2 |
| OSDispatch | 2 / 80 | 2 / 2 |
| HFSDispatch sync | 2 / 47 | 2 / 2 |
| HFSDispatch async | 0 / 42 | — |
| UNIX syscall slots | 44 / 148 | 18 / 20 |
| uinter0 | 5 / 67 | 5 / 5 |
| Other observed ioctl requests | 0 / 1 | 0 / 1 |
| **Total** | **170 / 1,305 (13.0%)** | **119 / 129 (92.2%)** |

The Q800 replay on 2026-12-19 recorded 1,216 outer A-line calls and
105 selected syscall requests. Apple displayed the dialog, executed
ls and exited zero. Qt cmdo reached 114 of the 129 distinct reference
entries with a route (88.4%). The replay ends with aux-stop after a
real update. It does not execute ls. Five routed calls were not reached
here, namely HideWindow, DisposeDialog, exit, write and execve.
TEActivate and utssys were seen in Qt only. CommandShell is a second Qt consumer.
It has no Q800 run in this comparison.

At NewDialog there were 48 reference gaps. Of the 10 remaining gaps,
seven have a classic name match. Three earlier gaps are getdomainname (#100),
_gettimeofday (#136) and a terminal ioctl (40125401). DrawMenuBar is
suppressed. Six remain after ShowWindow. WaitNextEvent counts as
routed for activation and update even though keyboard and mouse input
remain open. These
are counts of unique dispatch points. They give equal weight to a
small utility and a dialog with callbacks. They cannot estimate
remaining engineering effort or certify API correctness.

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
  A stopped trap overrides a source match. DrawMenuBar is excluded.
  Source-only cases may implement a subset or just delegate. Reached
  means dispatch was seen with a route in the Qt replay. Expected errors
  and limited behavior can count. The report never tests full semantics.
  Recheck the scanner after changes to dispatch structure. The Classic
  column is a name match against the built export table, including aliases
  resolved from generated trap registrations. It gives no COFF credit.
* Counts from the reference are limited to this URP and the outer A-lines
  observed by GDB. Ignore lower-address internal UNIX calls except the
  final exit. Repeated event counts depend on timing. The report uses
  the first libc compatibility call to split the single Qt pair, so use
  the pinned fixtures in the usual order.

## Regenerate

Use the private raw disk and the [hybrid replay setup](AUX-Hybrid.md#replay).
In the directory used for `--system71`, place the following four files
from the [pinned System 7.1 tree](https://github.com/Arquivotheca/System_7.1/tree/b66c823ec294e45d01e5502925b89ef59564d451),
keeping the leaf names and case. Use ProcessMgr/Aux.h, ProcessMgr/Data.c,
Interfaces/CIncludes/Traps.h and Interfaces/CIncludes/Files.h. The scanner
uses m68k-linux-gnu-objdump on the text sections of libmac.a.

For the [QEMU GDB run](AUX-Hybrid.md#replay), prefix the gdb-multiarch
command with `AUX_CENSUS=1` and redirect output to `$d/trace/census.log`.
Press Return once in the dialog. Check the listing and exit before
generating the report. The usual diagnostic mode cuts off after 500
A-lines. The census requires ExitToShell, /bin/sh and exit zero.

From the worktree with local builds and fixtures already prepared, run

```sh
set -e
d=build/auxdisk
python3 tools/aux311/bridge.py --check
ninja -C build executor-desktop executor_tests
ctest --test-dir build -R '^executor.Exports.WriteTable$'
executor/tests/desktop_hybrid.sh build/executor-desktop "$d/trace/h1" \
  ~/storage/web-library/boot-7.6.1.img >build/census-qt.log
python3 -B tools/macdecode/libraries.py --aux \
  --raw "$d/original.raw" --system71 "$d/gh" \
  --qemu "$d/trace/census.log" --qt build/census-qt.log
python3 -B tools/macdecode/test_aux_coverage.py
```

MacDecode reads `$MACEMU_STORAGE/macdecode/aux-coverage.html` (default
storage root ~/storage) at /libraries?scope=aux. Use --out for another
standalone destination. The private devel server serves only a copy
at ~/storage/work/aux311-coverage/site/index.html on port 8313. Refresh
that file after regenerating. Keep the reference disk, Apple sources,
Ghidra output and raw logs outside the served directory and out of Git.
