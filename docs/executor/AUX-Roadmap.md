# A/UX 3.1.1 on Executor — next milestones

Handoff, 2026-12-26. See [the latest handover](AUX-Handover.md),
[Builds, tests, runtime limits](AUX311.md) and
[reference machine and historical ROM work](../cpu/AUX311.md).

## Decision and first action

For Finder compare [the UNIX root and space queries](AUX-Finder-Replay.md#unix-startup)
with the mounted tree. For UNIX commands, start with [df and statfs](AUX-Coverage.md#unix-command-sweep).
Keep [silent command truncation](AUX-Ext2-Times.md#browser-automation-limit) separate.
[Working directory replacement](AUX-Ext2-Directory-Replacement.md#working-directory-discrepancy)
now leaves relative lookups returning ENOENT on the displaced directory.
The [Finder drag fix](AUX-Finder-Drag.md#executor-result-2026-12-26)
covers classic volumes. See the [handover](AUX-Handover.md#next-session)
for the separate UNIX volume and browser automation issues.

[CommandShell child exit and interrupts](AUX-Handover.md#commandshell-lifetime) passed on Qt and both WASM builds.
The [Finder 00004d76 regression](AUX-Hybrid.md#qt-launch-stress) now passes.
[Native cc and make](AUX311.md#build-a-c-program-in-commandshell)
compile, link and run a two-file project. Use `make -a` after a raw UFS remount.
[Ext2](AUX311.md#private-ext2-developer-image) preserves timestamps.
[Background jobs and vi](AUX-Handover.md#background-jobs-and-vi) passed
the mounted replays. [Pipe backpressure](AUX-Scheduling.md#pipe-backpressure) passed with a slow reader. Scrollbar tracking
with content remains a separate UI follow-up.
All 562 [catalogue titles](AUX-Coverage.md#commando-startup-sweep) drew
in Qt. Sort and xterm secondary edits passed Continue and Cancel on Qt
and both WASM builds. [CommandShell startup](AUX-Coverage.md#commandshell-startup) now runs the original shell on the guest PTY.
[Commando redirection](AUX-Hybrid.md#h4--output-and-error) now works
on Qt and both WASM configurations. The private Terminal and hybrid
automation sessions remain separate.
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
release outside a button. The second definition, grep, passed with stdin. Single and multiple file selection work for the measured grep dialog.

* Trace how cmdo obtains its MPST/MPS resource file and the script.
  Supply only accessed resources first. Compare ls options, help, file
  selection, command preview, Cancel, execution, stdout and exit status.
  Check command execution separately
  from the CommandShell Edit menu's insert-arguments behaviour.
* **Pass** when original cmdo draws the dialog, runs ls against a known
  directory and cancels cleanly, twice, on each frontend. Document any
  remaining dependency on CommandShell or on Apple's ROM. Only reconsider
  parsing Apple's 562 scripts ourselves if a measured blocker warrants it.

## H4 — Commando redirection

[Output and Error](AUX-Hybrid.md#h4--output-and-error) use Apple's
CDEF and sh. Keep the Mac Toolbox on the Mac thread and the UNIX
files private. Terminal can launch cmdo. Finder document associations and the
persistent volume format remain open.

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
* The [lwext4 ext2 probe](../../tools/aux311/ext2/README.md) used image_io
  and the existing overlays on native and both WASM builds. A one-byte
  edit with mtime dirtied two blocks. The [opt-in ext2 driver](AUX311.md#private-ext2-developer-image)
  passes open-unlink-recreate and sparse extension. [Regular-file rename](AUX-Ext2-Rename.md)
  preserves open destinations. Keep UFS for the reference disk.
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

## Kernel work remaining

The [inventory](AUX-Coverage.md) and runtime dispatch agree on 64 of
148 installed syscall slots with handlers. 84 lack routes. This count
excludes ioctl, whose request families are counted separately. It includes
partial handlers and counts aliases as separate slots. The four Q800
Commando workloads used 20 slots. All 20 have routes after the
[UNIX command sweep](AUX-Coverage.md#unix-command-sweep).

| Area | Current boundary | Useful acceptance test |
|---|---|---|
| Signals, job control and child lifetime | Guest kill, SIGHUP, SIGCLD, PTY SIGINT and integer sigcleanup cover the measured jobs. No waitpid, general sessions or foreground group switching. The initial task exiting ends the job. | Compare a background reader competing for the same PTY on Q800. |
| Blocking I/O and time | Blocking pipe writers park and resume. Select handles read readiness with zero or infinite timeout. Both gettimeofday calls use UTC. No general timers or alarm. | Check SIGPIPE on early reader exit, write readiness, read timeout and alarm interruption. |
| UNIX file semantics | [Block overlays](AUX311.md#mount-the-q800-disk) persist. [Hard links](AUX-Ext2-Links.md) work on ext2 regular files. [Symbolic links and readlink](AUX-Ext2-Symlinks.md) work on mounted ext2. [Directory moves](AUX-Ext2-Directory-Rename.md) support unused destinations and [empty directories](AUX-Ext2-Directory-Replacement.md). Missing final symlink moves, truncate by length, fsync, locking and filesystem statistics. [Guest utimes](AUX-Ext2-Times.md) works on ext2. | Save via temporary file and rename, reopen after reset, then compile, link and run a small C program from the mounted tools. |
| Identity and access | Fixed root identity. [Modes and ownership](AUX-Ext2-Metadata.md) persist on ext2. No permission enforcement or user or group switching. | Compare file creation, umask and access checks as two users on Q800. |
| Address spaces and IPC | Fork copies pages. Per-task mappings and heap growth are bounded. Only the Toolbox low-memory shared segment is modeled. Message queues and semaphore services are absent. | Measure the first failing allocation in a compiler workload. Test two processes sharing a segment and a semaphore. |
| Sockets and devices | No socket family, local socket pairs, general device drivers or network stack. PTYs and uinter0 implement selected operations. | Start with socketpair and select. An X client also needs a functioning X server and the separate Macintosh communications path. |

The [CommandShell replay](AUX-Handover.md#commandshell-lifetime)
checks both child statuses and shell continuity. The signal routes
are partial. See [PTY limits](AUX311.md#pseudo-terminal-limits).

### Missing syscall slots

Snapshot from the Q800 disk on 2026-12-21. Each number is an installed
slot without a runtime case. Some names are kernel entry points, some
slots are aliases and some network entries point to `netdown` on this
kernel. Check the guest wrapper and reference behaviour before adding a
handler. This list excludes missing behaviour inside the 64 routed slots,
including signal delivery, nonblocking pipe writes and timed select.

| Area | Count | Slot and name |
|---|---:|---|
| Signals, process groups and waiting | 7 | `29 pause`, `132 sigpause`, `133 sigstack`, `147 setpgid`, `148 getcterm`, `149 sigpending`, `151 waitpid` |
| Clocks, alarms and accounting | 10 | `25 stime`, `27 alarm`, `43 times`, `44 profil`, `51 sysacct`, `134 getitimer`, `135 setitimer`, `137 _settimeofday`, `138 adjtime`, `169 settimeofday` |
| Names, metadata and permissions | 6 | `14 mknod`, `18 ostat`, `28 ofstat`, `160 chnod`, `164 fsetxinfo`, `165 setxinfo` |
| File data, locking and async I/O | 12 | `36 sync`, `45 lock`, `56 locking`, `105 flock`, `106 readv`, `114 truncate`, `115 ftruncate`, `116 fsync`, `153 asioread`, `154 asiowrite`, `155 asiowait`, `170 fexpand` |
| Filesystems and mounts | 6 | `22 unmount`, `61 chroot`, `117 statfs`, `118 fstatfs`, `141 mount`, `142 umount` |
| User and group identity | 5 | `23 setuid`, `46 setgid`, `88 setregid`, `89 setreuid`, `103 setgroups` |
| IPC and semaphores | 4 | `49 msgsys`, `53 semsys`, `156 sema_acq`, `157 sema_rel` |
| Sockets | 17 | `70 accept`, `71 bind`, `72 connect`, `75 getpeername`, `76 getsockname`, `77 getsockopt`, `78 listen`, `79 recv`, `80 recvfrom`, `81 recvmsg`, `83 send`, `84 sendmsg`, `85 sendto`, `90 setsockopt`, `91 shutdown`, `92 socket`, `93 socketpair` |
| Host identity and AppleTalk | 4 | `86 sethostid`, `87 sethostname`, `101 setdomainname`, `167 atp_control` |
| Memory and hardware | 5 | `55 phys`, `66 sysslotmanager`, `67 swapmmumode`, `158 _memlock`, `159 _memunlock` |
| Process control and system services | 8 | `26 ptrace`, `34 nice`, `38 sysm68k`, `50 sysm68k`, `64 reboot`, `65 powerdown`, `152 fidop`, `161 csop` |

To refresh, use the [coverage inventory](../../tools/macdecode/aux_coverage.py)
from the project root. Set `disk` to the local raw image. This reads
the installed kernel and header and compares them with the runtime cases.

```bash
PYTHONPATH=tools/macdecode python3 -B - "$disk" <<'PY'
import sys
import aux_coverage as coverage

with open(sys.argv[1], 'rb') as image:
    files = dict(coverage.read_files(image, ['unix', 'usr/include/syscall.h']))
header = files['usr/include/syscall.h'].decode('latin1')
routes = coverage.routes()
slots = {n: name for n, name, _, _ in coverage.syscalls(files['unix'], header) if n != 54}
missing = [(n, name) for n, name in slots.items() if f'SYS/{n}' not in routes]
print(len(missing), 'missing of', len(slots))
for n, name in missing:
    print(n, name)
PY
```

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
| Startup environment | getdomainname (#100) reads the mounted domain or returns none. The private replay omits /etc/passwd, .aux_prefs and the System file. Trace #100 output and compare home, preferences and System discovery with a clean test account if behavior diverges. Keep real account data out of fixtures. |
| Low memory and UI ownership | tLOW is private. Fork snapshots guest RAM and leaves the Mac owner with the parent. For H2, trace timer and event callbacks into COFF. Switch to Finder and back during a busy UNIX task and verify A5, heap, event delivery and cleanup. Test fork and exec from an attached process before supporting hybrid children. |
| Timers and events | AUX_ATTACHTIMER refreshes ticks at CPU run boundaries. BEGINAPPLICATION supplies a private suspend notification. OSDispatch 0013/0011 round-trip a UNIX PID. The archive identifies Mac PID lookup and a foreground request. Foreground switching and keyboard delivery work. Verify timer callbacks, suspend/resume and masks against QEMU. |
| CommandShell startup | TRAP #15 setregid (#88) at 100003a2 returns ENOSYS before MaxApplZone. The three A08B initialization calls pass. The menu bar is installed. STR 1003 and the defaults terminal work. The PTY prompt works. Exit and Command-N passed. See [job cleanup](AUX-Handover.md#background-jobs-and-vi). |
| Hybrid process lifetime | One background job per automation session uses a default Mac partition. Check the requested layer size, SIZE handling, multiple jobs, foreground switching and exec before sharing this path with Terminal. |
| QuickDraw globals | InitGraf copies values once. The reserved bytes and framebuffer pointer stay zero in COFF. InitWindows exposes a snapshot of WMgrPort at 8100. Verify live fields and region handles before drawing. Check A86E register side effects and callbacks. |
| Manager startup | Only private suspend-event flushing, cursor state and nil InitDialogs callbacks are modeled. Verify foreground menus and input as soon as a window appears. |
| Trap patches | MenuKey and RecoverHandle replacements are private to the COFF CPU. Command-N uses the original MenuKey route. Verify RecoverHandle chaining. Trace cleanup and verify restore when canceling and repeating cmdo. |
| Syscall 136 | cmdo uses TRAP #15 at 47f0677a after installing MenuKey. QEMU returned zero. Executor reports ENOSYS. The kernel table names it _gettimeofday. Compare its output before relying on time values. |
| Custom controls | CDEF 258 draws through the UNIX CPU. CDEF 257 draws, tests and tracks flat popups. Check More options and other custom action callbacks. Compare mouse Cancel with Q800. Test nested updates and arbitrary definition lifetimes. |
| Toolbox memory | The outer 64 KiB alias window now coexists with one guest parsing zone. Master pointers are fixed. Check pressure, compaction, zone disposal, handle reuse and nested color handles before relying on them. Check Finder survives a failed allocation. |
| Working directories | The observed /mac/bin failure is correct on Apple. Default root open and lookup now work. Verify close, relative names, other directories, async completion and ioCmdAddr before file selection or F1. |
| Resource forks | CurApRefNum 2 names a private copy from the v1 % companion. The Q800 trace proves a nonzero refnum only. Commando CODE resources load from AppleSingle. Check lookup order, casing, repeated resource identity, missing forks, OpenRFPerm fallback and close. Both grep and ls now load. |
| Nested application | The second InitGraf has a distinct thePort slot. OpenPort uses guest copies of rectangular regions. Verify ClosePort, nonrectangular clipping and drawing before relying on live ports. Scrap is empty, cursor changes private and trap probes limited to startup. The menu snapshot currently accepts empty bars only. Test restoration of A5, stack, zone and patches on exit. |
| Dialog and TextEdit | Help and preview redraw via user-item callbacks. Keyboard editing passed for grep. Check text selection and disposal. Compare TEActivate and zero-sleep polling with the Q800. Track typed input through the foreground process and verify that no events leak back to Finder. |
| Environment | Only the A/UX bit of HWCfgFlags is set. SysEnvirons reflects Executor. Volume probes supply minimal private root metadata. Verify other bits, directories and volume fields when used. |
| Launch path | Terminal and aux-exec both run hybrids. The optional private image includes 26 definitions. Test Finder document associations and an already busy shell next. |

### UNIX services and provisioning

| Open difference | When to revisit and what to verify |
|---|---|
| ExitToShell | The measured SIGTERM handler never returns. Check ignored and default dispositions separately from SIGINT and SIGCLD. |
| Console and job control | /dev/console writes to the session output. Console reads remain unsupported. Terminal Control-C currently replaces the shell. CommandShell passed the foreground pipeline and exit replay. Background job cleanup passed for a shell loop. Test a background reader next. |
| Process and file semantics | See [runtime limits](AUX311.md#implementation). Test children surviving parent exit, descriptor sharing, metadata, permissions and IPC as real programs need them. The mounted cc and make replays passed. AUXTREE2 omits file times, so a saved edit can be missed after remount. Use `make -a` to force the rebuild. The [native GCC bootstrap](AUX311.md#gcc-bootstrap-on-ext2) passed on ext2. |
| Media and persistence | P1/P2 still need pinned original media, a clean 3.1.1 install and comparison with the fixed-layout UFS reader. At F1, verify links, resource companions, case and permissions survive remount. Closing Terminal currently loses UNIX changes. |
| X11 | Before claiming MacX works, resolve [Communications Toolbox discovery](../cpu/AUX311.md) separately from UNIX sockets. Verify a listener, xdpyinfo and an original X client. |

The [ROM port and MachTen experiments](../cpu/AUX311.md) remain optional
references. Reopen them only for a question the Q800 cannot settle.
