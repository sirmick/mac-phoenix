# A/UX on Executor • handover after the interactive CommandShell prompt

[Mount the Q800 disk](AUX311.md#mount-the-q800-disk) with `aux-mount`
for CommandShell and the automation session. Native saves a separate
overlay. Both WASM builds use browser-local IndexedDB. The packaged
Terminal still runs in its own temporary tree.

**[Start here next session](#next-session).** Read [scheduling and ownership](AUX-Scheduling.md)
for the Q800 evidence, private reference paths and threaded build. The
previous `wash/aux311` milestone merged in 0753c5139. The scheduler work
is in `~/src/mac-phoenix`. The product is
Executor with stock Finder on Qt and WASM, using a separate 68040 for
UNIX and hybrid COFF code. The Apple kernel in QEMU is the reference.

* [Interactive Terminal](AUX311.md#commando-in-terminal) runs `cmdo ls`
  and `cmdo grep` in the shell session. [Live coverage](http://devel.home.arpa:8311/)
  includes all 562 startup probes. All 562 titles drew twice in Qt.
  See [catalogue coverage](AUX-Coverage.md#commando-startup-sweep) for
  the Q800 measurements and the narrower WASM checks.
  [Secondary dialog edits](AUX-Coverage.md#secondary-dialog-edits) cover
  Continue, Cancel and reopening. The [program breakdown](http://devel.home.arpa:8311/#apps)
  separates callers across exec. All four Qt replays reached a guest shell prompt and completed the subsequent Commando job.
* [Output and Error](AUX-Hybrid.md#h4--output-and-error) now use
  CDEF 257 and the original shell. The local coverage report at
  `build/h4/aux-coverage.html` shows 170/172 routed, 169 reached in Qt,
  153 Pascal and 20 register adapters, with 294/1,315 candidate routes.
  [Manual work remaining](AUX-Coverage.md#where-manual-work-remains).
* [Files to search](AUX-Hybrid.md#h3--files-to-search) uses the private
  UNIX tree. Qt runs grep on a selected file. Chromium also covers
  cancellation, removal, multiple files, quoting and Finder return.
* [grep with stdin](AUX-Hybrid.md#h3--grep) and [milestone retro](AUX-Retro.md).
  The original grep dialog accepts edits, executes and handles no matches.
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

1. Pick a [signature to review](http://devel.home.arpa:8311/#view=Review+signatures)
   or [missing metadata](http://devel.home.arpa:8311/#view=Missing+metadata).
   See [how to mine the signatures](AUX-Coverage.md#signature-review).
   Read the ROMlib implementation. Check lifetime, size, aliasing, conditional
   writes and any assumptions about Mac state. For a simple Pascal call add
   `aux: direct` under the function in [Multiversal](../../executor/core/multiversal/defs).
   Use `direction: in`, `out` or `inout` on each supported mutable pointer.
   A partial write needs the original bytes. Const inputs already copy in.
   Strings need special care as an output reserves a whole Str255.
   Set `aux-sync` on each object argument. Menu mutations use `aux-sync: menu`
   to update resource-backed records while preserving the Commando popup path.
   An equal pair in `aux-range` accepts a single value, as for FONT and DRVR. See EnableItem for an inclusive
   `aux-range` and GetKeys for a 16-byte output and `aux-front` gating.
   For a text slice, `aux-buffer: [fb, bc]` names the offset and length
   arguments. Use `[ln]` for length alone. The bridge copies up to 32767
   bytes and passes offset zero. TESetText uses `replace-text` to verify
   the resulting length before mirroring it. Use `aux-port: metrics` for
   a temporary port or `drawing` for a dialog. Window arguments require
   a registered dialog. HideWindow uses `idle-window` to reject an active
   update. FrontWindow uses `aux-result: window` to translate the result.
2. For new identities, ownership, callbacks or nested pointers use
   `aux: custom` and implement doName in [bridge.cpp](../../executor/core/aux68k/bridge.cpp).
   Set `aux-retry: true` if the handler can yield before returning.
   Keep COFF values away from the Mac address translator. Use Machine
   memory for guest addresses. [Register calls](AUX-Coverage.md#register-calls)
   take their arguments from Multiversal register fields. Use `aux: guest`
   for register calls on the private heap in resources.cpp. The guest
   handler reports an error or success, or an empty optional for an
   unsupported call. GetHandleSize returns the size or a negative error.
   EqualString A23C still handles packed lengths and trap bits by hand.
3. Run `python3 tools/aux311/bridge.py` with PyYAML. Review and commit
   [pascal.inc](../../executor/core/aux68k/pascal.inc),
   [register.inc](../../executor/core/aux68k/register.inc) and
   [guest_register.inc](../../executor/core/aux68k/guest_register.inc), then run the
   generator with `--check`. Builds use the committed output. The
   standalone UNIX tests omit the optional host callback so the WASM
   test executable does not pull in all of ROMlib.
4. Test observable values as well as call order. Keep the synthetic
   desktop.aux_dialog test and real binary replays. Regenerate the
   coverage report at each milestone.

## Next session

**Trace CommandShell child exit and foreground interrupts.**

Start with the original [CommandShell](AUX-Coverage.md#commandshell-startup)
on a disposable [Q800 mount](AUX311.md#mount-the-q800-disk). The shell
uses PTY C1. The packaged Terminal replaces its shell on Control-C, which
would hide the behaviour we need to test.

1. **Reproduce child exit first.** Type `exit` in a fresh window. The
   child exits and CommandShell keeps polling in Executor. Compare with
   Q800 before deciding what should happen to the window. Record the
   child's wait status, the parent's signal disposition and mask, and
   which event wakes the parent. SIGCLD is a hypothesis. Check the PTY
   hangup and select path too.
2. **Trace a foreground interrupt in a fresh shell.** Run the lines
   below through `cat | cat`, type a line, then press Control-C. Record
   which processes receive the interrupt on Q800, which terminal settings
   apply, and how blocked reads and wait return. Capture the signal
   frame and return stub if a handler runs. Repeat on Executor.
3. **Check the shell survived.** Run the final two lines after the
   interrupt. Compare the PID, variable and working directory with the
   first output. Check that both children are reaped and a second
   pipeline works. A new prompt alone does not prove this. Use
   `aux-stop` only for cleanup.

```sh
cd /tmp
marker=kept
echo "$$ $marker"
pwd
cat | cat
# Press Control-C after entering a line, then run the following.
echo "$$ $marker"
pwd
```

**Where to look.** The private startup and keyboard traces are
`build/pty/q.log` and `build/pty/keys.log`. The isolated Q800 VM was stopped.
See [scheduling and ownership](AUX-Scheduling.md) for reference material.
Enable `EXECUTOR_AUX_TRACE=1` for the native replay. Keep private logs
and disk data out of the web root and Git.

* [runtime.cpp](../../executor/core/aux68k/runtime.cpp) owns the PTY,
  process table, parked syscalls and scheduler. Start with `Pty::send`,
  `Process::terminate`, wait (#7), signal (#48), select (#82), the
  disposition and mask calls (#129–131), and `Runtime::run`.
* [Machine::exitToShell](../../executor/core/aux68k/machine.cpp) has a
  measured SIGTERM frame for a handler that never returns. General
  delivery, masked pending signals and restoring context remain open.
  Keep Toolbox switches on the Mac owner. Mounted WASM uses local
  slices. Native can hand UNIX work to the worker.
* Capture the first observed mismatch in a small
  [guest regression](../../executor/tests/aux68k.cpp). Then repeat the
  [frontend checks](AUX311.md#verification) on native and both WASM builds.
  The previous targeted baseline was 96 native, 94 threaded WASM and
  91 single-thread WASM passes. Both browser mount/reload tests passed
  separately. The old 1 MiB regular-file limit is gone.

See [kernel gaps and acceptance tests](AUX-Roadmap.md#kernel-work-remaining)
and [all 103 missing syscall slots](AUX-Roadmap.md#missing-syscall-slots).
Choose the next implementation from the trace. The two missing calls
in the Commando sample, getdomainname and _gettimeofday, are separate
from the unverified CommandShell exit path.

## Other open work


Check scroll tracking with a nonempty field in awk. Opening panels alone
does not exercise dragging a scrollbar. Private Q800 startup traces for
awk, sort, f77 and xterm are in `build/scroll/q-*.log`. Use AUX_CENSUS=1
when collecting long runs to go past 500 outer A-lines. The isolated
snapshot VM was stopped.
The intermittent Finder fault at 00004d76 remains open.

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

The private fixtures remain under `~/src/mac-phoenix-wt/aux311/build/auxdisk`. Use `trace/option.log`
`trace/grep.log` and `trace/picker.log` with the Qt logs in AUX-Coverage.md
for the current pairs and `gh/` for the four archived
source inputs. The ROM, disk, traces and extracted binaries stay private.
The isolated GDB VM was stopped. Leave the user-facing QEMU and Terminal
demos alone. For a new trace see [replay](AUX-Hybrid.md#replay) and
[report regeneration](AUX-Coverage.md#regenerate).

```sh
cd ~/src/mac-phoenix
root=~/src/mac-phoenix-wt/aux311/build/auxdisk/trace/h3
git status -sb
cmake --build build -j8 --target executor-desktop executor_aux_tests executor_tests
ctest --test-dir build -j3 -R '^executor\.(aux_bridge|Aux68k\..*|AuxScheduler\..*|QuickDraw\..*|Dialogs\..*|desktop\.(aux_dialog|aux311|aux_redirect|finder|apple761))$' --output-on-failure
AUX_REDIRECT=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$root" ~/storage/web-library/boot-7.6.1.img
AUX_ALL=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$root" ~/storage/web-library/boot-7.6.1.img
AUX_COMMAND=grep executor/tests/desktop_hybrid.sh build/executor-desktop "$root" ~/storage/web-library/boot-7.6.1.img
AUX_COMMAND=grep AUX_FILES=1 executor/tests/desktop_hybrid.sh build/executor-desktop "$root" ~/storage/web-library/boot-7.6.1.img
cmake --build build-wasm -j8 --target executor-web-page executor_aux_tests executor_tests
python3 -B tools/macdecode/test_aux_coverage.py
```

Native and browser tests now check command execution and
the CommandShell prompt, keyboard input and return to Finder. Run
`executor/tests/web/tab_aux.mjs` with the WASM page directory, the System
image and the hybrid fixture root as its three arguments. The configured
CTest Playwright directory was stale. The direct Chromium run used
`NODE_PATH=~/.npm/_npx/e41f203b7505f1fb/node_modules` and
`CHROMIUM=~/.cache/ms-playwright/chromium_headless_shell-1243/chrome-headless-shell-linux64/chrome-headless-shell`. Verify installed paths before reuse.

The earlier file selection milestone verified 94 native and 90 WASM passes with one intentional skip on
each host. Qt passed ls, ls -a, grep, cancellation for each command
and five repeated pairs. Chromium passed all previous interactions,
grep match and no-match cases and the shell pipeline. The generated
code check and live coverage filters passed.
