# A/UX on Executor • handover after Commando mouse input

**Resume with a second command definition in H3.** Work on `wash/aux311` in
`~/src/mac-phoenix-wt/aux311`. Local changes only. The product is
Executor with stock Finder on Qt and WASM, using a separate 68040 for
UNIX and hybrid COFF code. The Apple kernel in QEMU is the reference.

* [Live coverage](http://devel.home.arpa:8313/) shows 141/144 reference
  entries reached, including 112/112 Toolbox words. **Generated Pascal**
  lists 69 adapters. The candidate inventory stands at 191/1,305.
  [Counting rules](AUX-Coverage.md).
* [Mouse and callbacks](AUX-Hybrid.md#h3--mouse-and-callbacks).
  Apple's own guest code draws the frames, title, help and preview.
  The measured ls -a path uses a checkbox. Chromium also runs ls -l
  with synthetic guest identity files and tests mouse Cancel.
* [Return and Cancel](AUX-Hybrid.md#h3--return-and-cancel). Apple cmdo ls
  runs the original sh and ls on Return and exits 1 with no output on
  Command-period. Both return to Finder. Use aux-stop only to abandon
  a running job. It retains the imported files.
* [Roadmap and deferred work](AUX-Roadmap.md), [runtime](AUX311.md)
  and [reference machine](../cpu/AUX311.md). Leave the demos alone.

## How to extend the generator

1. Start with a family from the successful Q800 trace. Inspect the
   Multiversal YAML and the generated registration. Add suitable names
   to DIRECT in [bridge.py](../../tools/aux311/bridge.py). The generator
   checks PASCAL_TRAP, derives reversed stack offsets, signed widths,
   padded slots, copies, object lookups and result writes. Unknown layouts
   fail. Only use OUT types for actual output arguments. Do not assume
   pointer direction from spelling alone.
2. For new object identities, ownership, callbacks or nested pointers use
   CUSTOM and implement doName in [bridge.cpp](../../executor/core/aux68k/bridge.cpp).
   Keep COFF values away from the Mac address translator. Use Machine
   memory and USP. Raw and register conventions need explicit handling.
   EqualString A23C passes lengths in D0 and strings in A0/A1.
3. Run `python3 tools/aux311/bridge.py` with PyYAML. Review and commit
   [pascal.inc](../../executor/core/aux68k/pascal.inc), then run the
   generator with `--check`. Builds use the committed output. The
   standalone UNIX tests omit the optional host callback so the WASM
   test executable does not pull in all of ROMlib.
4. Test observable values as well as call order. Keep the synthetic
   desktop.aux_dialog test and both real binary replays. Regenerate the
   coverage report at each milestone.

## Next batch

Try grep as a second command definition. Trace what happens on text
input and file selection. Keep the original control logic on the UNIX
CPU. The next callback work is CDEF 257, popup tracking, and handling
the secondary options dialogs. The three missing reference
calls are getdomainname, _gettimeofday and TCGETA. They did not prevent
the default ls command from running.
Keep CommandShell as a second consumer at A08B. The intermittent
Finder fault at 00004d76 remains open.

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

## Restart and verification

Local inputs already exist under `build/auxdisk`. The best complete run
is `trace/option.log`, not the older 500-call diagnostic logs. Use
`build/click.log` for the current pair and `gh/` for the four archived
source inputs. The ROM, disk, traces and extracted binaries stay private.
The isolated GDB VM was stopped. Leave the user-facing QEMU and Terminal
demos alone. For a new trace see [replay](AUX-Hybrid.md#replay) and
[report regeneration](AUX-Coverage.md#regenerate).

```sh
cd ~/src/mac-phoenix-wt/aux311
git status -sb
ninja -C build -j8 executor-desktop executor_aux_tests executor_tests
ctest --test-dir build -j3 -R '^executor\.(Aux68k\..*|QuickDraw\..*|Dialogs\..*|desktop\.(aux_dialog|aux311|finder|apple761))$' --output-on-failure
AUX_ALL=1 executor/tests/desktop_hybrid.sh build/executor-desktop build/auxdisk/trace/h1 ~/storage/web-library/boot-7.6.1.img
ninja -C build-wasm -j8 executor-web-page executor_aux_tests executor_tests
python3 -B tools/macdecode/test_aux_coverage.py
```

Native and browser tests now check command execution and
CommandShell A08B. Change both when progress moves either boundary. Run
`executor/tests/web/tab_aux.mjs` with the WASM page directory, the System
image and the hybrid fixture root as its three arguments. The configured
CTest Playwright directory was stale. The direct Chromium run used
`NODE_PATH=~/.npm/_npx/e41f203b7505f1fb/node_modules` and
`CHROMIUM=~/.cache/ms-playwright/chromium_headless_shell-1243/chrome-headless-shell-linux64/chrome-headless-shell`. Verify installed paths before reuse.

Verified 94 native and 90 WASM passes. PartitionFromSizeZero skips
both gtest hosts by design. Qt passed the built-in System, Apple
7.6.1, a five-pair stress run, cancellation and changed options. The
first built-in test quit between the child and parent exits under load.
The fixture now allows three seconds before quitting and all replays
passed. The browser tests, generator check, four coverage tests and
live report checks passed.
