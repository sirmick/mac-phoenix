# Executor storage roadmap

Architecture decisions and implementation plan, 17 December 2026. Start with **S0 and S1 on native Executor**.
The existing sideload path remains the default until the compatibility
and recovery checks below pass.

## When to pause and ask Mick

Keep the first experiment narrow. Can native Executor run Finder directly
from a disposable, writable 7.6.1 image while preserving the existing
System resource behaviour?

Pause the affected work and ask Mick **before** expanding scope if:

- Direct boot appears to require rewriting the Resource Manager, changing
  the resource selection policy, or bypassing normal extension startup.
- The design starts to need a second writable filesystem, a runtime
  union, per-application storage exceptions or a new synchronization service.
- A workaround would mask a compatibility regression, weaken durability,
  risk existing saves or make rollback uncertain.
- Measurements undermine the design, or repeated fixes move the failure
  around without narrowing its cause.

These are examples. Escalate other material increases in complexity early.
Keep the last working path and save the smallest reproducer. Tell Mick
what failed, how it differs from the reference, the simplest fallback,
the cost and risks of continuing, and which option you recommend. Wait
for his decision before pursuing the larger change. Routine fixes and
independent checks can continue.

## Goal

One writable Macintosh HD per machine, including the running System Folder.
An application disk, a boot disk and a user's documents all use the same
disk interface. The browser runs the same WASM in two modes.

| Mode | Immutable images | Authority for saved changes |
| --- | --- | --- |
| Browser only | Static HTTP hosting with byte ranges, or imported local images | Browser storage, with explicit export and restore |
| Go backed | The server's library | Go server, with acknowledged commits |
| Native desktop | Local images | Local overlay files |

Choose the mode explicitly. A server outage must never silently start a
different local Mac. A static deployment must work without any Go APIs.
Full offline operation requires the runtime and all needed disk bytes to
be local. Guest TCP networking can remain an optional relay.

## Architecture

```text
Mac applications and Finder
  Executor Toolbox, Resource Manager, File Manager
    HFS or HFS+
      image_io::File
        4 KiB copy-on-write overlay  -> persistent commit store
          immutable raw or CHD reader
            cached random-access bytes from file, browser or HTTP
```

Keep both [HFS and HFS+](HFSPlus.md). Implement compression once below
them. Keep raw images importable and exportable. Use the existing
[image I/O interface](../../executor/core/romlib/hfs/image_io.h) and
[overlay format](../../executor/host/overlay.h) as starting points.
Keep LocalVolume for explicit host shares. Host config, logs and printer
settings remain private to the runtime. A scratch MEMFS is fine.

**Preserve Executor's boot semantics.** It constructs the Mac environment
and runs Finder. The storage change does not run Apple's ROM boot sequence.
The [sideloader](../../executor/frontends/phoenix/hfs_sideload.cpp) copies
selected files to AppleDouble today. Preserve the separate
[resource policy](../../executor/core/res/resource-policy.txt), resource
map order, code substitutions, decompression, heap placement, package
installation, component registration and extension policy. Never patch
the base System file to bake in Executor's replacement resources.

## S0 · Record the reference

- Use fresh copies of the same provisioned raw 7.6.1 and 8.6 boot images
  for both paths. Record image hashes, build, CPU, RAM and display mode.
- Capture startup at System resource initialization, after extensions,
  and at Finder idle. Compare resource type, ID, origin, size and stable
  payloads before relocation. Record resource map order, installed packages,
  components, selected Gestalt responses and trap owners. Normalize volatile
  addresses, volume references and times. Compare Finder screenshots and
  probe results using the [existing differential harness](DiffTest.md).
- Use the current Executor path as the regression reference. Resolve
  discrepancies against the Quadra or G3 where applicable. Retain the
  [curated application baseline](CuratedQA.md), including its failures.

## S1 · Prove direct System selection

First change only the native path behind an experimental switch. Use a
throwaway writable raw HFS image, no compression and no new network code.

1. Split host configuration from guest startup in
   [session preparation](../../executor/host/session.cpp) and
   [the host adapter](../../executor/frontends/phoenix/executor_host.cpp).
   Skip System extraction and default System creation in direct mode.
   Explicitly disable implicit host mounts. An empty root list in
   [MountLocalVolumes](../../executor/core/romlib/file/localvolume/localvolume.cpp)
   currently falls back to host drives or the host root.
2. [File initialization](../../executor/core/romlib/file/fileMisc.cpp)
   already mounts images before InitSystemFolder. Identify the selected
   image's mounted volume and blessed folder ID, validate System and Finder,
   open the working directory and set BootDrive. Launch Finder from the
   guest volume. Keep the existing [Resource Manager entry](../../executor/core/romlib/res/resInit.cpp).
   Report missing or ambiguous boot targets explicitly.
3. Confirm exactly one startup disk, correct FindFolder results, no
   executor disk, no host System copy and no unrequested Host share.
   Save a SimpleText document and a preference, shut down, restart,
   reopen and check content. Check HFS consistency and compare S0 traces.

**Gate:** 7.6.1 on 68k first, then 8.6 with PowerPC. Explain every
material difference before changing persistence. If blocked, retain the
reproducer and sideload path. Compression can be evaluated independently.

### Native experiment · 17 December 2026

The desktop accepts `--direct-system` with an explicit `--system IMAGE`
and `--data DIR`. Use a disposable raw HFS copy. The experiment isolates
settings and XOVL files under `DIR/direct-system`. Omit the switch to return
to sideload. Capture stderr for direct mode. It bypasses the asynchronous
Qt Log view so startup failures reach the terminal before exit.
Start Finder, then open applications inside the Mac. See S2 below for
System Folder additions on direct boot. Nothing has been migrated.
The browser also has an opt-in path below. The MacPhoenix child still
uses sideload.

Run the [paired desktop check](../../executor/tests/desktop_storage.py)
from the repository root. It retains the copies, screenshots and logs
under a new private directory on each run.

```sh
cmake --build build --target executor-desktop -j4
python3 executor/tests/desktop_storage.py build/executor-desktop \
    ~/storage/web-library private/storage
```

The test uses 128 MiB, 800×600 at 1×, 8-bit 7.6.1 on MAME 68k and
32-bit 8.6 with PowerPC preferred. It prints SHA-256 for the build and
fixtures. Set `EXECUTOR_BOOT_TRACE=1` and request `--request boot-info`
for individual runs. The trace records System-map loads before dispatch
(type in hex, signed ID, source, length and FNV-1a fingerprint).
It compares map order, package occupancy, three trap patch flags, extension
and component logs, and Gestalt sysv/proc/cput. Finder event timing varies.

| Observed | 7.6.1 | 8.6 |
| --- | --- | --- |
| Shared System resource keys with matching source, size and fingerprint | 154 | 192 |
| Additional loads | CDEF 0 in sideload | None |
| Direct BootDrive folder and FindFolder System ID | 18 | 18 |
| Direct mounted volumes | Macintosh HD | Macintosh HD |

The 7.6.1 reference had a hidden executor window. Its extra builtin CDEF 0
load occurred after extensions. The direct desktop lacks that volume.
All other observed resource keys matched, including decompressor payloads.
The test reads a marker in Preferences after restarting the process.
Both base images remained byte-identical and no host System Folder appeared.
A separate run mounted Utilities first and still selected the correct
startup folder. The idle trace runs on Finder's own event call because
Folder Actions can receive the first automation request on 8.6.

Separately, SimpleText saved a document called `proof` with `hello mick`
and reopened it via File > Open after a fresh desktop process on each OS.
7.6.1 has SimpleText at the root, 8.6 in Applications. Independent checks
on copies with committed overlay blocks applied found the blessing intact,
matching bitmap and free-block counts, and readable catalogs and document
data via hfsutils. These checks do not constitute a full filesystem audit.

### S1 acceptance checks · 17 December 2026

The paired test now records OS and Toolbox trap slots changed during
each INIT and AINI. Both paths produced the same sequence by extension
and ID, including repeated patches to the same slot. 7.6.1 had 66 changes
across 56 slots, 8.6 had 29 across 25. This identifies the initializer
during which each change occurred. It does not trace later runtime patches.

**ROM comparison.** Used the committed [differential probes](DiffTest.md)
and hash-matched ROM references. No live ROM run or expected-list changes.
For each mode use fresh boot and probe images. Create a disposable 8 MiB
HFS disk named Host with hfsutils, install the MacBinary with `hcopy -m`,
mount with `--disk`, and launch with the desktop `--request "launch Host:NAME"`.
This exercises HFS without exposing a host directory. After desktop flush,
read the output from a copy with committed XOVL blocks applied. Verify
`DONE 0` before comparing.

- 7.6.1, `mman68k.bin` as `mman68k`. Both `mman.txt` outputs matched
  the Quadra 650 7.6.1 reference exactly after line-ending normalization
  and removal of the reference header.
- 8.6 with PowerPC preferred, `sysPPC.bin` as `MacPhoenixSuite` (the
  runner's name is observable in the process results). Compared `sys.txt`
  with `sys-g3-8.6.txt` via `tools/difftest/run.py`'s compare function.
  Direct had 367 reference lines, 59 expected differences, zero unexpected,
  missing or extra. Sideload returned −43 for `folder.prnt` and lacked
  its name. Direct resolved PrintMonitor Documents as on the G3.

**Finder checks.** On 7.6.1, change the Macintosh HD window to View >
by Name, then use Special > Shut Down. On 8.6, uncheck Edit > Preferences >
Spring-loaded folders, close Preferences, and try Special > Shut Down.
In separate paired runs drag the startup disk into the middle of the
desktop, create a desktop folder named saves and repeat the exit sequence.
Start a new process with the same image path and data directory.

- Direct retained the list view on 7.6.1 and the unchecked preference on
  8.6. Both modes on both systems restored the new folder and placed the
  startup disk back at the right edge. Exact icon position did not persist.
- 7.6.1 reached Quit All and ShutDwnPower with exit status 0. Finder still
  warned about an improper shutdown on next boot in both modes.
- 8.6 Finder returned −1708 on Shut Down in both modes. Dismiss the alert
  and close the desktop window to flush. Successful persistence on 8.6
  was verified through that path only.

**Decision.** Keep direct boot experimental. No storage-specific regression
was identified in these checks. Clean shutdown remains open before promotion.
Investigate the shared Apple event and shutdown paths separately with approval.
Keep the warnings visible and retain sideload as the default.

## S2 · Complete the volume model

- Generate a small blessed HFS image from Executor's built-in System and
  Browser for the no-Apple-software case. Keep embedded resources used by
  the substitution policy available even when Apple's System is selected.
- Size boot images for writable use, including space for additions and
  normal guest writes. Compression does not increase guest free space.
  Verify desktop, WASM and MacPhoenix child startup. Keep boot disks fixed.

### Decision · disk-aware Extensions Manager

Use ordinary HFS operations on the boot overlay. No runtime union filesystem
and no prebuilt System for each combination of application disks. Provision
a minimal tested System per version plus [System Folder additions](Disks.md#system-folder-additions)
on the software disks. Retain the existing resource policy.

1. Provisioning emits a versioned manifest per disk with stable package
   and file identities, destination, both fork hashes, Finder metadata,
   OS and machine compatibility, dependencies, activation class and
   restart requirements. Identify the actual available CPU and execution
   preference separately. A PowerPC machine can run 68k code.
2. Default to Automatic. Combine base requirements, selected disks,
   machine profile and user choices. Keep the existing compatibility
   exclusions authoritative. Resolve shared requirements once. Select
   versions by tested rules, never by mount order. Flag unresolved
   conflicts before changing the active set. Store named sets as
   configuration, not copies of a disk.
3. Reconcile after the boot volume is available and before affected
   resources, fonts or INITs load. Install missing managed files once.
   Use the File Manager's catalog moves between active and disabled
   folders. Extend [the existing sorter](../../executor/core/romlib/extensions.cpp)
   so a later policy pass cannot undo profile decisions. Keep files
   needed by *any* active package. Preserve the existing component-only
   QuickTime route, which also searches disabled folders.
4. Track installed versions and ownership in a small machine-local
   receipt on the boot disk. Disable unneeded managed
   startup code at next boot. Never auto-delete. Retain passive support
   files and fonts by default. Seed preferences only if absent. Preserve
   user modifications and unmanaged files. Do not unload live code on
   eject. Allow safe live additions and mark the rest pending restart.
5. Make an unchanged install a no-op. Preflight free space, stage each
   file separately and retry missing files after interruption. Test interrupted
   installs, manual overrides, duplicate names, shared dependencies,
   disk removal, different mount orders, 68k/PPC switches, Photoshop
   support files, Works with OLE, and a restart with no new writes.

The December catalog had 394 distinct addition paths on 7.6.1 and 620 on
8.6, with 7 and 12 conflicting paths respectively by fork contents.
These include Claris XTND and Microsoft OLE. Only a subset is startup
code. The first milestone needs a resolver and receipts. A graphical
profile editor and interoperability with Apple's manager can come later.

### S2 provisioning and read-only preflight · 17 December 2026

Run `make_library.py` with `--manifests DIR` to inventory the final
application images, including the effect of alias removal. For existing
library images, the following example leaves the library unchanged.

```sh
work=$(mktemp -d)
library="$HOME/storage/web-library"
python3 tools/web/additions_manifest.py "$work" "$library"/*.img
python3 tools/web/make_boot_disk.py "$HOME/storage/images/8.6.img" "$work/boot.img" \
    --label 'Macintosh HD' --keep Applications:SimpleText --reserve-mib 80
python3 tools/web/plan_additions.py "$work/boot.img" "$work/productivity.img.additions.json"
python3 tests/test_system_additions.py
```

For the 7.6.1 cut use `--keep 'System Folder:Extensions:QuickTime™'`.
The reserve is optional and defaults to zero. 80 MiB is a test setting.
Both enlarged images passed the S1 paired boot and restart checks.

Manifest v1 treats each disk stem as a package and each relative path as
a destination. It records SHA-256 and length for each fork, type, creator,
flags, activation and restart needs. Current packages use the disk's
System list and have no extra CPU, preference or dependency constraints.
The planner checks the existing startup policy, accepts repeated
`--disable PACKAGE`, and separates `--cpu` from `--prefer` (68k or ppc).
Use `--json` for per-file owners, preserved paths and conflicts.
Exit 1 indicates a conflict or space shortfall, 2 an invalid input.
It reads a fresh raw HFS base, ignores overlays and uses Unicode case folding
as an approximation of HFS name comparison. The installer below uses
the live catalogs and File Manager instead of loading the planner output.

| All compatible December disks | 7.6.1 | 8.6 |
| --- | ---: | ---: |
| Resolved new files | 385 | 607 |
| Existing files preserved | 2 | 1 |
| Conflicting paths | 7 | 12 |
| Resolved fork allocation in bytes | 37,410,816 | 53,770,240 |
| Free bytes on enlarged boot disk | 86,530,048 | 89,143,296 |

Space estimates round each fork to allocation blocks. They exclude
unresolved versions, catalog growth, receipt storage and guest writes.
Reversing disk order yielded identical plans. Productivity alone needs
19,433,472 bytes on the enlarged images. Productivity and Creative 8
disagree on the Microsoft OLE Extension. No winner has been selected.

### Native direct boot · Toolbox installation

The [installer](../../executor/host/additions.cpp) runs once between
InitUtil and InitResources. Supply the usual library records beside
both boot and software images so the desktop knows which disks support
the selected System. Use an enlarged boot image. For example, after
the 8.6 provisioning commands above:

```sh
cp "$library/boot-8.6.img.json" "$work/boot.img.json"
build/executor-desktop --data "$work/machine" --direct-system \
    --system "$work/boot.img" --ppc --disk "$library/productivity.img"
```

The installer walks the mounted System Folder Additions folders and
applies the same startup exclusions as sideload. For duplicate destinations
it compares Finder type, creator, flags and both forks before copying.
It checks free allocation blocks for missing files. Ordinary File Manager
calls create the directories and stream the forks in 32 KiB chunks.
Each copy gets its Finder metadata and dates before HRename gives it the
final name. Existing files, including edited preferences, stay in place.
The overlay format, commit behavior and browser code are unchanged.

Only installed INITs need ownership tracking for automatic disable.
Preferences:Executor Extension IDs contains their big-endian catalog IDs.
At the next boot the existing sorter moves unneeded INITs to Extensions
(Disabled) and restores them when required, subject to the allow list.
The current curated disks supply one such INIT, Microsoft OLE Extension.
An installed INIT whose forks differ from the requested version stops
startup for review. Existing passive files are never upgraded automatically.

**Recovery is per file.** A failed install can leave completed files.
Fix the cause and boot again. The installer retries missing files and
recognizes its own incomplete scratch file by type and creator. An
interruption after writing metadata but before rename can leave a spare
temporary file. This does not guarantee recovery from HFS corruption.
The free-space check excludes directory and catalog growth.

Run the [desktop lifecycle test](../../executor/tests/desktop_additions.py)
with a private library containing the enlarged boot-7.6.1.img and
boot-8.6.img, productivity.img, creative.img, creative-8.img and all
five corresponding .img.json records.

```sh
python3 executor/tests/desktop_additions.py build/executor-desktop \
    private/storage/s2 private/storage/s2
```

- Both systems installed 168 Productivity files, copied zero on repeat,
  disabled OLE on removal and enabled it on return. Works 4.0b reached
  its startup dialog. The existing 7.6.1 shutdown alert can cover it.
- Creative installed 217 files. Photoshop 4 reached its workspace on
  7.6.1. Independent checks on the resulting HFS copies matched both fork
  hashes and Finder type/creator for all Productivity and Creative files.
- A forced process exit after about 3.4 MB of overlay writes left four
  completed files. Restart installed 164 more and all 168 verified.
  The small 7.6.1 image returned disk-full before installation. Both mount
  orders of Productivity and Creative 8 rejected conflicting OLE versions.

This experiment covers boot-time installs only. Named profiles, live
installation, built-in System image creation and MacPhoenix child startup
remain separate work. The S1 shutdown issues remain open.

### Browser direct boot with the Go server

Build `executor-web-page` and serve its directory through
[executor/server](Standalone.md). Append one of these queries to the page
URL, using the names from the server's library.

```text
?direct=1&disk=disks/boot-7.6.1.img&system=boot-7.6.1.img
?direct=1&disk=disks/boot-8.6.img&system=boot-8.6.img&ppc=1
```

Add `&disk=disks/productivity.img` for Works or
`&disk=disks/creative.img` for Photoshop. Use the enlarged images with
matching library records for these disks. A standard small cut can boot
Finder but has insufficient space for the full additions. Restart after
inserting or ejecting a disk to apply extension changes.

The Worker passes the same direct boot flag to the shared session. It
mounts no Host or executor volume. The /executor directory holds private
scratch configuration only. Direct mode skips the extracted volume's
restore, scan and upload. All disk overlay keys gain a `.direct` suffix,
including application disks. The Disks panel offers Revert for the whole
startup disk. Remove `direct=1` to return to the existing saves. There is
no automatic migration. Settings and the library are still shared.

This mode requires a range-served System image and the existing Go APIs.
A failed overlay restore stops startup. Loose MacBinary uploads still need
sideload. For a static host, see [browser-local mode](#browser-local-mode). On 7.6.1
the existing improper-shutdown alert may appear after reloading.

Run `ctest --test-dir build-wasm -R '^executor.web.direct$'` with both
curated boot images in EXECUTOR_WEB_LIBRARY. The Chromium test checks
Finder, BootDrive, a preference marker across reload, no legacy volume,
recovery after an HTTP 503 and isolation from sideload. For application
workflows use `M1_QUERY=direct=1` with `executor/tests/web/tab_m1.mjs`.
Works 4.0 and Photoshop 4 passed on 7.6.1 and 8.6 with enlarged images.
BBEdit Lite 4.1 on 8.6 saved a document, quit, reloaded the tab and
verified the original text after reopening the document.

## S3 · Make persistence independent of the image reader

Reuse the XOVL journal and existing commits where possible. Key mutable
state by machine, disk and logical base identity. Use a hash of the
uncompressed bytes for base identity and a separate representation ID for
the compressed file, byte cache and prefetch hints. Preserve existing
keys through an explicit migration. Never apply an overlay to a different
base or merge a user's writes into a shared CHD.

- Browser only: prototype OPFS in the worker with one writer per machine.
  Handle reload, a second tab, quota exhaustion, loss of persistent storage
  and export. Separate disposable caches from user data.
- Go backed: retain a single writer and versioned commits. Define when a
  flush becomes durable. Show pending writes until acknowledged. A failed
  upload or stale generation must leave recoverable data and a visible error.
- Test partial writes, truncated journals, failed commits, interrupted
  compaction and switching between raw and compressed versions of identical
  bytes. Journal recovery alone does not guarantee guest filesystem consistency.

## S4 · Run from a static host

### Browser-local mode

Open `index.html?local=1` to choose a startup disk or import a raw HFS
image. To boot straight from the catalog, use
`index.html?local=1&system=boot-8.6.img&ppc=1`. This mode always uses
direct HFS boot. The same WASM build still supports the default Go path
and `?direct=1` with server persistence. Choosing local mode is explicit.
A failed Go connection never changes the save location.

Build a static directory from the repository root. Choose a **private**
output directory. The second command copies the listed software images
there. Only serve images you intend to make available to that audience.

```sh
site=private/executor-site
lib=private/storage/s2
bash tools/web/make_site.sh "$site" build-wasm
python3 tools/web/static_library.py "$site" "$lib/boot-8.6.img" "$lib/development.img"
```

Supply the same .img.json records used by the Go library. The catalog
builder writes library.json and immutable disks under their SHA-256.
When regenerating, previous disk directories remain available for old
bookmarks. Use a fresh directory to exclude previously offered images.
Use the enlarged S2 boot disks for installations. A site with no bundled
images can use an empty JSON array for library.json and import via Disks.

Serve the directory over HTTPS or localhost. The browser loads the page,
WASM, static catalog, settings schema and disk bytes. It skips the Go APIs,
server sessions, uploads, log collection, remote screenshots and network
relay. Screenshots download locally. A catalog entry with size and SHA-256
allows lazy byte ranges. Keep these image URLs immutable because a lazy
reader trusts the catalog digest. Uncataloged images and servers without
range support require a full download and checksum on the client.

**Save location.** One local Mac per origin. The worker holds a Web Lock
and opens each writable disk's [OPFS journal](../../executor/web/local.js)
by full base SHA-256. A second tab must wait for the first to close and
retry. Imported bases live separately in OPFS. Settings use localStorage.
IndexedDB stores disposable chunks. Changing host, port, browser profile
or protocol can make this storage inaccessible. An image with a different
digest gets a new overlay. Reusing identical bytes shares the same saves.

The worker appends changed 4 KiB blocks, flushes them before the XOVL
commit and flushes the commit. It ignores incomplete tails on reopen.
It can compact a large journal at mount using a replacement stream.
On a failed flush, keep the tab open. Free space to retry or download
the merged disk. This protects committed blocks, with no guarantee that
an interrupted guest filesystem operation is consistent.

Use **Disks → Download** for an independent backup, then **Add disk image**
to restore a copy. Revert clears the overlay. Eject keeps local data.
Browser storage can be evicted or cleared. Export before clearing site
data or changing origins. Static hosting alone does not provide offline
startup. Full-image import, hashing and export can require significant RAM.
The 7.6.1 guest may still report an improper shutdown after reload.

**Checks.** Run `ctest --test-dir build-wasm -R '^executor.web.local$'`
for the static range fixture, second writer, quota failure, torn commit,
compaction, export, revert, reimport and zero backend requests. With
`M1_QUERY=local=1`, the M1 harness also uses static HTTP. On Chromium,
7.6.1 and 8.6 both restored a file after reload. On 8.6, Microsoft Works
4.0 passed the document workflow and BBEdit Lite 4.1 verified the original
text after saving, quitting, reloading and reopening.

### Static hosting contract

Serve the page, worker, JS, WASM, settings schema, catalog, optional
prefetch manifests and immutable disk files over same-origin HTTPS.
Use application/wasm for the module. Compress JS and WASM for transfer.
Serve disk URLs byte-for-byte, without HTTP content encoding or automatic
transformation. Verify single byte ranges return 206 and the right
Content-Range through the deployed CDN. Publish sizes and identities in
the catalog. No custom range compression endpoint or X-Image-Id header
is required. Imports and writes stay local. Use origin-private storage
in a dedicated worker, one writer per machine. Clearly report a lack
of writable storage and provide export. A service worker is optional
for offline use. Test in a fresh browser without server state.

### Planning estimates, not acceptance results

At 50 Mbit/s and 20 ms RTT, budget 4–7 s for a cold 8.6 Finder with
a modest profile and 2–3 s warm on a desktop. The local WASM build is
8.1 MB at gzip level 6, the entire 8.6 CHD probe 15.9 MB. Downloading
both costs 3.84 s at line rate before processing. Assume 6–16 MB of
disk traffic, overlapping compilation, effective prefetching and
roughly 2 s for guest startup. Measure initial dependency installation
separately from a cold cache with the profile already installed.
Record bytes consumed by additions, requests, time to interactive
Finder and first successful save. Do not require a warm speedup.

## S5 · Optimize downloads, independently of S1–S4

- Keep the fresh-volume provisioning process. An audit of 12 curated HFS
  images found zero fragmented forks among 28,496 nonempty forks. Skip a
  separate defragmenter.
- Trace actual reads before speculative read-ahead. Generate optional
  JSON hints with ordered physical byte ranges for mount, Finder and
  application launches, keyed to the exact representation. Include the
  CHD map. Coalesce nearby ranges, cap speculation and ignore stale hints.
  Demand reads must work with no manifest.
- Compare raw images and CHD v5 with Zstd, 512-byte units and 32/128 KiB
  hunks, with hints on and off. A native probe reduced the 43.9 MB 8.6
  boot disk to 15.9 MB and the 253 MB Productivity disk to 92.6 MB at
  128 KiB. Plain independent Zstd chunks were within 0.3% by size.
- Decide on CHD after measuring cold and warm time to interactive Finder
  and first usable document, request count, transferred bytes, decode CPU,
  peak memory and compressed WASM size. Test loopback and the network
  profile in [the existing benchmarks](Standalone.md#start-up-costs).
  Prefer an existing reader if competitive. No custom container yet.

## S6 · Migrate and retire the old path

Export and back up existing System volumes and overlays. Import to a new
machine without modifying the source. Resolve conflicts between the
extracted System Folder and the mounted boot disk, preserve user documents,
forks and metadata, and check aliases. Verify rollback, reset semantics,
disk export and the complete curated matrix on both modes. Keep the old
reader until migration is verified. Only then remove the normal System
sideload, MEMFS manifest sync, object store and associated recovery paths.

### Retirement budget

Rough gross production source lines at this checkpoint, including comments.
Verify shared helpers and migration needs before removal.

| Candidate | Approximate lines |
| --- | ---: |
| Go volume manifests, object storage, bundles, history and collection | 578 |
| Go object and volume routes | 160 |
| Worker-side object cache, bundles and volume sync in sync.js | 320 |
| MEMFS scan, restore and save in worker.js | 110 |
| Separate image traversal and host copying in hfs_sideload.cpp, if superseded | 400–600 |

Keep the Go disk service, overlay persistence, claims and session ownership
for server mode. Keep migration tooling separate from normal startup.
The count excludes new code, vendored libraries and tests.
