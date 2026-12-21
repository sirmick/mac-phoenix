# A/UX scheduling and Toolbox ownership

A UNIX timeslice can end while a Macintosh application owns QuickDraw.
Only a Macintosh process switch may install another application's low
memory, traps and host state. The [Process Manager](../../executor/core/romlib/process.cpp#L1614)
already does this and parks the C++ stack on a coroutine.

## Reference on devel

The private reference is under `~/src/mac-phoenix/build/auxdisk/ref`.
Keep it out of Git and the web root. Preserve it before removing the build
directory. The relative paths below start there.

* `System7.1/ProcessMgr` holds the seven archived files used here. In the
  [7.1 switch path](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Switch.c#L185-L215),
  the Process Manager saves the outgoing world and restores the incoming
  one before comparing the UNIX task IDs.
  [Aux.a](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Aux.a#L76-L104)
  calls the [switch glue](https://github.com/Arquivotheca/System_7.1/blob/b66c823ec294e45d01e5502925b89ef59564d451/ProcessMgr/Aux.c#L465-L518)
  for a change of task. This is illustrative source. The installed build
  may differ.
* Open `kernel/Ownership.gpr` in Ghidra 12.1.4 with its adjacent
  `Ownership.rep`. Or search `kernel/ghidra.log` for `probe_100887f0`.
  `CheckAux.java` produced the eight decompilations. The unstripped
  `unix` COFF SHA-256 is
  `ddb8dc3b59923e2d7bfe0c16b52c4cd0137562116ab8397beb76d79cdaf1b526`.
  `text.bin` is its .text at file offset 32456, length 668064, loaded
  at 0x10000000 as big-endian 68000. Use the COFF symbols and
  `uinter.h` for names and layouts. In particular, the active pointer
  is at layer + 0x2e and the PID word at attachment + 0x14.
* `trace/` has private GDB observers and logs from an isolated QEMU q800
  snapshot, 128 MiB, no network. Follow the [boot instructions](AUX-Hybrid.md#replay).
  In that directory use `gdb-multiarch -nx -batch -x base -ex 'source owner.py' -ex detach`
  before running `/mac/bin/cmdo ls` from CommandShell. The observers use
  this exact kernel and internal hardware breakpoints. Use a separate
  invocation of `exit.py` while the dialog is open, then press Return.

| Observation | Q800 evidence from 2026-12-20 |
|---|---|
| Attach | `owner.log` shows task 173 entering UI_attach_layer at 10087466 and sleeping with 171 active. |
| Handoff | UI_switch at 100887f0 changes l_active at 10088872. At 100888d8 the new owner is installed before ui_wakeup (10088b18). At 10088932 the outgoing task enters ui_sleep (10088b74). The reverse switch was also observed. |
| Waiting | In `wait.log`, task 176 enters kernel sleep from 1008677c inside UI_getosevent while 176 remains active. It also sleeps from 10088bcc in ui_sleep with 171 active. Sleeping alone does not identify the owner. |
| Normal exit | `exit.log` captures task 173 handing back to 171 with argument ffffff55 (−171) before the termination path at 10088920. |
| Forced exit | `killed.log` records task 180 handing back to 171 and exiting with 9 after `/mac/bin/cmdo ls & sleep 3; kill -9 $!`. CommandShell accepted another command. This covers an inactive victim. The active victim path remains unverified. |

## Executor implementation

* [Runtime](../../executor/core/aux68k/runtime.cpp) schedules processes
  in PID order and resumes a partial round after the last task served.
  Each dispatch gets up to eight 4,000-cycle MAME slices. Every slice,
  including a partial one ending at a trap, consumes the shared budget.
  Ordinary worker turns get 128 slices, hybrid turns 256 and the initial
  command or input request 512 to retain immediate short shell replies.
  On the Mac slice hook the automation session can now run 32 rounds
  within the existing 128-slice budget. The packaged Terminal keeps
  its two rounds.
  This bounds guest CPU work. A long host function can still overrun a
  frame. A pure UNIX poll collects status and output. Hybrid polls still
  supply event turns.
* [Worker](../../executor/core/aux68k/worker.cpp) alternates whole Terminal
  and automation sessions. A blocked session leaves the queue until input
  or EOF. The Mac withdraws a session and waits for any active turn to
  finish before accessing files, stopping, replacing or destroying it.
  No scheduling lock spans guest execution. Each session owns its
  process list, descriptors, pipes and files. SoftFloat uses thread-local
  state and Musashi reapplies each core's FPCR in execute_run.
* UI_ATTACHLAYER ends the current turn before any Mac sample or Toolbox
  callback. The [host](../../executor/host/auxiliary.cpp) resumes it at a
  Macintosh event boundary on the existing COFF coroutine. The Mac keeps
  the session through the ExitToShell handler until exec or exit destroys
  the old Machine, since its allocations have ROMlib deleters.
* The unit of transfer is a **session**. Siblings can use the remainder
  of a turn when the hybrid yields. During a blocking C++ Toolbox call,
  only another independent session can progress on the worker. This
  avoids sharing a mutable filesystem or pipe across threads. One hybrid
  at a time is still supported. General signal delivery is still open.
* Keep resumable control tracking. The browser test stops Commando while
  holding Cancel and requires Finder to return before releasing the
  button. Browser input during a blocking tracking loop would still leave
  the automation request waiting for an event call.

## Reproduce

Native builds start one UNIX worker on demand. Deterministic mode and
the ordinary WASM build retain execution on the Mac slice hook. A
pthread build requires a secure cross-origin-isolated context with
SharedArrayBuffer. The Go server sets the isolation headers. Check
`crossOriginIsolated` on the served origin before choosing this build.
The video driver renders inline on WASM, leaving the one prestarted
pthread available for UNIX.

```sh
emcmake cmake -G Ninja -B build-aux-web -DCMAKE_BUILD_TYPE=Release -DEXECUTOR_AUX_THREADS=ON
cmake --build build-aux-web --target executor-web-page executor_aux_tests executor_tests -j8
ctest --test-dir build-aux-web -R '^executor\.(Aux68k|AuxScheduler|QuickDraw|Dialogs)\.' --output-on-failure
```

Use [the hybrid tests](AUX-Handover.md#restart-and-verification) with
`build-aux-web/executor/frontends/wasm` for Chromium. Test both variants.

## Scheduler stress tests

These use synthetic COFF programs in [aux68k.cpp](../../executor/tests/aux68k.cpp).
They need no ROM or A/UX disk. Use the same commands with `build-wasm`
or `build-aux-web` for Node, respectively without and with pthreads.

```sh
cmake --build build --target executor_aux_tests -j4
ctest --test-dir build -R '^executor\.AuxScheduler\.' -V

# Make the known overrun a failing test. The watchdog still stops the guest.
AUX_STRICT_TIMESLICE=1 ctest --test-dir build -R 'AuxScheduler.FpuSliceOverrun$' --output-on-failure

# Repeat the positive cases without paying for the watchdog on every pass.
ctest --test-dir build -R 'AuxScheduler\.' -LE xfail --repeat until-fail:10 --output-on-failure
```

* **FullTableFairness** fills all 16 process slots. Each writer emits
  its PID. Varying budgets from 1 to 129 must yield exactly 14,624
  writes over 320 turns, with every PID once per group of 16.
* **RepeatedHandoffAndWakeup** runs on threaded builds. A CPU-bound
  writer shares the worker with an echo job. Check both for progress,
  park on each empty read, deliver 64 individual bytes then EOF, and
  repeatedly withdraw, stop and restart the writer.
* **FpuSliceControl** runs FSINH.X on 1 with FPCR $A0. The guest
  writes a marker immediately before the target instruction. The next
  call gets one 4,000-cycle slice and must reach exit(42).
* **FpuSliceOverrun** changes the input to 200,000,000,000, reproducing
  the slow SoftFloat exponential loop. A slice boundary cannot interrupt
  that C++ loop. The [Python watchdog](../../executor/tests/aux_watchdog.py)
  gives a disposable process two seconds including startup and the
  small control. Only a timeout between the large input's entry and
  return markers counts as the known failure. CTest reports it as
  skipped with XFAIL by default and failed in strict mode. A crash,
  missing marker or wrong exit status fails in both modes. If the
  instruction finishes correctly, the test passes in both modes.
  Always use CTest to run the negative case. The deadline is a hang
  detector, not a real-time target for ordinary slices.

## Pipe backpressure

The private 3.1.1 Q800 kernel reported 8192 in fifoinfo at 1100dce8.
The installed limits.h agrees for PIPE_BUF. A C producer issued one
1,048,713-byte write to a pipe through `dd bs=1021`. The write returned
the full count and cmp matched the file. Three copies concatenated and
sent through cat and dd also compared equal. The native Qt replay of
the single large write checked the count in the producer and the bytes
in cmp. These are emulated runs.

The old native replay of `cat /tmp/payload | dd bs=1021 | cmp - /tmp/payload`
reported a cat output error and early EOF at cmp. The new run passed
3 MiB plus 137 bytes, including the final 164-byte partial dd block.
The browser uses a fresh test profile with System 7.6.1. Mounted WASM
uses local slices on both builds. A double-click opened the image in
Finder while the pipeline was still running.

| Chromium build | Transfer | Finder window open | Median app request | Slowest app request |
|---|---:|---:|---:|---:|
| Single-thread WASM | 19.80 s | 603 ms | 16 ms | 37 ms |
| Threaded WASM | 20.46 s | 743 ms | 16 ms | 115 ms |

These measurements are from the final mounted replays on devel.
Earlier trials saw an app request take 369 ms during a concurrent build.
With only two rounds per Mac hook, both transfers exceeded 60 seconds.
A single-thread diagnostic with intermediate dd counts completed in
144 seconds. At 32 rounds, capping execution at 64 slices took about
37 seconds. Using the standard 128-slice cap took about 20 seconds.
The native worker completed the comparison in 1.36 seconds between
the initial shell reply and completion, with 966 interleaved Finder
replies. Request timing includes frontend and host scheduling.

* **PipeBackpressure** parks a guest producer in write and writev. The
  parent waits on stdin before draining 257 bytes at a time. The test
  checks the completion marker, byte order and EOF with one-slice turns.
* **PipeReaderExit** closes the reader with and without a SIGCLD handler.
  A two-byte write cannot fill the one free byte. A larger write reports
  its accepted prefix once. Both cases exercise interruption and close.

## Local measurements

Ryzen 9 9955HX, release builds, headless Chromium. A synthetic guest forks
four generations for 16 tasks, each doing DBRA from 6000 then getpid in
a loop. Before budgeting, five polls had a median of 1,539 ms. With
Finder settled for 2.5 seconds, three groups of five polls gave medians
of 19.0 ms threaded and 17.1 ms single-threaded. The three threaded stops
took 6–13 ms. The 500 ms outlier during startup also occurred with no
UNIX job. These are page request times, not scheduling deadlines.

With Finder idle, a second guest wrote one byte after each DBRA loop.
Across three 1.5 second windows without polling, median output was
2,985 bytes/s threaded and 144 bytes/s on the Mac slice hook. This
measures time available to the guest, not CPU instruction throughput.
The threaded page used one additional Worker. Median time from navigation
to first frame on three fresh launches was 372 ms versus 351 ms.

The private `bench/` directory alongside the traces holds the synthetic
COFF images, probes and logs. From the repository root with Playwright
configured as in the handover, run `node build/auxdisk/ref/bench/warm.mjs
"$web" "$image" "$root"` using the page directory, System 7.6.1 image
and hybrid fixtures. Substitute `through.mjs` for output rate.
`startup.mjs` accepts the two page directories.

### Verification scope

Release builds passed 81 selected native and 78 threaded WASM checks
including CPU, A/UX, QuickDraw and dialogs. The ordinary WASM runtime
passed 21 A/UX tests. The threaded browser also ran all 23 A/UX unit
tests inside a Worker. Qt and Chromium replayed the original Commando
commands. Chromium exercised Terminal interrupt, restart and relaunch.
Four Qt runs of five CommandShell/Commando pairs each passed. The known
Finder fault at 00004d76 occurred during an earlier budget experiment.
The [later fix](AUX-Hybrid.md#qt-launch-stress) separates the COFF
caller from the launcher. These results cover emulation, not physical hardware.
