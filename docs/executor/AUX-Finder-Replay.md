# Finder 7.0.1 (A/UX) replay, 2026-12-22

The Q800 exposed a UNIX desktop. Executor ran the same Finder on the
7.6.1 System in classic mode. Its first reproducible file operation
failure was dragging an item. All measurements used disposable media.

| Action | Apple A/UX 3.1.1 Q800 | Qt | Chromium single / pthread |
| --- | --- | --- | --- |
| Identify | Get Info on /:mac:sys:System Folder:Finder showed 7.0.1 (A/UX), 379,366 bytes. About showed System 7.0.1. CommandShell uname -a gave A/UX 3.1.1 SVR2 mc68040. | Matched [original resource fork](AUX-Finder.md) and FNDR/MACS | Both saved the identical Qt AppleDouble SHA-256 |
| Browse and create | / opened with 37 items, separate Macintosh HD. Opened tmp and the shell-created replay. Made box with Command-N. | Writable executor volume, replay made with Command-N | Both matched Qt |
| Rename and duplicate | Renamed seed, duplicated, moved copy into box. See shell checks below. | Two successive duplicates renamed box and again, each retained the 11-byte seed | Both verified the new and old paths and contents |
| Get Info | TextEditor document, six bytes used, /:tmp:replay:, Locked and Stationery Pad. No UNIX mode control here. | again Info showed one item, 11 bytes used | Both opened again Info |
| Switch apps | Apple menu CommandShell, quit back to Finder. TextEditor save seen by shell. | Calculator opened and Command-Q returned to Finder | Both verified foreground app in both directions |
| Drag to Trash | Original path disappeared. Left Trash unemptied. | Session stopped at OSDispatch $4. Same on folder-to-folder drag. | Both aborted in DispatcherTrap. All three seeds remained readable at their original paths |
| Restart | After safe shutdown and cold boot the windows and moved file survived | After drag failure, restart with same data, dismiss improper shutdown warning, open again and see seed. All three seeds still on disk. | Reload before drag restored all three seeds on both builds |

## Q800 procedure and cross-checks

Use the [Q800 command](../cpu/AUX311.md#repeat-the-measurement) with
QEMU 10.0.13, stock pram.img snapshot and a **writable disposable copy**
of original.raw. Use the matching Quadra 800 ROM, 128 MiB, 1152x870x8,
SCSI ID 0, no network. For input use a private QEMU monitor, with
`meta_l` as Command. The gray screen with a watch lasted tens of seconds
after A/UX Startup. Allow time for the desktop. For a boot without GDB
omit -S or issue cont. For the trace keep -S, use the private socket and
run from the disposable VM directory with REPO pointing to this tree.

```sh
timeout 150 gdb-multiarch -nx -q -batch -ex 'set architecture m68k' \
  -ex 'set endian big' -ex 'target remote gdb' \
  -x "$REPO/tools/aux311/finder_trace.gdb"
```

Finder's version helper for Gestalt `a/ux` returned **0x311**.
AUXDispatch selectors **39, 25, 38** with null arguments returned
**0, -1, 2** respectively. The observer reads D0 after each result is
popped. A separate boot gave the same values on the stack at return
PCs f950c6, f950e2 and f95100 with A5 fa3464. These are fixed addresses
for this fixture. A timeout on different media is inconclusive. No
selector semantics inferred from those numbers.

1. From CommandShell as root on a fresh snapshot, run `mkdir /tmp/replay`
   and stop if it exists. Run `cd /tmp/replay`, `echo hello > seed`,
   `chmod 640 seed`, `ls -li`. In Finder open tmp then replay. Select
   seed, Command-I, close, Return, type renamed, Return. Command-D,
   Command-N, name the folder box and drag renamed copy into it.
2. In the same shell run `ls -li . box` and `cat box/r*`. Renamed
   retained inode 167047 and 0640. The moved copy was 167049, 0644,
   root/bin and printed hello. Drag renamed to Trash. The shell listed
   only box and `cat renamed` could no longer open the file.
3. After Special → Shut Down and the safe power-off message, relaunch
   QEMU on that same disposable disk. Open box, duplicate renamed copy
   as again. In CommandShell `cd /tmp/replay/box`, `ls -li`, `cat *`
   showed 167049 and 169006, both six bytes and hello. Open renamed copy
   in TextEditor, prefix finder and save. The shell read finderhello
   from a new inode, 169007. These are observations on one installed
   image as root. Permission enforcement for another user remains open.

## Executor regression

Make [the private fixture](AUX-Finder.md#private-replay) once. For each
page build (EXECUTOR_AUX_THREADS OFF and ON) use the existing tab harness
with Playwright and Chromium. The upload and server data stay outside
the served page directory. Local Wash runs pinned the harness's loopback
port in a private copy. The default harness selects a free port.

```sh
node executor/tests/web/tab_finder.mjs "$page" "$private/aux701.img" --aux-finder
# Include folder and Trash drops on a fresh volume
node executor/tests/web/tab_finder.mjs "$page" "$private/aux701.img" --aux-finder --trash
```

The table above records the original failure. After the
[selector fix](AUX-Finder-Drag.md#executor-result-2026-12-26), the extended
replay passed all 28 checks on both Chromium builds, including both
drops, seed contents and fresh Finder input.

For Qt under Xvfb use the same fixture at 640×480 scale 1. Open executor,
create replay, put the ASCII bytes `finder test` in replay/seed on the
private executor volume, duplicate replay and name the copy box,
duplicate box as again. Drag again into box and double-click box.
Repeat on a fresh volume with Trash as the destination. Check the seed
under the moved folder and the two unchanged copies.

The separate UNIX integration gap remains. Executor has no advertised
`a/ux` version or Finder mount of the UNIX tree here. UNIX path sharing,
mode behavior and launching CommandShell from this Finder are blocked.
Calculator tests only classic app switching.

## UNIX startup

On December 26 the [Q800 observer](../../tools/aux311/finder_trace.gdb)
followed the same Finder A5 through the first space display after selectors
39 (effective UID), 25 (root volume reference) and 38 (home directory ID).
The selector names come from the installed aux.h. At the handler the
return PC precedes a four-byte parameter pointer and a two-byte selector.
The four-byte result was at entry SP + 10 on return.

| Selector | Finder return PC | Observed result |
|---|---|---|
| 41, filesystem type | f4e652 | 3 for directories 2, 737 and 706 on volume −1 |
| 45, folder synchronization | f5309a | 0 for directories 737 and 2 |
| 29, free bytes | f62b84 | 0x34353c00 on directory 2 |
| 31, used bytes | f62b96 | 0x1f644c00 on directory 2 |

The byte counts belong to this snapshot. The observer stops after 31.
A longer observation did not catch selector 27 before timeout.

In a separate Qt debugger experiment, answering Gestalt and returning
the observed values reached Finder's event loop. It then called 27
(trim the filesystem cache) with a null parameter. Assuming success for
27 and returning zero for 45 let it draw the desktop. Volume −1 was
Executor's startup disk. Its root and children were unrelated to UNIX
directory IDs. No simulated responses are installed in the product.

The next check is a read-only File Manager view of the mounted UNIX tree
with its own actual volume reference. Compare the root, tmp and a
shell-created file against CommandShell before enabling writes. Space
queries should agree with UNIX statfs on that same mount.
