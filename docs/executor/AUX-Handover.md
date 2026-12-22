# A/UX on Executor • Finder, ext2 and the GCC bootstrap

[Mount the Q800 disk](AUX311.md#mount-the-q800-disk) with `aux-mount`
for CommandShell and the automation session. Native saves a separate
overlay. Both WASM builds save changes to the companion server by default.
Use `?local=1` for browser-local storage. [Ext2](AUX311.md#private-ext2-developer-image)
uses OPFS and the raw UFS mount uses IndexedDB. The packaged
Terminal still runs in its own temporary tree. The [Finder launch and
interactive Terminal tests](AUX-Finder-Terminal.md) passed all five
independent sessions on Qt and both WASM builds.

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
  159 Pascal and 20 register adapters, with 313/1,315 candidate routes.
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

The [Finder exit notification fix](AUX-Hybrid.md#qt-launch-stress) reduced
00004d76 from 26/60 to 0/60 stressed Qt sessions. The regression
uses a synthetic caller with application-death notifications enabled.
The expanded selection including ResourceTest passed 108 native, 103
threaded WASM and 100 single-thread WASM checks. Chromium passed
Finder disk opening, ordinary guest launches, mounted CommandShell
and the Commando suite on both builds.

## Native C toolchain

[Build and replay](AUX311.md#build-a-c-program-in-commandshell).
Apple's /bin/cc, /lib/cpp, /lib/ccom, /bin/as and /bin/ld ran on
Executor before changing the runtime. On the Q800, make also invoked
/lib/optim for its default `cc -O -c` rule. A mounted native replay
originally stopped at “Don't know how to make main.c”. Stat succeeded
but st_mtime was zero. Returning the UFS1 inode time and updating it on
creation, truncation and write in the live session fixed that workload.
No new syscall routes or overlay version.

The Q800 snapshot, Qt and both Chromium builds returned 42 and ran the
edited program. In Chromium the second make skipped both objects. A
later value.c edit rebuilt only value.o and relinked, returning 43.
The native shell also diagnosed a syntax error and accepted a corrected
source. Private reference traces are `build/aux-cc/cc.qlog`,
`make2.qlog` and `edit.qlog`. The isolated Q800 was stopped.

**Run `make -a` after a raw UFS remount.** AUXTREE2 loses timestamp ordering.
The stale result and forced rebuild are in `build/aux-cc/stage6.log`.
The original utilities also attempted chmod (#15), alarm (#27) and
times (#43). They completed these builds without those calls.

## Next session

Checkpoint, 2026-12-22. The original Finder runs in classic mode.
The ext2 driver is opt-in, and the UNIX runtime covers 58 of 148
inventoried syscall slots including partial handlers. The reference
remains Apple's Q800 kernel. Product builds do not include Apple media.

[Directory moves](AUX-Ext2-Directory-Rename.md), [open directory
replacement](AUX-Ext2-Directory-Replacement.md), [access times](AUX-Ext2-Atime.md)
and [checkpoint retry](AUX-Ext2-Write-Status.md) have independent native
and browser checks. Keep a failed save mounted and retry aux-sync. The
driver has no journal. Late write failures during a directory move can
leave inconsistent entries or counts.

The per-test short hashes in the A/UX notes
refer to the local development history. The publication branch groups
those changes and excludes private workspace transcripts.

1. Reproduce the [Finder drag failure](AUX-Finder-Drag.md) using the
   [original Finder fixture](AUX-Finder.md). Try OSDispatch selector 4
   returning the calling process's existing layer. Verify folder and
   Trash moves and a responsive Finder afterwards. Do not advertise
   A/UX Gestalt until the UNIX volume and startup selectors are ready.
2. Address the measured [working directory discrepancy](AUX-Ext2-Directory-Replacement.md#working-directory-discrepancy).
   Apple permits replacing a live working directory and subsequent relative
   stat fails with ENOENT. Executor currently returns EBUSY. Keep late write failures and moves of final
   symlinks separate. The [directory block fix](AUX-Ext2-Directory-Blocks.md)
   only establishes getdirentries behavior at aligned offsets.
3. The [Terminal identification fix](AUX-Terminal-TTY.md) lets plain sh
   prompt after launch from Finder. The packaged shell still uses a
   temporary tree. Use mounted CommandShell for the persistent ext2
   development environment. The [browser automation limit](AUX-Ext2-Times.md#browser-automation-limit)
   can silently truncate long commands. Test explicit rejection before
   execution or full delivery using end markers and UTF-8 boundaries.


[Private ext2 provisioning and frontend checks](AUX311.md#private-ext2-developer-image)
and the [GCC bootstrap](AUX311.md#gcc-bootstrap-on-ext2) passed. The driver
is opt-in with EXECUTOR_LWEXT4. Read `build/ext2/latest` for the private
developer image directory and `build/ext2/current` for the bootstrap
directory. The latter contains dev.ext2, dev.ext2.gcc-test, gnu.stdout,
apple.ov and the checked merged copy stage3.ext2. Keep these private.
The ext2 selection passed 113 native, 107 threaded and 104 single-thread
checks. The Qt and Chromium replays used the stock Finder.

Independent QA on 2b7e01d0c passed the [original A/UX Finder](AUX-Finder.md)
on Qt and both Chromium builds. Qt's launched resource fork matched the Q800
original. Finder operated on HFS under System 7.6.1. UNIX volume access
remains a separate task.

[Regular-file rename on ext2](AUX-Ext2-Rename.md) passed the open-target
and invalid-path checks across remount. QA passed 97 native regressions,
the ext2 guest test, Qt CommandShell and all four mounted browser replays.
The Q800 reference comparison remains open. [Guest hard links](AUX-Ext2-Links.md)
passed native and all four browser configurations on 74fe3debd.
[Guest symlink and readlink](AUX-Ext2-Symlinks.md) passed independent
QA on 852e064a1 in native and both Chromium builds, with server and
local storage. Native also checked the removed working directory and
COFF resource companion. [Full-length ext2 names](AUX-Ext2-Names.md) passed
native and both browser storage modes on f58da7b88. [Mode and ownership](AUX-Ext2-Metadata.md)
passed remount checks on 0aa2ba097. [Guest utimes](AUX-Ext2-Times.md)
passed native and all four browser replays on 960fa7a5a. Access times
now reflect guest reads. See the [write retry tests](AUX-Ext2-Write-Status.md).
The [threaded local reload test](AUX-Ext2-Atime.md#threaded-local-prompt-timeout) now waits for Finder to clear the shutdown alert.

The [pipe replay](AUX-Scheduling.md#pipe-backpressure) passed on Qt and
both mounted WASM builds. The targeted suites passed 112 native, 107
threaded WASM and 104 single-thread WASM checks. The Q800 snapshot
was stopped. Private probes and logs are under `build/aux-pipe/`.

A useful next comparison is an early reader exit with a live producer.
Check default and ignored SIGPIPE on Q800 before extending the current
EPIPE path. Keep the packaged Terminal and live demos separate.

## Background jobs and vi

Q800 Control-C reached the shell, the background loop and both cats.
The background shell ignored SIGINT. Command-W asked AUX_CHECK_KIDS
(selector 6) about the shell PID and got 1 with the loop running, 0
after kill and wait. Closing the master sent SIGHUP to both shells.
CommandShell reaped its child and init collected the orphan. Typing
exit also sent SIGHUP to the background job. The isolated VM was stopped.
Private logs in `build/aux-jobs/` include bg.log, kid.log, nokid.log,
close.log and qexit2.log.

Executor now runs the original CommandShell close confirmation with
ALRT and DITL 130 and the guest keyboard filter. Qt also exercised
mouse Cancel and OK. The [mounted checks](AUX311.md#mount-the-q800-disk)
exercise cancellation, hangup, reopening, [vi](AUX311.md#edit-a-file-with-vi)
and the compiler. The synthetic regressions check the last master close,
group kill, the missing PID after wait and a split terminal sequence.
The [program report](AUX-Coverage.md#missing-apis-by-program) includes
children and grandchildren from the mounted session.

## CommandShell lifetime

On 2026-12-21 the [mounted replays](AUX311.md#mount-the-q800-disk)
passed on native Qt and both Chromium WASM builds. Control-C preserved
the shell, marker and cwd. A second pipeline produced output. Exit
closed the window and Command-N opened a working shell in the same app.
These are emulation results. The Q800 reference was a private snapshot.

* Shell 173 exited with status 0. The kernel posted SIGCLD (18) to
  CommandShell 171. Its mask went from 0 to 0x20000 in the handler at
  100080c0, which sets a flag. The stack return stub loaded syscall
  150 and executed TRAP #15. After sigcleanup the mask was zero.
  Signal 6 also ran before C1 selected readable. The master read failed
  with EIO (5), then wait returned 173 and status 0. This sequence
  establishes both paths. It doesn't isolate which event is sufficient.
* Mounted native Executor at the local checkpoint 527c434f6 saw shell 2
  exit with status 0. CommandShell kept selecting and reading fd 6
  without calling wait. Changing EOF to EIO alone left it polling.
  Delivering SIGCLD and returning through sigcleanup reached wait.
  CloseWindow unlinks the guest WindowRecord and disposes the ROMlib
  copy. TMDispose releases the terminal. MenuKey and HiliteMenu use
  ROMlib on the Mac owner for Command-N.
* In the next window, `cat | cat` ran in shell 174's foreground group.
  C1 termio flags were 0506/0005/00bd/003b, with ISIG, ICANON, ECHO
  and VINTR 03. Control-C posted SIGINT to 174 and both cats. On a
  repeat, both reads (47f03b58) and wait (00009108) had D0 = 4
  and carry set before signal processing. Neither cat returned to user
  code. Shell 174 entered 00001bc8 with mask 2, SP fffffcf0, return
  stub fffffd14 and context fffffd1c. It returned via sigcleanup and
  retried wait. Shell 174 reaped 183 and PID 1 reaped the reparented
  184, both with raw status 2. The original run printed `174 kept`
  and `/tmp` before and after. `echo again | cat` printed `again`.
* Originally, Executor echoed VINTR into TMStream and stopped at
  A08B (1002798e). It now signals the foreground group. Qt recorded
  shell 2 reaping 3 and the runtime collecting orphan 4 with status 2.
  In a separate 18-interrupt run, all 36 cats were accounted for and
  shell 2 still printed `2 kept`, `/tmp` and the next pipeline result.
  The packaged Terminal retains its independent restart behaviour.

Private evidence under `build/pty-lifetime/` includes `exit2.log`,
`qint.log`, `q5.log`, `native-exit.log`, `native-int.log`, `eio.log`, `reopen.log` and `stress.log`.
The isolated VM was stopped. Use a fresh disposable mount per native
run. Type a line after starting the pipeline, interrupt, then check
the shell state and a second pipeline. Use aux-stop only for cleanup.

```sh
cd /tmp
marker=kept
echo "$$ $marker"
pwd
cat | cat
# Press Control-C after entering a line, then run the following.
echo "$$ $marker"
pwd
echo again | cat
```

**Where to look.** The private startup and keyboard traces are
`build/pty/q.log` and `build/pty/keys.log`. The isolated Q800 VM was stopped.
See [scheduling and ownership](AUX-Scheduling.md) for reference material.
Enable `EXECUTOR_AUX_TRACE=1` for the native replay. Keep private logs
and disk data out of the web root and Git.

* [runtime.cpp](../../executor/core/aux68k/runtime.cpp) owns the PTY,
  process table, parked syscalls and scheduler. Start with `Pty::send`,
  `Runtime::State::terminate`, wait (#7), signal (#48), select (#82),
  the disposition and mask calls (#129–131), setsid (#146), sigcleanup
  (#150) and `Runtime::run`.
* [Machine::deliverSignal](../../executor/core/aux68k/machine.cpp) saves
  the ordinary integer context. Toolbox switches stay on the Mac owner.
  Mounted WASM uses local slices. Native can hand UNIX work to the worker.
* [Guest tests](../../executor/tests/aux68k.cpp) cover drained-master
  carry and EIO, child notification during read, masked PTY interrupts,
  coalescing and signal return. The targeted selection below passed 93
  native, 88 threaded WASM and 85 single-thread WASM checks. The first
  native run and a separate redirection replay hit the known Finder
  fault at 00004d76. Both passed on retry. All four Qt coverage runs and
  both Chromium hybrid suites passed on the final runs.

See [kernel gaps and acceptance tests](AUX-Roadmap.md#kernel-work-remaining)
and [all 90 missing syscall slots](AUX-Roadmap.md#missing-syscall-slots).
The two missing calls in the Commando sample are getdomainname and
_gettimeofday.

## Other open work


Check scroll tracking with a nonempty field in awk. Opening panels alone
does not exercise dragging a scrollbar. Private Q800 startup traces for
awk, sort, f77 and xterm are in `build/scroll/q-*.log`. Use AUX_CENSUS=1
when collecting long runs to go past 500 outer A-lines. The isolated
snapshot VM was stopped.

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
ctest --test-dir build -j3 -R '^executor\.(aux_bridge|Aux68k\..*|AuxScheduler\..*|ResourceTest\..*|QuickDraw\..*|Dialogs\..*|desktop\.(aux_dialog|aux311|aux_redirect|finder|apple761))$' --output-on-failure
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
