# A/UX on Executor • handover after the API census

**Resume with a batch of related bridge calls.** The last code and report
commit is `28125eeed` on `wash/aux311` in
`~/src/mac-phoenix-wt/aux311`. Use this worktree, not the main checkout.
The work is local. No merge or push. This checkpoint adds research and
a proposed next pass. The generator and dialog bridge below are not built.

## What to open first

* [Live report on devel](http://devel.home.arpa:8313/) → **From NewDialog**
  gives the 44 known gaps in order. Export CSV for a working list.
  [Counting and regeneration](AUX-Coverage.md) and the private snapshot
  at `~/storage/macdecode/aux-coverage.html` survive the web server stopping.
* [NewDialog handoff](AUX-Hybrid.md#h2--commando-port-and-dialog-handoff)
  records the argument layout. [Roadmap and deferred work](AUX-Roadmap.md)
  track the wider plan, including original-media provisioning and Finder launch.
* [Runtime and test setup](AUX311.md) and [reference machine](../cpu/AUX311.md).
  Product target is stock Finder alongside original A/UX 3.1.1 binaries on Qt
  and WASM. Keep the separate 68040 CPU and bounded scheduling. The Apple
  kernel runs in QEMU as the behavioral reference. The ROM port is parked.

### Where the program actually gets to

The real `/mac/bin/cmdo ls` loads the text script, lays out its options,
opens the AppleSingle Commando file and executes classic CODE segments on
the UNIX CPU. It switches A5, calls InitGraf again and opens a private port.
The guest builds a **682-byte, 28-item DITL**. The bridge stops at NewDialog
(A97D), returning status 139 as the current test expects. No visible window.
The full Q800 run displays the dialog, accepts Return, runs ls and exits 0.
CommandShell separately stops at A08B. Keep it as a second consumer.

On the pinned workload, 81 of 129 distinct dispatch points have routes,
78 were reached with a route by Qt cmdo, and 48 remain. Four are tolerated
before the current stop (getdomainname, TCGETA, _gettimeofday and the
suppressed DrawMenuBar). The other 44 first appear at or after NewDialog.
The wider 113/1,305 count mixes trap words, dispatch selectors, device
requests and UNIX calls. These are candidate routes with very different
costs. None of these ratios measures full compatibility.

## Why batch now

The early one-failure-at-a-time approach established otherwise surprising
behavior. PBOpenWD on /mac/bin really fails, the text definition really has
no resource fork, and the nested program chooses a different thePort slot.
Now we have a successful trace through teardown. Use it to choose the
whole set up front. Write the related operations together, then compare
observable state at a few boundaries. Return to single-call debugging only
when a boundary disagrees.

A concrete example is GetDialogItem. The Q800 recorded 67 calls, alongside
24 NewControl and 30 SetDialogItem calls. They must agree on the identity
of a dialog, its items and their controls. A one-way snapshot can get the
first call past dispatch and still make the next one wrong. Design the
round trip and destruction together.

## Apple did generate glue

* The [System 7.1 ToolTraps.a header](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/Libs/InterfaceSrcs/ToolTraps.a#L4-L9)
  credits **MakeTTraps** with generating most of the Pascal Toolbox trap
  interfaces. It describes using auto-pop traps to remove the wrapper's
  extra return address. The [change history](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/Libs/InterfaceSrcs/ToolTraps.a#L16-L30)
  records specific glue fixes. [DIALOGS.a](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/Libs/InterfaceSrcs/DIALOGS.a#L68-L84)
  shows the C newdialog adapter. [Traps.h](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/Interfaces/CIncludes/Traps.h#L37-L42)
  records database-generated interfaces from DSG.
* This establishes classic Mac glue generation. I did not locate MakeTTraps
  itself in that tree or establish how Apple built the A/UX archives.
  In the local A/UX /usr/lib/libmac.a, 780 of 1,114 external text symbols
  start with the same eight bytes, 48e7 2004 2a78 0904, saving D2/A5 and
  loading CurrentA5. That fits a common template but also fits assembler
  macros. [Apple's A/UX Toolbox manual, Appendix C](https://mirrors.apple2.org.za/www.bitsavers.org/pdf/apple/mac/a_ux/aux_3.0/AUX_3.0_AUX_Toolbox_Macintosh_ROM_Interface_1992.pdf#page=135)
  describes the glue libraries and calling conventions.
* Our library callers already execute Apple's glue. The opportunity here is
  the other side of the trap, decoding guest arguments and calling existing
  Executor implementations. Apple's tool did not solve our two-address-space
  problem. Use the archive as reference and keep Apple code out of Git.

## First engineering pass

1. **Classify the 44 before writing more handlers.** Intersect the report
   with [Multiversal definitions](../../executor/core/multiversal/defs)
   by trap number. I checked the generated registrations. **38 Pascal,
   5 register, 1 raw**. The raw one is A23C EqualString, a flagged member
   of the A03C family in [emustubs.cpp](../../executor/core/romlib/base/emustubs.cpp).
   Its C library signature alone gives the wrong trap ABI. Capture the
   word, aliases, convention, argument order, widths, register locations,
   result slot and anything still unknown. Keep the report as the call
   list, not a second manually maintained signature database.
2. **Try the cheapest reuse first.** Inspect
   [executor.rb](../../executor/core/multiversal/executor.rb),
   [traps.h](../../executor/core/romlib/base/traps.h),
   [PascalInvoker](../../executor/core/romlib/base/functions.impl.h)
   and [mvdb.py](../../tools/macdecode/mvdb.py). Start with a small
   allowlist and the existing type metadata. Try one typed adapter family
   before adding another generator backend. A useful proof is decoding
   multiple control calls plus a Rect out-parameter with the same machinery.
   If generation removes repeated stack math, emit reviewable descriptors
   or typed adapters from Multiversal. Reject unknown layouts explicitly.
3. **Separate mechanical translation from object policy.** Generate or
   factor scalar and by-value decoding, register and stack placement,
   sign extension, Pascal byte padding, result writeback and diagnostics.
   Use explicit adapters for in/out buffers, Pascal strings, nested handles,
   identity, lifetime and callbacks. The generated invoker currently reads
   EM_A7 and translates pointers in the Mac world. The COFF exception uses
   the UNIX USP and Machine::mem. Never pass raw UNIX addresses to ROMlib.
   Keep conversions scoped to the owning process. Test return values, CCR,
   stack balance and memory writes independently of the dialog.
4. **Implement a complete hidden dialog family before replay.** Start with
   NewDialog, GetDialogItem, NewControl, SetDialogItem, HiliteControl,
   SetControlValue, SetControlReference, HideControl and DisposeDialog.
   Use one dialog/control identity model, with explicit teardown on cancel,
   fault and reset. Validate DITL structure and padding against the actual
   handle allocation. The current trace walker only checks mapped memory.
   NewDialog has 30 argument bytes and a four-byte Pascal result. The first
   call is hidden. Check the first checkbox, control references, disabled
   state and repeated item lookup before attempting display.
5. **Use the remaining groups as a backlog, not independent abstractions.**
   Bring memory and port helpers forward as the dialog needs them. Add
   sibling APIs from descriptions when their ownership and ABI are already
   covered. Record which behavior is inferred. A name, export or stub
   alone cannot establish correct behavior.

| Family | Remaining calls on this path, including the blocker |
|---|---|
| Dialog and controls (9) | NewDialog, GetDItem, NewControl, SetDItem, HiliteControl, SetCtlValue, SetCRefCon, HideControl, DisposDialog |
| TextEdit (3) | TEAutoView, TESetSelect, TEIdle |
| Menus (9) | NewMenu, InsMenuItem, SetItem, GetItmMark, SetItmMark, SetItmStyle, GetItem, DisableItem, SetMenuBar |
| Ports, windows and events (15) | SetPort, ShowWindow, FrontWindow, SystemTask, WaitNextEvent, GetMouse, PtInRect, IsDialogEvent, GetPort, InvalRect, BeginUpDate, UpdtDialog, EndUpDate, Delay, HideWindow |
| Memory, resources and exit (8) | EqualString, HUnlock, GetHandleSize, SetHandleSize, CloseResFile, DisposHandle, DisposPixPat, ExitToShell |

### Where the real risks are

* [Machine](../../executor/core/aux68k/machine.cpp) handles the outer trap.
  [Graphics](../../executor/core/aux68k/graphics.cpp) follows A5 → slot →
  port. [Resources](../../executor/core/aux68k/resources.cpp) owns private
  master pointers, heaps and segments. [Host](../../executor/host/auxiliary.cpp)
  currently copies value snapshots. The temporary GrafPort and TextEdit
  records are disposed after copying. A persistent dialog needs live Mac
  objects and a way to resolve subsequent guest references to them.
* [Process Manager](../../executor/core/romlib/process.cpp) gives a single
  hybrid a background coroutine and partition. The foreground request
  currently only checks an ID. Before ShowWindow, make foreground ownership,
  input, suspend/resume and return to Finder work together. Keep process
  switches at safe event boundaries. Preserve the UNIX CPU and stack.
* The successful trace covers one default Return path. Capture Cancel and
  a changed option as separate cases. Use QEMU to compare DITL and control
  state, window visibility, preview, resulting command, stdout and cleanup.
  Check two launches on Qt and WASM. A separate intermittent Finder fault
  at 00004d76 remains [open](AUX-Hybrid.md#qt-launch-stress).
* The coverage script scans literal C++ cases and comparisons. If dispatch
  moves to descriptors, update [the scanner](../../tools/macdecode/aux_coverage.py)
  in the same change. Keep generated-but-unwired names out of the numerator.
  Do not replace an unsupported call with silent success to move the graph.

## Restart and verification

Local inputs already exist under `build/auxdisk`. The best complete run
is `trace/census.log`, not the older 500-call diagnostic logs. Use
`build/census-qt.log` for the current pair and `gh/` for the four archived
source inputs. The ROM, disk, traces and extracted binaries stay private.
The isolated GDB VM was stopped. Leave the user-facing QEMU and Terminal
demos alone. For a new trace see [replay](AUX-Hybrid.md#replay) and
[report regeneration](AUX-Coverage.md#regenerate).

```sh
cd ~/src/mac-phoenix-wt/aux311
git status -sb
ninja -C build -j8 executor-desktop executor_aux_tests executor_tests
ctest --test-dir build -j3 -R '^executor\.(Aux68k\..*|QuickDraw\..*|Dialogs\..*|desktop\.(aux311|finder|apple761))$' --output-on-failure
executor/tests/desktop_hybrid.sh build/executor-desktop build/auxdisk/trace/h1 ~/storage/web-library/boot-7.6.1.img
ninja -C build-wasm -j8 executor-web-page executor_aux_tests executor_tests
python3 -B tools/macdecode/test_aux_coverage.py
```

Update the native and browser replay expectations together when NewDialog
returns. Both currently expect the unsupported stop. Run
`executor/tests/web/tab_aux.mjs` with the WASM page directory, the System
image and the hybrid fixture root as its three arguments. The configured
CTest Playwright directory was stale. The direct Chromium run used
`NODE_PATH=~/.npm/_npx/e41f203b7505f1fb/node_modules` and
`CHROMIUM=~/.cache/ms-playwright/chromium_headless_shell-1243/chrome-headless-shell-linux64/chrome-headless-shell`. Verify installed paths before reuse.
