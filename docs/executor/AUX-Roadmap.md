# A/UX 3.1.1 on Executor — next milestones

Handoff, 2026-12-19. Work on `wash/aux311` in
`~/src/mac-phoenix-wt/aux311`. The last working Terminal commit is
`5630df8bf`. [Builds, tests, runtime limits](AUX311.md) and
[reference machine and historical ROM work](../cpu/AUX311.md).

Start with the [handover and generated bridge](AUX-Handover.md).

## Decision and first action

The next visible goal is **Apple's original Commando dialog for ls** on
stock Finder, followed by the real command running in Terminal. Build the
smallest hybrid bridge that the binaries demonstrate they need. Keep native
Qt and browser WASM together. Use ordinary document associations for COFF
and scripts. No custom Finder, new Commando interpreter or Apple kernel
port is required to start. Persistent volume format is still undecided.

**Resume with the Standard File package.** [grep](AUX-Hybrid.md#h3--grep)
executes from the original Commando dialog on both targets with stdin.
Files to search reaches ADEA. Trace the selector, hooks and pathname
translation with a disposable Q800 file. CommandShell remains at
CommToolboxDispatch. See the [milestone retro](AUX-Retro.md).
Keep the live demo separate from disposable test instances.
Review [deferred work](#deferred-work) and refresh the [API coverage report](AUX-Coverage.md) at each milestone.

## H1 — Pin and trace hybrid startup (complete)

The [H1 report](AUX-Hybrid.md) includes both replay commands, the fixture
manifest and the measured UI and shared memory sequence.

## H2 — One hybrid process, one working Toolbox call (complete)

* Keep Apple's COFF startup and library code. Implement only measured
  device operations with real state. Determine which mappings the library
  expects and where it wants to install its user trap routine. Test whether
  ROMlib can service the first call before attempting ROM compatibility.
* The main risk is address translation. A UNIX Machine has a separate
  cpu::GuestMemory and VBR. ROMlib dereferences the classic Mac windows,
  low memory, handles and sometimes host stack pointers. Never feed it a
  raw UNIX pointer. Identify shared regions and copy arguments at the
  boundary. Preserve the existing Toolbox owner when UNIX tasks preempt it.
  Verify the 68k callback path back into COFF before generalising.
* Use a tiny reference-built hybrid first. Apple's /mac/src/examples
  contains sample.c, qdsamp.c, their Rez sources and a makefile showing
  low.o, low.ld, shared libraries and AppleDouble companions. Keep the
  unmodified samples for comparison. Run the smallest one that exercises
  the missing behaviour.
* **Pass** when the same COFF process writes via UNIX and calls the
  Toolbox, opens a window, draws, handles an event and exits back to a
  responsive Finder on Qt and WASM. Compare with QEMU. A version check
  alone is insufficient.

## H3 — Original Commando end to end

The original cmdo, Commando, sh and ls passed default execution and
keyboard cancellation on both targets. The checkbox and preview work
on both. Chromium also passed a radio selection, Run, mouse Cancel and
release outside a button. The second definition, grep, passed with stdin. Interactive file selection is open.

* Trace how cmdo obtains its MPST/MPS resource file and the script.
  Supply only accessed resources first. Compare ls options, help, file
  selection, command preview, Cancel, execution, stdout and exit status.
  Check command execution separately
  from the CommandShell Edit menu's insert-arguments behaviour.
* **Pass** when original cmdo draws the dialog, runs ls against a known
  directory and cancels cleanly, twice, on each frontend. Document any
  remaining dependency on CommandShell or on Apple's ROM. Only reconsider
  parsing Apple's 562 scripts ourselves if a measured blocker warrants it.

## P1 — Original media to a clean installed reference

Start media inventory alongside H1. The current LEMU disk is useful for
differential testing but contains local additions such as GCC and an
auto-login setup. Keep it separate from the reproducible product inputs.

The documented retail path for the Quadra is to start the 3.0.1 installation
floppy with the CD attached. It boots Mac OS and starts Apple's installer.
Disk Setup provides an HFS Macintosh bootstrap partition, swap and UNIX
root. Install the selected packages, boot the installed system, apply the
3.1 Upgrade CD and then AWS Tune-Up 2.0 for 3.1.1. The 3.0.2 step is
optional for that path. See [the illustrated installation](https://www.aux-penelope.com/aux_3.0.htm),
[the historical FAQ, G.03 and G.09](https://www.faqs.org/faqs/aux-faq/part2/)
and [the Q800 walkthrough](https://www.emaculation.com/doku.php/m68k-qemu-on-osx).
Other media variants may differ. Inspect them before assigning roles.

* The local macfetch index contains candidates named
  `APPLE_AUX_3-0-1_RETAIL.iso`, `AUX_3.0.1_Install_Boot_Disk.diskcopy_image.bin`,
  `AUX_3.1_Update.iso_.zip`, `AUX3-1InstallFS.iso`, `AUX3-1InstallDB.iso`
  and `AUX_3.X_FLOPPY.sit_.Bin`. No standalone Tune-Up 2.0 entry was
  confirmed. Inspect the floppy collections. A file named 3.1 may be a
  complete server distribution or only an update. None of these names is
  a verified pin. Prefer the shortest path verified against Apple media.
* Follow [Provisioning](../Provisioning.md) and [macfetch](../MacFetch.md)
  for identification, hashes and container unpacking. Existing HFS
  extraction only sees the Mac side. Inspect the partition map, boot
  scripts and UNIX payload before assuming an ISO filesystem or an archive
  layout. Do a clean install once under QEMU on a new scratch disk at SCSI
  ID 0. Save an offline reference after clean shutdown. Keep media,
  userland, ROMs and generated volumes local and out of Git.
* The current installed image's /Install.report lists 23 packages,
  including core_aux, utilities, cmdo, basicC, extendedC, macprog,
  macX, xclient, x11 and xprog. /Upgrade.report starts at 3.0.1 and
  unpacks AWS.Upgrade.cpio.Z. /Tune-Up.report starts at 3.1 and unpacks
  AWS.TuneUp.cpio.Z. Both update /etc/RELEASE_ID and Mac patch resources.
  /FILES describes paths. Verify /etc/RELEASE_ID and uname on the new
  reference. Compare the chosen packages and affected files after each
  stage. Do not assume all base packages are cpio.
* **Pass** when pinned original inputs, ordered steps and a selected
  package list yield a booted 3.1.1 reference with working cmdo and the
  hybrid examples. Record what required manual interaction. Do not
  depend on BridgeAgent for the A/UX installer.

## P2 — Extract, compare and assemble

* Support an installed raw disk first. Locate UNIX partitions from APM
  and BZB metadata and read the actual UFS geometry. The existing fixture
  reader assumes one root layout and only small regular files. Follow
  link targets inside the guest tree, preserve links in output and handle
  split /usr if present. Read offline, never modify the source.
* Inventory guest path, type, mode, UID/GID, timestamps, hard-link group,
  symlink target, size, data digest, package and input provenance. Keep
  AppleSingle v1 and AppleDouble % files byte-exact. Keep device nodes
  as metadata, never create host devices. Use an explicit allowlist for
  distribution files. Exclude accounts, secrets, local preferences,
  logs and generated caches. Supply synthetic devices at runtime.
* Group recipes by workload: shell, hybrid UI plus Commando, development,
  X11. Include transitive .lib dependencies, resource companions and
  selected System files. Compare against the clean install, including
  installer-created links and the final versions of overlaid files.
  Attempt direct extraction of base and update media only when parity
  is measurable. If it fails, keep the QEMU install as the bake step.
* **Pass** when repeated builds give identical logical inventories and
  matching selected files and links, and the shell plus hybrid probes
  run without depending on the LEMU disk. Compare logical manifests
  rather than raw disk timestamps.

## F1 — Finder and a persistent UNIX volume

* Start with a COFF data fork on HFS, type COFF, creator AxTm, Terminal
  BNDL/FREF and an Open Documents handler. Test cold launch and an
  already-running Terminal using Finder double-click. Preserve the busy
  shell. Define where arguments and output go before adding windows.
  Keep the executable bytes unchanged. The stock Finder remains the UI.
* Decide persistent storage separately. Test an ext2 library against
  existing image_io and overlays on native and WASM before adoption.
  Check licensing, open-unlink, hard links, symlinks, rename, permissions,
  fork data, case collisions and Finder identity across remount. The
  reference tree had 504 symlinks and 522 regular inodes with multiple
  names. Classic Mac path handling needs an explicit view of UNIX names.
  A small staging HFS disk can prove associations before this decision.
* **Pass** when Finder and the shell read the same files, edits survive
  restart, and an original tool can be launched twice without losing
  another job. Keep the current Terminal image usable during development.

## After those gates

Use Apple's CommandShell for PTY, foreground signals and Toolbox ownership.
Test launch in the reverse direction, Macintosh metadata utilities, native
development tools and then X clients. Keep MacX's Communications Toolbox
issue separate. The ROM machine remains an optional hardware investigation.

## Deferred work

When a workaround gets a program past a call, record the remaining
difference here with a workload that would expose it. Keep the next
blocking call at the top of this roadmap. Close an item with a link to
the test or reference trace that settled it. A passing startup replay
only covers the path it exercised.

### Hybrid startup and UI

See the [Q800 and Executor measurements](AUX-Hybrid.md). Recheck on
both Qt and WASM as these paths become reachable.

| Open difference | When to revisit and what to verify |
|---|---|
| TRAP #15 compatibility flags | Before relying on signal or compatibility modes, compare #127 and #128. Apple starts at 0x403, sets 0x41f and returns the old flags. Executor starts at zero and returns zero on set. Identify which bits affect the workload. |
| Startup environment | getdomainname (#100) is unsupported. The private replay omits /etc/passwd, .aux_prefs and the System file. Trace #100 output and compare home, preferences and System discovery with a clean test account if behavior diverges. Keep real account data out of fixtures. |
| Low memory and UI ownership | tLOW is private, CurrentA5 is provisional and fork after attach is rejected. For H2, trace timer and event callbacks into COFF. Switch to Finder and back during a busy UNIX task and verify A5, heap, event delivery and cleanup. Test fork and exec from an attached process before supporting hybrid children. |
| Timers and events | AUX_ATTACHTIMER refreshes ticks at CPU run boundaries. BEGINAPPLICATION supplies a private suspend notification. OSDispatch 0013/0011 round-trip a UNIX PID. The archive identifies Mac PID lookup and a foreground request. Foreground switching and keyboard delivery work. Verify timer callbacks, suspend/resume and masks against QEMU. |
| CommandShell startup | TRAP #15 setregid (#88) at 100003a2 returns ENOSYS before MaxApplZone. Trace CommandShell separately on QEMU. Decode A08B at 1002825a before connecting it to MacX work. |
| Hybrid process lifetime | One background job per automation session uses a default Mac partition. Check the requested layer size, SIZE handling, multiple jobs, foreground switching and exec before sharing this path with Terminal. |
| QuickDraw globals | InitGraf copies values once. The reserved bytes and framebuffer pointer stay zero in COFF. InitWindows exposes a snapshot of WMgrPort at 8100. Verify live fields and region handles before drawing. Check A86E register side effects and callbacks. |
| Qt launch stress | Intermittent Finder illegal instruction at 00004d76 after synthetic reset and repeated Apple launches. [Stress replay and evidence](AUX-Hybrid.md#qt-launch-stress). Reproduce with delayed Finder startup and watch the caller that supplies A4. Root cause unknown. |
| Manager startup | Only private suspend-event flushing, cursor state and nil InitDialogs callbacks are modeled. Verify foreground menus and input as soon as a window appears. |
| Trap patches | MenuKey and RecoverHandle replacements are private to the COFF CPU. The original MenuKey call still stops. Verify RecoverHandle chaining. Trace cleanup and verify restore when canceling and repeating cmdo. |
| Syscall 136 | cmdo uses TRAP #15 at 47f0677a after installing MenuKey. QEMU returned zero. Executor reports ENOSYS. The kernel table names it _gettimeofday. Compare its output before relying on time values. |
| Custom controls | CDEF 258 draws through the UNIX CPU. CDEF 257 draws. Implement custom hit testing, popup tracking and action callbacks. Check More options, Output & Error and file selection. Compare mouse Cancel with Q800. Test nested updates and arbitrary definition lifetimes. |
| Toolbox memory | The outer 64 KiB alias window now coexists with one guest parsing zone. Master pointers are fixed. Check pressure, compaction, zone disposal, handle reuse and nested color handles before relying on them. Check Finder survives a failed allocation. |
| Working directories | The observed /mac/bin failure is correct on Apple. Default root open and lookup now work. Verify close, relative names, other directories, async completion and ioCmdAddr before file selection or F1. |
| Resource forks | CurApRefNum 2 names a private copy from the v1 % companion. The Q800 trace proves a nonzero refnum only. Commando CODE resources load from AppleSingle. Check lookup order, casing, repeated resource identity, missing forks, OpenRFPerm fallback and close. Both grep and ls now load. |
| Nested application | The second InitGraf has a distinct thePort slot. OpenPort uses guest copies of rectangular regions. Verify ClosePort, nonrectangular clipping and drawing before relying on live ports. Scrap is empty, cursor changes private and trap probes limited to startup. The menu snapshot currently accepts empty bars only. Test restoration of A5, stack, zone and patches on exit. |
| Dialog and TextEdit | Help and preview redraw via user-item callbacks. Keyboard editing passed for grep. Check text selection and disposal. Compare TEActivate and zero-sleep polling with the Q800. Track typed input through the foreground process and verify that no events leak back to Finder. |
| Environment | Only the A/UX bit of HWCfgFlags is set. SysEnvirons reflects Executor. Volume probes supply minimal private root metadata. Verify other bits, directories and volume fields when used. |
| Launch path | Hybrid support is available through aux-exec only. The packaged Terminal has a separate runtime and 25-file set. At H3/F1, test a real launch from Finder and Terminal with an already busy shell, including Cancel, relaunch and exit status. |

### UNIX services and provisioning

| Open difference | When to revisit and what to verify |
|---|---|
| ExitToShell | Only a non-returning SIGTERM handler is supported. Check default and ignored dispositions, blocking masks, the remaining context layout and sigreturn before generalizing. |
| Console and job control | /dev/console opens without I/O. Terminal Control-C currently replaces the shell. For CommandShell, test a PTY, foreground signals, EOF and interrupting a pipeline while preserving cwd and variables. |
| Process and file semantics | See [runtime limits](AUX311.md#implementation). Test pipe backpressure, children surviving parent exit, descriptor sharing, metadata, permissions and IPC as real programs need them. GCC has run only in QEMU. Use a compile, link and run on Executor to expose the next gaps. |
| Media and persistence | P1/P2 still need pinned original media, a clean 3.1.1 install and comparison with the fixed-layout UFS reader. At F1, verify links, resource companions, case and permissions survive remount. Closing Terminal currently loses UNIX changes. |
| X11 | Before claiming MacX works, resolve [Communications Toolbox discovery](../cpu/AUX311.md) separately from UNIX sockets. Verify a listener, xdpyinfo and an original X client. |

The [ROM port and MachTen experiments](../cpu/AUX311.md) remain optional
references. Reopen them only for a question the Q800 cannot settle.
