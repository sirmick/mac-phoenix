# A/UX 3.1.1 on Executor — next milestones

Handoff, 2026-12-19. Work on `wash/aux311` in
`~/src/mac-phoenix-wt/aux311`. The last working Terminal commit is
`5630df8bf`. [Builds, tests, runtime limits](AUX311.md) and
[reference machine and historical ROM work](../cpu/AUX311.md).

## Decision and first action

The next visible goal is **Apple's original Commando dialog for ls** on
stock Finder, followed by the real command running in Terminal. Build the
smallest hybrid bridge that the binaries demonstrate they need. Keep native
Qt and browser WASM together. Use ordinary document associations for COFF
and scripts. No custom Finder, new Commando interpreter or Apple kernel
port is required to start. Persistent volume format is still undecided.

**Start here after compaction.** Get a repeatable native failure and a
QEMU success trace for the *same* `/mac/bin/cmdo ls`. Add an opt-in hybrid
fixture set to [extract.py](../../tools/aux311/extract.py) and a replay
alongside [desktop_aux.sh](../../executor/tests/desktop_aux.sh). The
existing 25-file shell extraction and Terminal disk must still work.
Use a disposable copy of the working reference. Do not alter the running
demo or depend on a fresh install for this experiment.

## H1 — Pin and trace hybrid startup

* Import /mac/bin/cmdo, /mac/bin/%cmdo, /mac/bin/Commando,
  /mac/lib/cmdo/l/ls, /bin/ls, /bin/sh, /shlib/libc1_s and
  /shlib/libmac1_s. Include CommandShell and %CommandShell as a second
  consumer. Keep original paths. The Terminal packager currently reads
  only its fixed PROGRAMS list. Use session aux-load and aux-exec for the
  first trials. aux-exec separates argv entries with newlines.
* Observed on Qt: cmdo, cmdo24 and CommandShell loaded, looked for System
  files and their % companions, then exited 1 at /dev/uinter0. With
  temporary regular files standing in for /dev/uinter0 and /dev/console,
  the two 32-bit programs issued ioctl 0x20005100 on fd 3 and rejected
  the missing driver version. Those files were diagnostic only.
  `/usr/include/sys/uinter.h` identifies UI_GETVERSION. The diagnostic
  says Toolbox version 5. Measure the real return and subsequent calls
  before implementing them. Also log earlier tolerated failures, including
  syscall 100, /etc/passwd and the System file searches.
* Run the real cmdo in QEMU from a CommandShell session with the Mac
  environment up. Capture open, ioctl, mapped addresses, first A-line
  trap, first resource open and completion. Filter by process/address
  space. Compare TRAP #0 stack and TRAP #15 register arguments, D0/D1,
  carry and output bytes, normalising addresses and process IDs. Reuse
  [the debugger setup](../cpu/AUX311.md#repeat-the-measurement) and
  [disk tracer](../../tools/aux311/disk_trace.py) as examples of GDB
  attachment and observers. Its disk breakpoints are unrelated to UI.
* **Pass** when one command reproduces the Executor failure and the
  reference establishes the first material divergence. Record exact
  inputs, tool versions, required library paths and checksums.

## H2 — One hybrid process, one working Toolbox call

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

* Trace how cmdo obtains its MPST/MPS resource file and the script.
  Supply only accessed resources first. Compare ls options, help, file
  selection, command preview, Cancel, execution, stdout and exit status.
  Test grep as a second definition. Check command execution separately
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
