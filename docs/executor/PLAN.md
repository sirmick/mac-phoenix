# Executor core in MacPhoenix

Goal: Executor's Toolbox, reimplemented in C++, running Apple's System
Folders and Finder (7.5.5 to 8.6) and its own, on MAME's CPU cores, in
three front ends: the desktop application, the tab with its server, and
mac-phoenix's `--backend executor` (executor/README.md).

Source: Executor 2000 (autc04/executor), MIT licence. Imported from
upstream commit `b2569eb1` into `src/executor/` (since 2026-11-06
`executor/`, the product's own directory: [executor/README.md](../../executor/README.md)).
The upstream checkout in `executor-upstream/` stays outside git as the
reference and differential oracle.

Longer direction (MAME cores with translated addressing, minicoro
processes, wasm, A/UX user-mode kernel): [DIRECTION.md](DIRECTION.md).

The [storage roadmap](Storage.md) starts with direct System volume selection
and covers browser-local and Go-backed persistence.

## The product's milestones

The project plan (`.wash/plan.toml`) records these. They are not the
core's M0–M4 and P ("The core's milestones", below), which came first.

| | What | State |
|---|---|---|
| M1 | First cut: AppleWorks, the development environments and games on 7.6.1 and 8.6 in a private browser site | done (2026-11-03; the audit: [M1.md](M1.md)) |
| P1 | Standalone: one Go binary, the server with the tab embedded, images only ([Standalone.md](Standalone.md)) | done (2026-11-07); the Python server and the tab's hosted mode (accounts, OPFS, sync) gone since 2026-11-02 |
| P2 | Executor as its own product: `executor/` at the top level, `host/` shared by the front ends, the Qt desktop application (AppImage, Windows zip) | done (2026-11-07) |
| M2 | QuickTime; Mac OS 9.0.4's Finder and the 9-only applications ([MacOS8-9.md](MacOS8-9.md), "9.0.4: what is open"); Apple's CarbonLib; C4 (UML to wasm) if needed; relay v2; AppleScript on 8.6; Navigation Services; the 8.6 Translation Manager (STRAGGLERS 71); the long tail of unimplemented 8.x calls | next; 9.0.4's survey and first fixes done |
| M3 | G4 (AltiVec) on mame-ppc | after M2 |

## Shape

```
executor-desktop             executor-web.wasm in a Worker      mac-phoenix parent (web UI, HTTP, WebRTC, bridge)
  (Qt, in-process)             (the tab; executor/server)          │ exec `mac-phoenix --ipc --backend executor` + SHM/socket
        │                             │                            ▼
        │                             │                       frontends/phoenix/executor_child.cpp
        └────────── host/ ────────────┘                       (frames -> SHM, control socket -> input hooks)
                      │                                            │
                      └─────────── frontends/phoenix: executor_host API, video, sound
                                        │
                     romlib (the Toolbox) on two facades:
                       syn68k facade on mame-68k, PowerCore facade on mame-ppc
```

The CPUs sit behind two facades so the Toolbox code compiles with
minimal edits:

* **syn68k facade** (`executor/core/cpu/syn68k_common.cpp`). Same header
  name and API as upstream's syn68k: `cpu_state`, `EM_Dn/EM_An`,
  `READ*/WRITE*`, `callback_install`, `trap_install_handler`,
  `interrupt_generate`, `CALL_EMULATOR`, `destroy_blocks`. Implemented on
  a `cpu::Core`, `mame-68k` (MAME's Musashi):
  * **Four 1GB windows** (`syn68k_public.h`), as upstream: guest RAM
    (with a 64KB tail), a pool for `syn68k_alloc_low` (stacks,
    framebuffer), the binary's data; the core's `GuestMemory` maps each.
    No `vm.mmap_min_addr`. Window backing is per host
    (`core/cpu/host/posix`, `host/wasm`).
  * **Callbacks** are 2-byte cells in a guest-visible callback page
    holding host op `$7101`; the core hands it to the facade, which runs
    the callback the cell belongs to and continues at the address it
    returns.
  * **Exceptions** (A-line traps, interrupts) go through real guest
    vectors, each pointing at a forwarding callback, as syn68k's did.
  * **Nested execution**: `CALL_EMULATOR` runs guest code until it
    returns into the exit cell (host op `$7100`, which stops the core's
    `run()`).
  * **Interrupts**: the core's interrupt line follows
    `cpu_state.interrupt_pending[]`, updated on the core's thread (after
    callbacks, and from `Host::attention()` when another thread raised a
    level).
  * UAE ran the facade until 2026-10-23, with identity addressing (guest
    RAM at host 0); see DIRECTION.md, D1 and W0.
* **PowerCore facade** (`cpu/PowerCore.cpp`). PowerCore has no licence
  and does not come across; Executor's code keeps its shape (registers in
  `PowerCoreState`, `execute()`, `syscall`, `handleInterrupt`) and it runs
  on MAME's PowerPC recompiler (`cpu::Core` "mame-ppc", a 750, translation
  off, native back-end), made at the first `executePPC()` over the 68k
  core's `GuestMemory`, so both CPUs see the same addresses with either
  68k layout. The registers move into the core around guest code and back
  for host code. Two PowerPC host ops (primary opcode 6) replace upstream's
  magic: `executePPC()` returns into an exit cell (upstream: LR =
  `0xFFFFFFFC`), and `builtinlibs`' InterfaceLib entry stubs hold the
  system-call op where upstream had `sc`. Process switches save
  `PowerCoreState` with the 68k context. Exceptions are skipped and logged
  (the vectors at 0 are low memory). Executor's PPC debugger stepping lands
  on block starts only (mame-ppc's `step()` runs a block).

Dropped from the import: syn68k, PowerCore, cxmon debugger, the
qt/x/sdl/sdl2/wayland front ends, LMDB (its CNID mapper was already
disabled), the bundled Browser app stays as a resource for now.

Memory-map vocabulary for M1: [MEMORY_MAP.md](MEMORY_MAP.md).

**M1 approach (decided 2026-10-07):** no ROM. Executor's C++ builds a
System memory area that looks identical to a real one — vectors,
lowmem, trap tables at `$400`/`$E00`, System heap holding Apple System
file resources, Process Manager heap, A5 worlds. Snapshots of real
7.5.5 boots (`POST /api/snapshot`, `tools/macdecode/macdecode.py`) are the
reference; nothing from them is copied in at runtime, and no Apple
boot or `ptch`/`lpch` code runs.

**Known incompatibility (test case):** WorldBuilder's *Demo World*
(world-builder.img, was games.img; 1987) corrupts its app heap between `LoadSeg` and its first
`MoreMasters`; Executor then hits a fatal heap error. Same on upstream
Executor/syn68k, so not the UAE facade. Likely direct heap/lowmem
pokes by a pre-32-bit-clean app; revisit with the M1 heap work.

**Decoder:** `tools/macdecode/macdecode.py SNAPSHOT [--serve]` decodes a
snapshot using multiversal (`executor/core/multiversal/defs/*.yaml`) as
its database: lowmem globals by multiversal name and type, zones
(including the Process Manager heap and app partitions, found by
scanning), resource maps, and trap names. `--serve` (port 8765) shows the
decode next to multiversal as HTML and reloads when a YAML file changes.
Multiversal stays untouched for now: what we learn goes in the overlay
`tools/macdecode/learned.yaml` (lowmem names/types and trap names, each
with a status: known, guess or placeholder), which the decoder layers
on top. Unnamed nonzero lowmem becomes placeholder entries for it. First
entry: `$2B6` is `ExpandMem` (multiversal calls it `AE_info`).

Origins: the decoder matches the System heap against the resources of
the boot disk's System Folder (hfsutils), so trap entries and heap
addresses say where their code came from — ROM, `System 'lpch' 31`,
`'ptch'`, `'scod'` (Process Manager), `'gpch'`, or an INIT by file.
On 7.5.5 at Finder idle: 595 entries in ROM, 350 of 464 patched entries
traced, 114 unknown. Linked patches are relocated and compacted by the
loader, so a masked match (address fields as wildcards) backs up the
exact one.

**Diff:** the Executor child takes snapshots too (at its event loop,
`/api/snapshot`), and `macdecode.py REF --diff CANDIDATE` (or
`--serve --diff`, page `/diff`) scores Executor's memory against a real
boot. Baseline, 7.5.5 Finder idle vs Executor's Browser idle: lowmem 76
same + 19 same shape of 247 (100 differ, 52 unset); System resources
loaded 9 of 78; trap tables at `$400`/`$E00` 5 of 1059; no Process
Manager heap (one 61 MB ApplZone instead).

**Next (agreed 2026-10-07):** Executor sideloads Apple's System file and
its C++ builds the memory a real boot leaves, step by step, each checked
with the diff: (1) System heap contents and lowmem setup from Apple's
System file, with a mapping file choosing Apple's 68k code or
Executor's C++ per code resource; (2) our own Process Manager in C++
with Apple's layout (PM heap up to BufPtr, SIZE-sized partitions, A5
world at the top, per-process lowmem swap); (3) trap tables at
`$400`/`$E00` once extensions need to patch.

**Step 1 started:** `tools/macdecode/sideload_system.py IMAGE DIR` puts
Apple's System file into an Executor data directory, and
`--executor-data DIR` (config `executor_data_dir`) points Executor at it.
Apple's 68k definition procedures would replace Executor's native stubs
(Apple's MBDF calls unimplemented `$A81E` and recursed into a crash), so
a resource policy (`executor/core/res/resource-policy.txt`, embedded;
`<data_dir>/resource-policy.txt` overrides) serves Executor's version of
listed System resources from `ROMlib_mgetres2`; the map stays Apple's.
Executor's Browser now runs on Apple's 7.5.5 System file; System
resources loaded 21 of 78 (was 9). The rest come from components we
don't have yet: Process Manager (`scod`, `proc`, `lstr`, `lmem`),
Script Manager (`itl0-2`, `KSWP`), `PACK` 6/14, `dcmp` 0. The
Process Manager's per-process lowmem list is `lmem` -16458 (see
MEMORY_MAP.md): the spec for our context switch.

**Step 2, slice 1 (one process, real layout):** `ROMlib_InitZones`
makes the region above the System heap the Process Manager heap
(`BufPtr` at its top; the boot stack sits above `BufPtr`). At launch,
`process_layout_partition` peeks the app's SIZE and CODE 0, allocates a
locked partition (preferred + 16K) at the top of the PM heap, and lays
out `ApplZone`, `ApplLimit`, the stack, the A5 world and `MemTop` inside
it as 7.5.5 does (MEMORY_MAP.md, *Application partitions*); the app's
resource map then opens inside its heap. Diff against the Finder-idle
reference: lowmem same shape 19 → 33, differs 100 → 87; zones now show
a PM heap holding `ApplZone:Browser`. Slices next: process records and
the `lmem` swap (2), per-process host stacks and switching (3).

**What Finder needs (trace):** `mac-phoenix --trace-atraps` (UAE) records
every A-trap call site as a routine: trap, dispatcher selector
(`tools/macdecode/dispatch.py`: multiversal + Universal Interfaces glue +
`learned.yaml`), component instance or driver + csCode, the enclosing
routine, and the resource holding the caller. `tools/macdecode/atraps.py`
and the web view's `/needs` page classify each routine: needed if code
Executor runs calls it (Finder, System defprocs not in the resource
policy, optionally extensions), then done / basilisk (host code in the
Basilisk II core) / todo; struck out if only Apple ROM/patch code,
hardware/boot or replaced System code calls it. Compressed resources are
decompressed with `rsrcfork` (venv at `~/.venvs/macdecode`). 7.5.5 to
Finder: 16 todo, 2 basilisk (`.Disk` status/control), 171 done.
The tracer also records every trap install (`trap_installs.tsv`: slot,
old/new address, installer and target resources), shown as each slot's
patch history on `/traps`. `/entrypoints` lists all 4098 known entry
points (traps, selectors, drivers, components) with checkbox filters;
the work list (needed, not in Executor) is 28. Hardware/boot/debug tags
live in `learned.yaml` (`tags:`) for review.

**Where it was left (2026-10-07):** snapshot API and a first reader (lowmem, heap
walk, trap classification) work; reference snapshot
`~/storage/snapshots/7.5.5-finder-idle`. Next: find the Process
Manager heap and partitions, tag System heap blocks with resource
type/ID, disassemble via Retro68 objdump, snapshot the Executor child,
then `diff-world`.

**M3 shape (decided 2026-10-08): extensions on our own trap tables.**

* **Trap tables.** Executor's C++ builds real tables at `$400`/`$E00`.
  Every entry is a 68k-callable address (a stub into the C++ trap), so
  `GetTrapAddress` returns something callable and a head or tail patch
  can jump to the old entry. Seeding comes first, then
  `trap_installs.tsv` from a real boot to check each patch history.
  Come-from patches that test ROM return addresses never fire. That is
  expected; they patch ROM bugs we don't have.
* **INITs from a whitelist** (`res/extension-policy.txt`, overridable by
  `<data_dir>/extension-policy.txt`, same style as the resource policy). Extensions and control panels load in
  the Start Manager's order, through our INIT loader (`INIT` resources,
  `ShowInitIcon`, `cdev` INITs). Files that aren't listed are skipped,
  so one bad INIT can't take the boot down. Apple's `ptch`/`lpch`/`gpch`
  code is still never run.
* **Component Manager: a C++ rewrite.** On 7.5.5 it isn't in the
  Quadra ROM. It's `System 'gpch' 667`, entered from the `$A82A` slot
  that `lpch` 31 installs, so it can't run as is without the
  linked-patch loader. Executor never had one (`$A82A` hits the fatal
  unimplemented-trap handler). The manager is a registry and
  dispatcher (`_ComponentDispatch` selectors: register/unregister,
  count/find/info, open/close, instance storage/A5/refcon/error,
  resource files, list seed, `CallComponent`), so it's written in C++.
  The components (`thng` + code from the System file, `thng` files,
  QuickTime, Easy Open) run as Apple's 68k code; `CallComponent` calls
  their entry points with a `ComponentParameters` block. Gestalt `'cpnt'`
  reports the 7.5.5 version. Until it lands, `$A82A` is a stub with no
  components (`CountComponents` 0, `FindNextComponent` 0,
  `OpenComponent` nil), so a stray call fails softly. On a real boot,
  Finder never calls `$A82A`. The callers are Script Manager `ptch` 27
  (text services), the System file's own components, and Easy Open,
  QuickTime, AppleScript, Color Picker, Speech Manager and Color SW Pro.
* **Whitelist order** (small and self-contained first): Color Picker →
  Speech Manager + MacinTalk 3 → AppleScript (+ Finder Scripting
  Extension) → QuickTime. Macintosh Easy Open ships its own `lpch` 31
  (linked patch code); it loads all the same (allowed 2026-11-03, the
  Translation Manager answering as on the Quadra).

### Apple's code or ours: the rule

Decided 2026-10-08, refined by the Drag Manager on 2026-10-13. Every
piece of the system software is either Apple's 68k code run as is, or
Executor's C++; the choice is made per piece, by three tests, and
recorded in the table below.

1. **Shape.** Apple's code runs as is when it is a self-contained
   resource: a `PACK`, a `proc` package, a definition procedure, a
   component, an INIT, a standalone pre-7.5 extension. Code that exists
   only as linked patch code (`lpch`/`gpch`) is ours: loading it means
   faking the ROM it binds to, and there is no linked-patch loader.
   When a patch is small glue around a resource (the Drag Manager's
   `gpch` 668: dispatcher, globals, trampolines), the glue is rewritten
   in C++ and the resource runs.
2. **Reach.** Apple's code runs as is when it reaches the rest of the
   system through public traps plus private selectors we can supply from
   what we own (a handful of OSDispatch and LayerDispatch calls so far,
   named in `tools/macdecode/learned.yaml` as guesses). It is ours when
   it depends on internal structure we keep differently: the Process
   Manager's context switch and process records, the Window Manager's
   layers and lists, the Memory and File Managers' records.
3. **Cost of being wrong.** The trace and diff tools (snapshots,
   `atraps.tsv`, macdecode) make a C++ rewrite cheap to check against a
   real boot, and a C++ piece is debuggable with host tools; Apple's 68k
   running against a non-Apple internal state is the expensive direction
   to debug. So a thin dispatcher on a hot path, or a piece whose private
   protocol we would have to reverse-engineer in full anyway, is ours.
   A piece whose private protocol is large and co-designed with a client
   we also run (the Drag Manager and Finder) is Apple's: the protocol
   comes for free.

**The seam** is the same every time: a trap-table entry we own, which
enters Apple's code through CallDetachedPackage (`$668`, the System's
routine in `sysroutines.cpp`) or the extension loader; the globals the
piece expects, built as the boot code leaves them (ExpandMem fields,
`AppPacks`, the trap tables at `$400`/`$E00`); and the private selectors
it calls, implemented in C++ with their names recorded as guesses. The
switches are `resource-policy.txt` (Apple's or Executor's version of a
System resource) and `extension-policy.txt` (which files run code at
startup).

**The inventory.** Apple's, run as is: Finder and its Finder extensions;
the Drag Manager (`proc` -16512..-16516, `drag.cpp`); the Help Manager
(`PACK` 14, `helppkg.cpp`); Standard File (`PACK` 3, `stdfilepkg.cpp`);
the Apple Event Manager (`PACK` 8, installed by AppleScript); the Shared
Library Manager (the System's `'AINI'` -32700 starts it); the INITs, cdevs and components the extension policy
lists (AppleScript, Finder Scripting, Speech Manager and MacinTalk, Color
Picker, Date & Time, General Controls, Find File, WindowShade, Mouse,
Apple Menu Options, Launcher); desk accessories; the balloon window's
WDEF 126; the System's `$668`/`$7B0` routines; and every data resource.
The other `PACK`s sit in `AppPacks` with Apple's header so code that
checks for them is satisfied, but only 3, 8 and 14 get their traps; SANE and
Binary-Decimal (ROM packs 4, 5, 7) are stand-ins. Ours: the Memory,
File, Resource, Device, Segment Loader, Scrap, Shutdown and Gestalt
managers; QuickDraw with Color QuickDraw, GWorlds, palettes and fonts;
the Window, Menu, Control, Dialog, List, TextEdit and Event managers with
Executor's definition procedures (see the policy file); the Process,
Layer and Thread Managers, Component Manager, Alias Manager, Script Manager and
International Utilities, Disk Init, Notification, Time and VBL, ADB,
Sound, MacTCP, printing (Executor's Standard File dialogs stay the
fallback without Apple's System file); and the fallbacks that only answer
without Apple's System file (Apple events, balloons). Stubbed: Text
Services, Dictionary, Collection, Translation, QuickTime, Display
Manager. Disabled by policy: Apple Guide,
Network Extension, AppleShare, File Sharing, Easy Open, PC Exchange.

Measured at the Finder on Apple's System file (2026-10-14, snapshot
`inventory-finder`): of the trap tables' live entries, 244 OS and 998
Toolbox traps go straight to C++, 12 and 25 to 68k code. Of those 37, the
packs 3, 8, 12 (Color Picker) and 14 are Apple's managers; the rest are
patches that end in our C++: the Shared Library Manager's on the File
Manager, `SetTrapAddress` and window creation, WindowShade's, Date &
Time's, the Speech Manager's on `SoundDispatch`, Finder's on `LoadSeg`,
`ExitToShell` and `SysError`. The Drag Manager is Apple's behind a C++
trap. Our C++ that Apple's System file shadows (Standard File dialogs,
balloons, most of the Apple Event Manager) still serves Executor's own
System; the private selectors above are the only C++ reached from
Apple's code alone.

**For a new piece**, in this order: find where its code lives
(`tools/macdecode` resources section of a real-boot snapshot, and the
trap table entry); list the traps and dispatcher selectors it uses and
check each against the yaml definitions; trace it on the ROM machine
(`--trace-atraps`, a snapshot, diff `atraps.tsv`) for the dynamic
picture; then decide by the three tests and add a row to the table.

| Piece | Decision | Why |
|---|---|---|
| Component Manager | C++ (M3) | `gpch` 667; dispatcher |
| Shared Library Manager | Apple's (done 2026-10-14) | ASLM 1.2: the System's `'AINI'` -32700 (ASLM Loader) starts the extension, whose `.SLM` driver runs its tasks at `accRun`; its protocol with the client glue in every application is private, so only Apple's will do. Needed: an `'AINI'` phase in the extension loader (`lmgr` 0's order: negative IDs, then the rest, 29500 never; allowed by name, `System AINI -32700`), `ResourceDispatch` 6 (`GetOverrideMap`), `_Open` finding a `DrvrInstall`ed driver by name before a `DRVR` resource, `accRun` for a driver that sets `dNeedTime` after it opened, no re-entry of a driver's `accRun`, positive `IODone` results as `noErr` (the ROM's rule), launch keeping the System heap's Time Manager and VBL tasks, maps of system-mode files in the System heap, a newly opened system-mode file on top of the chain (ASLM takes `TopMapHndl` as the library's map) and processes sharing the chain's system part, not single maps (ASLM links and unlinks its libraries' maps itself). `aslm_executor` runs Apple's ASLM test tools (LibraryManagerTest1, TestTool -a) in MPW Shell; they match the ROM machine |
| Thread Manager | C++ (M3d, done 2026-10-14) | 21 selectors, stack switching inside our Process Manager: Apple's switches 68k stacks in place, which breaks when a thread yields from a callback that C++ Toolbox code made; ours gives each thread a host thread of its own, like the processes |
| Drag Manager | Apple's (M4, done 2026-10-13) | 7.5.5's is five `proc` resources of the System file calling public traps plus a few Process and Layer Manager selectors, so it runs like the packs (`drag.cpp`); the C++ plan was for the pre-7.5 extension, which hooks internals. Finder's private protocol (its own item list, hook messages) comes for free |
| Help Manager | Apple's `PACK` 14 (M3e, done) | 68k calling public traps; the System's package, loaded by `helppkg.cpp` |
| Standard File | Apple's `PACK` 3 (done 2026-10-13) | 68k calling public traps plus two private selectors answered in C++ (Pack6 $32 `GetIntlResourceForScript`, ScriptUtil -82 `SetKeyScriptState`); `stdfilepkg.cpp` routes `_Pack3` to the System's package. Executor's dialogs had no desktop level and no folder pop-up. Its pop-up is Executor's CDEF 63 with Apple's record layout, since PACK 3 reaches into it (the menu at 0, the box Rect at $A) |
| Apple Event Manager | try Apple's `PACK` 8 (M3) | may close Finder's `'aevt'` wire-format gap; depends on HLE delivery matching Apple's (unverified) |
| TSM, Dictionary, Collection Managers | stub | Gestalt absent, error results, until a real caller shows up |
| Translation Manager / Easy Open | skip | its own `lpch` |
| Third-party INITs poking ROM or private structures | never written | whitelist what works; mimic a private structure only if a popular INIT needs it and it's cheap |
| Come-from patches | nothing to do | they fix ROM bugs we don't have |
| Apple Guide | as is, last, if ever | patches Help/Menu/Window Managers and drives apps through AEs |

**Gaps to close while building the System world (agreed 2026-10-08).**
These are boot-time structures or loading decisions, so they go in
alongside the M1–M3a work, in this order (status as of 2026-10-09):

1. **Device Manager unit table.** `UTableBase`, `UnitNtryCnt` and the
   boot-time drivers (`.Disk`, `.Sound`, `.IPP`, the System file's
   DRVRs) laid out as a real boot leaves them, diffed against a
   snapshot. Today `UnitNtryCnt` stays 0, so `C_SystemTask` never sends
   `accRun` to any driver; that blocks async MacTCP (see
   `mactcp/mactcp.cpp`) and every periodic driver. *Done* (2026-10-10):
   `UnitNtryCnt` is the table's size (96), `DrvrInstall`/`DrvrRemove`
   are real, a `DRVR` whose unit is taken goes to the first free unit
   from 48, and `GetNextEvent` calls `SystemTask`, which sends `accRun`
   to every open driver with `dNeedTime` (General Controls' `.GCDriver`
   runs). The table's layout still differs from a real boot's (Executor
   makes a DCE when a driver is first opened).
2. **Shadowing switch** (with M3a). When a whitelisted INIT provides a
   manager, Executor's built-in version withdraws its Gestalt selector
   and leaves the trap slot to the INIT: `quicktime.cpp` (stubs),
   `SpeechManager.cpp` (Mac-host only), `qColorPicker.cpp`. Otherwise
   the real INIT sees "already installed" and backs off. *Open* (not
   needed yet: none of the allowed extensions provides one of these).
3. **DA Handler** (with the M2 Process Manager slices). Opening a desk
   accessory starts the DA Handler process from the System file;
   Calculator, Key Caps, Scrapbook and the Chooser need it. *Done*
   (27e956ba): DAs run in their own processes; Key Caps draws like the
   real one.
4. **Alias resolution, boot path.** `ResolveAlias` is a stub
   (`alias.cpp`). Startup Items and Apple Menu Items are mostly
   aliases: resolve alias record → FSSpec by volume and directory IDs
   now; relative-path and cross-volume search later. *Done* (21e95977,
   c6013824): relative path first, then volume + full path, then volume +
   directory ID; Finder alias files and chains; file ID references.
5. **MacTCP resolver as a resource.** Apps load the DNR from a `dnrp`
   resource; serve a `dnrp` that calls native code, through the
   resource policy. *Open*: `guest_suite_executor`'s `dns_resolve`
   fails on it (and `udp_send` on the missing UDP).

Independent, any time: **sound output.** *Done* (2026-10-10, M3g):
`PhoenixSoundDriver` feeds MacPhoenix's audio pipeline when the parent
runs with `--audio`; without it `SoundFake` pretends as before.

Later, not loading work: TrueType rendering (the `sfnt` resources are
already in the Fonts chain; the Font Manager and QuickDraw need a
FreeType-backed scaler), printing and the Chooser (after the DA
Handler), AppleTalk (after the unit table), CFM-68K (INITs, after
M3b), the rest of MacTCP (UDP, async sockets, after the unit table).
Open Transport is native C++ (M3i, docs/executor/OpenTransport.md): OT's
68k client API is Shared Library Manager function sets, which Executor
answers itself, on host sockets; Apple's "Open Tpt … 68K Library" files
stay registered but are never loaded. Chosen over running Apple's
libraries on an Ethernet driver backed by net-bridge, because the same
C++ can later answer CFM's OpenTransportLib for PPC applications (P).

## The core's milestones

October 2026, before the product milestones above; status as recorded
then.

| | Milestone | Gate | Status |
|---|---|---|---|
| M0a | Core builds in-tree on the UAE facade | `mac-phoenix-executor` links | done |
| M0b | CPU parity | Executor's gtest suite on UAE matches syn68k | done: same two upstream failures, PPC tests skipped |
| M0c | Headless app run | built-in Browser reaches its event loop, screenshot | done: `executor.smoke.browser_screenshot` |
| M0d | Shell integration | `--backend executor` in the web UI shows video, takes input | done: one binary, UI option, `executor.smoke.web_backend` |
| M1 | Finder desktop | our boot phase, Apple System file as resource root, real Finder draws | done: Finder 7.5.5 reaches its desktop on Apple's System file, draws icons, opens windows, Apple/Help/Application menus |
| M2 | Launch apps | Process Manager ours; Finder launches SimpleText, Kid Pix; DA Handler opens Calculator and the Chooser; Startup Items and Apple Menu Items aliases resolve | in progress: Finder launches applications (SimpleText, Note Pad, Jigsaw Puzzle, MacPerl, Script Editor) side by side; switching by click or Application menu; quit back to the launcher; desk accessories in DA Handler processes; aliases and Startup Items resolve; `command_bridge_executor` 7/7. Open: Chooser (printing), Kid Pix |
| M3a | Trap tables | real tables at `$400`/`$E00`, every entry 68k-callable; patch histories diff against `trap_installs.tsv`; `$A82A` stub (no components); unit table matches a real boot and drivers get `accRun` | mostly done (2026-10-10): the tables live in guest memory at `$400`/`$E00` (entries are Executor's callback stubs or the patches' 68k code; the diff finds 745 of the reference's 1059 entries, was 5); `UnitNtryCnt` 96, `DrvrInstall`, `SystemTask` from `GetNextEvent` gives drivers `accRun`; `$A82A` is the real Component Manager (M3c). Open: the patch-history diff against `trap_installs.tsv` (tooling), the unit table's boot-time layout (DCEs are made at first open) |
| M3b | Whitelisted INITs | INIT loader in Start Manager order, `ShowInitIcon`, `cdev` INITs; shadowing switch withdraws Executor's built-ins; Color Picker loads (with M3c) | in progress: loader runs allowed INITs/cdevs/fext in Start Manager order (`extension-policy.txt`, phase 1 + AppleScript + Finder Scripting); `jGNEFilter` chain. Date & Time's menu bar clock and Color Picker 2.0 (2026-10-10). `'AINI'` resources before the INITs, as `lmgr` 0 runs them: the ASLM Loader starts the Shared Library Manager (2026-10-14). Open: `ShowInitIcon`, shadowing switch |
| M3c | Component Manager in C++ | System file components register; Color Picker's `GetColor` matches a real boot | done (2026-10-10): `component.cpp` (5cd8f3e2), System file / extension / `thng` file components register, AppleScript's components run; Color Picker 2.0's `GetColor` shows Apple's dialog with the HSL picker (dialog background: STRAGGLERS.md 17) |
| M3d | Thread Manager in C++ | Gestalt `'thds'`; a threaded app (Netscape 2/3, Fetch) runs (needs M3h for its network) | done (2026-10-14): process.cpp, "Thread Manager", ThreadMgr.yaml. A coroutine per 68k thread but the main one (a host thread each until 2026-10-23), one baton for processes and threads (a context runs when its process has the baton and its thread is the running one), a 68k stack per thread in the application heap, cooperative round-robin with the application's scheduler, switcher and terminator procedures; DisposeThread of a parked thread and ExitToShell unwind it on its own coroutine with an exception. Preemptive threads are scheduled as cooperative ones. Frontier runs its agents and scripts on it, NetEvents starts; `threads_executor` drives Frontier's thread verbs (finite, endless, kill, two at once, quit with one alive). It needed the cores' innermost-run stop flag per context (a context parked inside run() had its flag taken by a run on another, and spun on its exit cell): `thread_local` while contexts were host threads, part of mame-68k's saved context since they are coroutines |
| M3e | Apple's packs | Help Manager `PACK` 14 shows balloons; Apple Event Manager `PACK` 8 tried against Finder `oapp`/`odoc` | done (2026-10-10): Apple's `PACK` 8 runs (installed by AppleScript), `oapp`/AppParameters in Apple's wire format; the System's `PACK` 14 is the Help Manager (`helppkg.cpp`: detached handle at `$BE0`, lock count at ExpandMem+$130, its globals at ExpandMem+$78 as the boot code leaves them, the trap entered through `$668`; Executor's `balloon.cpp` stubs answer only without Apple's System file). Show/Hide Balloons and About Balloon Help are the System's MenuSelect patch in `sysmenu.cpp`; balloons for menu items (Executor's MDEF calls `HMShowMenuBalloon` as Apple's MDEF 0 does), windows (`hwin`, through the idle selector -4 from `SystemTask`), Finder's icons (`HMShowBalloon`) draw with Apple's WDEF 126 in a floating layer. Needed: the Layer Manager (`LayerDispatch` -1/-5/-7/1-5, floating layers in front of every process, process.cpp), `SaveRestoreBits` ($A81E 1-3), `DialogDispatch` 1/2/-1/-2, `ResourceDispatch` -1, `TextServicesDispatch` $16/$17, OSDispatch $64, `TEGetHeight` pinning both ends to the line count, `CloseWindow` of a hidden window repainting nothing. Open: STRAGGLERS.md 18, 19 |
| M3f | Extension set | Speech Manager + MacinTalk 3, AppleScript + Finder Scripting Extension, QuickTime load and work (QuickTime movie plays in SimpleText) | in progress: AppleScript loads by default; Script Editor runs `3 + 4 -> 7`; scripting additions run from MacPerl; Finder Scripting Extension loads. Speech Manager 1.5 + MacinTalk 3 load (SoundDispatch group $C, DTInstall, SysError in D0, ROMBase set for INITs) and MacinTalk speaks through the audio pipeline (extSH buffers). Open: after an utterance the guest clock stalls (Time Manager/vcatch stop firing while the 68k thread spins; SpeechBusy stays 1), `tell application "Finder"` (target spec empty, `finder_suite_executor` fails), QuickTime |
| M3g | Sound output | host `SoundDriver` replaces `SoundFake`; `SysBeep` and `SndPlay` audible in the web UI | done (2026-10-10): with `--audio`, `PhoenixSoundDriver` (frontends/phoenix) mixes at 22255 Hz and hands 48 kHz stereo frames to the IPC audio ring the ROM machines use (Opus, WebRTC); `SysBeep` plays the System's "Simple Beep" through `SndPlay`; the mixer gained the square-wave synthesizer (`freqCmd`, `noteCmd`, `waitCmd`, `restCmd`, `ampCmd`) that sound uses. Open: the Sound control panel's alert choice, `volumeCmd` |
| M3h | MacTCP finished | `dnrp` resolver, UDP, async calls on the `accRun` pump; Fetch connects to a host name | mostly done (2026-10-14): TCP and UDP on host sockets; asynchronous calls park on their stream and finish at interrupt time, as MacTCP's did: a watcher thread polls the parked sockets and raises an Executor interrupt (`time/syncint`), whose handler completes the calls (completion routines are pascal, the iopb on the stack, not the Device Manager's A0), delivers the ASRs (TCP data arrival, closing, terminate; UDP data arrival) and the resolver's results. UDPRead and TCPNoCopyRcv lend pieces of the stream's receive area. `TCPPassiveOpen` listens. The resolver is Executor's `'dnrp'` (`mactcp/dnr.cpp`): without MacTCP's control panel, `GetIndResource('dnrp', 1)` hands out a JMP to a callback that answers StrToAddr/AddrToName from the host's resolver on a worker thread (cacheFault, then the result procedure) and AddrToStr at once. `ipctlGetAddr` reports the host's default-route address (GUSI sends 127.0.0.1 there). `--executor-debug mactcp` logs calls, completions, ASRs and lookups. The guest suite resolves `example.com` and round-trips UDP and TCP with a host echo server the harness starts (`tests/lib/echo_server.py`, named to the guest in `Host:net_echo.txt`); gtests `MacTCP.UdpRoundTrip`, `MacTCP.NoCopyRcvLendsFromTheReceiveArea`. Since 2026-10-23: synchronous calls wait in slices and run the interrupts that came due (completion routines and ASRs of other calls, Time Manager), as PBControlSync's spin did; with both sides closed TCPRcv answers connectionDoesntExist (OT's MacTCP does); `TCPGlobalInfo` (TCPParam, TCPStats, the stream table); the resolver's HInfo and MXInfo on the host's name servers (`net/hostdns.cpp`, shared with OT). MacPhoenixSuite's `mactcp` section (async open/receive with completions, ASRs, TCPStatus, TCPNoCopyRcv, 32K through a 4K area, orderly close, passive open to itself, refused and timed-out connects, a completion during a synchronous call, UDP ASR/async read/MTU, TCPGlobalInfo, AddrToStr/AddrToName/HInfo/MXInfo): `mactcp_executor` 28/28; `mactcp_rom` (OT 1.1's MacTCP, 7.5.5) and `mactcp_rom_ppc` (9.0.4) are the reference, skipping what OT's MacTCP doesn't do (UDP data-arrival ASR, TCPGlobalInfo records). Open: the multicast UDP calls, `TCPExtendedStat`, ICMP reports; the guest sees the host's address, not a 10.0.2.x network |
| M3i | Open Transport | OT 1.1's 68k client API through Apple's own glue, no Apple code on the way | on by default since 2026-10-23 (`--no-executor-ot` to leave it out; docs/executor/OpenTransport.md): OT's function sets (`ot_names.inc`) bound to C++ through a Shared Library Manager of Executor's own (`ot_slm.cpp`; with Apple's ASLM running, OT clients still get Executor's manager and never reach Apple's code). TCP and UDP endpoints on host sockets in every mode, blocking calls that let interrupts run and can be cancelled, listen/accept, datagrams in pieces (T_MORE), DNSAddresses, options on host socket options, deferred and system tasks, atomics and lists, the Ethernet port, the resolver and HINFO/MX/any-record queries on the host's. `ot_executor`, `ot_executor_noaslm`: OTTest's 20 cases. Open: T_UDERR, AppleTalk-only calls, the PPC binding |
| M4 | 7.5.5 + Drag Manager | Drag Manager; drag between SimpleText and Finder; TSM/Dictionary/Collection stubs; TrueType via FreeType | Drag Manager done (2026-10-13): Apple's, the System's `proc` -16512..-16516 dispatched by `drag.cpp` (the `gpch` 668 patch's job in C++: the selector tables, CallDetachedPackage entry, the globals at ExpandMem+$118, Finder's hook trampolines, Gestalt `drag` and `teat`, the exit-time cleanup `ROMlib_drag_process_exit`). Needed: OSDispatch $F `GetLayerAtPoint`, $19/$1A hold switching, $53 `CallProcessRoutine` (a routine run in another process's world on its stack, process.cpp), $56 `GetDesktopProcess`, $62 `GetWindowProcess`; `GetFrontProcess` with a layer; LayerDispatch 6/7 and SetCurLayer to another process's layer; `TEGetHiliteRgn` (TEDispatch $F); a `TranslationDispatch` stub; `NewAliasMinimal` for folders; `GetIntlResourceTable` for the system script. Finder icons move, files move into folders, to the desktop and the Trash; text dragged out of SimpleText becomes a clipping file on the desktop, and the clipping dragged back lands in the text (cross-process both ways). `drag_executor` tests it; `--executor-debug drag` logs the dispatch. Open: TSM/Dictionary/Collection stubs, TrueType |
| P | PPC | mame-ppc behind the PowerCore facade, InterfaceLib to native | started (2026-10-21): PowerPC-only applications run (`cfm_launch`); `--executor-ppc` runs fat applications' PowerPC code. `ppc_hello_executor` runs PPCHello (`tests/guest/ppc-hello`, MrC + PPCLink, InterfaceLib only): integer and FP code, Toolbox calls, a PowerPC modal filter called back through a routine descriptor. CFM logs unresolved imports at load (`CFM: unresolved import NAME`; calling one is logged `[unimplemented] PowerPC NAME` and answers 0; data imports get zeroed storage). Added to InterfaceLib: `HDelete`, `HRename`. From upstream `b6290b62` (2026-10-19): `callfromPPC::ParameterPasser` follows the PowerPC conventions (`double`/`float` in FPR1-13, composites word by word across registers and the stack) with its gtests; upstream's generated-marshaller rewrite (Phases 0-5, U1-U5) is not merged. **StdCLib and MathLib** (2026-10-26, docs/executor/PPCLibs.md): native C++ (`romlib/clib/`), Apple's behaviour where the standard leaves room, checked by CLibTest against Apple's libraries on the Power Mac (`clib_executor`, `clib_rom_ppc`: 290/290 on both); PowerPC init and term routines run; `CallComponentUPP` for PowerPC; the fat MacPhoenixSuite's PowerPC code passes (`guest_suite_ppc_executor`). Open: NuStdCLib for CFM-68K (STRAGGLERS 60), Gestalt still says 68k, fast memory for the recompiler, more than one PowerPC process at a time |

Tools carried alongside:

* **Differential trap logs**: multiversal-driven logger in MacPhoenix
  (real ROM) versus Executor `--logtraps`.
* **Fault-on-ROM probe**: a 1MB faulting ROM range to enumerate every
  ROM address software reads.
* **Dual-mode tests**: Executor's Retro68 tests also run under real
  System 7 in MacPhoenix.

## Open questions

* Open Transport: on by default (M3i), for 68k and PowerPC clients
  (OpenTransport.md).
* Boot phase: reproduce the post-boot-2 state from a snapshot of real
  System 7.1 under MacPhoenix.

## Working notes

* Run: pick **Executor** as Emulator Mode or CPU in the web UI, or
  `./build/mac-phoenix --backend executor`. No ROM. Runs on `mame-68k`.
* System disk: `--executor-system IMAGE` (Settings > System disk) names a
  disk image in `<storage>/images`. On first use its System Folder is
  copied out (Executor's HFS and HFS+ readers, `hfs_sideload.cpp`; `sideload_system.py` without Executor) into
  `<storage>/executor-systems/IMAGE.clean/`, and the image is mounted
  read-only beside it so its applications are there. `IMAGE/` is the
  working copy the run uses, restored from `.clean` each run unless "start
  fresh" is off (file times are kept: Finder compares its own date with
  its preferences' segment cache). Re-extract (`POST /api/executor/system
  {image}`) after the image changes. A name that isn't an image picks a
  hand-made `NAME.clean`. `--executor-start finder|browser|path`,
  `--[no-]executor-fresh`; resolved by the parent
  (`src/core/executor_systems.cpp`) into `--executor-data/--executor-app`.
  The web UI offers a built-in `7.5.5-executor` profile.
* Without a System, Executor's files live in `<storage>/executor/` (System Folder, prefs).
  That folder and the configured shared folder are the only host folders the
  guest sees; Executor's default of mounting `/` is disabled. Disk images
  from the config mount read-only: HFS through the old code, HFS+ (bare,
  wrapped, partitioned; long names shortened as Mac OS 9 does) through
  `file/hfsplusvolume.cpp`, docs/executor/HFSPlus.md.
* Status: `boot_phase` goes `Finder` at the first frame and `desktop` once
  the application first polls for events. `/api/app` reads `CurApName`.
* Input arrives on the IPC control socket and goes to Executor's EventSink
  through `IPCInputHooks`. The cursor is the page's own (since 2026-10-23):
  Executor leaves cursors to the host, so the front end never draws it into
  frames; its image goes through the IPC buffer (`cursor_seq`) and the
  parent's `cursor_image` message to `client/cursor.js`, which makes it the
  display's CSS cursor (the tab: the same file, from the Worker). The
  pointer moves at the browser's speed. Pointer Lock (relative mouse) still
  draws the client's generic arrow; screenshots have no pointer.
* Executor menus are "sticky": releasing on a menu title leaves the menu
  open for a second click.
* Tests: `ctest --test-dir build -L executor` (unit + smoke). On Apple's
  7.5.5 System through the bridge: `ctest --test-dir build -R _executor$`
  (`command_bridge_executor`, `guest_suite_executor`,
  `finder_suite_executor`).
* The 68k core is `mame-68k` only since 2026-10-23 (UAE ran Executor
  until then, with guest RAM at host 0). A callback is host op `$7101`; the
  facade sets the PC the callback returns and the core continues there.
* Never call `setenv` in the child once threads exist: Executor's path
  settings go through `ROMlib_path_overrides` instead.

## Changes to imported Executor code

Kept small so upstream fixes can be merged by hand:

* `mman/mman.cpp`: guest RAM via `syn68k_map_guest_ram()`; window setup removed.
* `mman/mman.cpp`: the System heap grows on demand into a reserve between it
  and the Process Manager heap (`ROMlib_grow_syszone`, the zone's grow-zone
  procedure; `extensions.cpp` grows it by a `sysz` the free space lacks).
* `vdriver/vdriver.cpp`: framebuffer via `syn68k_alloc_low()`.
* `base/logging.cpp`: pointer validity via `syn68k_is_guest_mapped()`.
* `main.cpp`: entry renamed `executor_main_entry`, low-stack emulator
  thread, no cxmon, phoenix front end; the command line through
  `commandline/options.h` (ours) instead of Boost.program_options.
* No Boost (2026-10-23): `rsys/filesystem.h` is `fs` over
  `std::filesystem` plus `time_t` modification times, the path fstreams
  and `unique_path`; `boost::system` error codes are `std::error_code`;
  `prefpanel.cpp` parses the System version with `operator>>`.
* Generated sources committed in `romlib/generated` (2026-10-23), built
  from there; `-DEXECUTOR_REGENERATE=ON` runs the generators (Ruby, Perl,
  Bison, the table tools) into it again. Bison runs with `--no-lines`.
* `process.cpp`, `time/syncint.cpp`: processes and Thread Manager
  threads are minicoro coroutines, the timer is polled (no Qt threads;
  DIRECTION.md, D2).
* For the wasm build (W1) and libc++: `util/macstrings.h` (`mac_char_traits`),
  `file/localvolume/localvolume.*` (out-of-line destructor), `finder.cpp`
  and tests (narrowing casts), `sane/floatconv.h` (x80 by value unless
  `long double` is x87), `quickdraw/rawpatblt.cpp`/`rawsrcblt.cpp` (blitters
  called through their real type), `serial.cpp` (termios on every POSIX
  host but macOS), `osutil.cpp` (`SetDateTime` never sets the host clock),
  `executor/tests/main_executor.cpp` (tests on the main stack where it is
  guest-addressable), `executor/tests/mactcp.cpp` (network tests skip without one).
* `mactcp/`, `opentransport/`, `net/hostdns.cpp` (all ours): the host's
  network only through `rsys/hostnet.h` (DIRECTION.md, D3); the two socket
  watchers are its one `Watcher`.
* `file/fileMisc.cpp`: `ROMlib_path_overrides` before `getenv`.
* `file/localvolume/localvolume.cpp`: `ROMlib_local_volume_roots` instead of `/`.
* `hfs/hfsHelper.cpp`: `ROMlib_readonly_images`.
* `toolevent.cpp`: `ROMlib_app_polled_events` set by Get/WaitNextEvent.
* `mman/mmansubr.cpp`: `ROMlib_heap_death_dialog`; off in MacPhoenix, so a
  fatal heap error logs and `_exit(70)`s instead of crashing in the dialog.
* `file/localvolume/localvolume.cpp`: LMDB include dropped.
* `executor.cpp`: launches `FNDR` files (Finder) as well as `APPL`/`MPST`.
* `alias.cpp`: `FindFolder` with `kCreateFolder` creates the folder (was a
  `paramErr` stub).
* `res/resGetinfo.cpp`: `GetResourceSizeOnDisk` returns a loaded
  resource's handle size, else the length on disk, a compressed resource's
  uncompressed size (as the Quadra's ROM; Finder 7.5 sizes its code cache
  from it).
* `mman/tempmem.cpp`: temporary memory comes from the Process Manager heap.
* `file/localvolume/item.cpp`: Mac/Unix epoch counts 1904's leap day
  (host file dates were a day early).
* `toolevent.cpp`: no `/tmp/testvol` probe (upstream posted its mount
  result as a `diskEvt` on the first `GetNextEvent`).
* `drag.cpp` (new): private `DragDispatch` selector Finder needs.
* `process.cpp`: private `OSDispatch` selectors Finder needs ($14 desk
  layer, $31/$32 Apple menu items, $42, $47, $55; names are guesses, see
  `tools/macdecode/learned.yaml`); every application gets an initialised
  scrap.
* `scrap.cpp`: `ScrapName` points at `ScrapTag` ($970) in low memory.
* `mman/mman.cpp`: `HandleZone` places an empty handle whose master pointer
  is in the Process Manager heap in that heap (temp memory).
* `gestalt.cpp`: `gestaltOSAttr` on 68k too, with bit 10.
* `iu.cpp`: Type Select (`Pack6` $28-$2E).
* `icon.cpp`: private `IconDispatch` $218/$220.
* `file/localvolume`: folders keep Finder info in `.finf` (Basilisk II
  layout) instead of failing `PBSetCatInfo` with `paramErr`.
* `base/traps.impl.h`: an unknown selector snapshots (fatal hook) before
  aborting.
* `file/localvolume/localvolume.cpp`: positioning uses `ioPosMode & 3`
  (flag bits such as `noCacheBit` were read as an unknown mode).
* `error/error.cpp`: `ROMlib_fatal_hook`, called first on a fatal error (the
  child snapshots RAM and registers as `executor-fatal`).
* `res/resPrivate.cpp` (new): private `ResourceDispatch` selectors;
  multiversal `ResourceDispatch` selector mask `D0<0xFF>`.
* `frontends/phoenix/executor_host.cpp`: the data folder (and the
  shared folders) are the volumes, so the boot volume's root holds the
  System Folder; volumes are named after their folder.
* `mman/mman.cpp`: `HandleZone` keeps an empty handle in `TheZone` when that
  zone (nested in the Process Manager heap) holds its master pointer.
* `icon.cpp`: `GetLabel` takes nil outputs and label 0; Icon Utilities
  rewritten around one icon source (suite, cache, `PlotIconMethod` getter):
  alignment, label/selected/open/offline/disabled transforms, regions, hit
  tests, icon caches, `ForEachIconDo`; suite layout in `rsys/icon.h`;
  multiversal `IconGetterUPP`/`IconActionUPP` are typed callbacks.
* `alias.cpp`: `FindFolder` desktop/trash/temporary folders are "Desktop
  Folder", "Trash" and "Temporary Items" at the volume root (Apple's Folder
  Manager names), created invisible; were host `/tmp`.
* `finder.cpp`: the Desktop Manager (`PBDT*`), one database per volume, kept
  in `.desktopdb` at a host volume's root; host volumes report
  `bHasDesktopMgr` (`hfs/hfsXbar.cpp` `PBHGetVolParms`).
* `hostdisk.cpp` (new): `.Disk` driver (unit -63, as Basilisk II) and a
  fixed drive per host volume: driver gestalt, drive info, drive icon;
  multiversal `NDEVICES` 96 (the real unit table's size).
* `quickdraw/qIMVI.cpp`: `BitMapToRegion` builds the region in host memory
  and sizes the handle once (it wrote past a handle it failed to grow).
* `res/resInit.cpp`: the Fonts folder's suitcases are opened and chained
  below the System file (System 7.1+); `launch.cpp` keeps the System file
  and everything below it open across launches (it closed every file but
  the System file).
* `quickdraw/font.cpp`: a family whose first FOND points at a missing face
  (Chicago 12 is `FONT` 12 in a real ROM) tries the same family's FOND in
  the other open files.
* `menu/sysmenu.cpp` (new): the Help and Application system menus, kept at
  the end of the menu list with icon-suite titles; `menu.cpp` inserts
  application menus before them and re-adds them after `ClearMenuBar`/
  `SetMenuBar`; `stdmbdf.cpp` right-aligns and draws them, hit-tests by
  title width; `balloon.cpp` `HMGetHelpMenuHandle` returns the Help menu;
  `stdmdef.cpp` key equivalent $1C means a script code, not an icon.
* multiversal `umacdriver` starts like a `DRVR` header (name at 18).
* `gestalt.cpp`: `dply` 7, `dplv` $00020006, `hdwr`, `vm  ` 0, as on a real
  7.5.5 boot.
* `quickdraw/displays.cpp`: the Display Manager calls Finder makes (first/
  next screen device, draw desktop rect/region, desk region, notify procs,
  private -6/-9/-10 as 7.5.5 implements them); multiversal
  `DisplayDispatch` and `DialogDispatch` select on D0's low byte.
* `dial/dialDispatch.cpp`: `DialogDispatch` 7 (`IsCancelEvent`, a guess) and
  8 (`CheckEventQueueForUserCancel`).
* `process.cpp`: the Process Manager runs several processes. Each but the
  first is a minicoro coroutine on Executor's one host thread, its stack
  in guest-addressable memory (window 1: guest code gets pointers into
  Toolbox C++ frames), so its frames survive while others run; one runs at
  a time (the baton: a context not on turn yields, and the root, the first
  process's main thread, resumes whoever's turn it is; since 2026-10-23,
  before that a `QThread` each). A switch saves and restores the low memory 7.5.5's
  Process Manager switches (the System file's `lmem` -16458, plus
  ApplZone, ApplLimit, WindowList and, because Executor allocates them in
  the application heap, AuxWinHead, AuxCtlHead, MenuCInfo), the 68k context
  (`syn68k_save_context`), the trap tables (applications' own patches) and
  registered host state (HLE queue, palette list, AE handler tables).
  `LaunchApplication` with `launchContinue` creates the process; it first
  runs at the launcher's next event call (as on 7.5.5). A process that quits
  is tidied up (windows, resource files, VBL tasks, partition) and its
  launcher gets the uncovered screen redrawn and, with SIZE
  acceptAppDiedEvents, `'aevt'/'obit'` in 7.5.5's wire format. PSNs start at
  $2000. The Application menu is system-wide, lists the processes and
  switches between them.
  Layers: each process's window list is its layer, in a front-to-back
  order. The Window Manager clips out layers in front (`ClipAbove`,
  `CalcVis`; the desktop also those behind) and carries `PaintBehind` /
  `CalcVisBehind` on into the layers behind (`ROMlib_layers_*`, via a
  layer view that lends it another process's list). A click in another
  process's window, or on the desktop (Finder's), brings that process to
  the front at the front process's next event call; so does
  `SetFrontProcess`. The old front's window is unhilited, the new one's
  hilited, with activate events unless SIZE doesActivateOnFGSwitch and
  suspend/resume events with acceptSuspendResumeEvents; the newly front
  layer's uncovered parts are redrawn. Background processes get time when
  something waits for them (updates, suspend/resume, activate) and never
  mouse or keyboard events. The Apple menu items are the system's; each
  process's Apple menu catches up with them.
* `time/syncint.cpp`: the timer is a Qt thread; it wakes whichever thread
  is idle in `syncint_wait_interrupt()` (upstream aimed SIGALRM at one).
* `toolevent.cpp`: `WaitNextEvent` also checks its own deadline (its
  timeout flag is shared by all processes).
* `wind/windInit.cpp`: a later process's `InitWindows` leaves the Window
  Manager ports, desktop pattern, gray region and screen alone.
* `wind/windMisc.cpp`: painting the desktop is an update for the desktop
  layer (Finder redraws its icons).
* `quickdraw/qPaletteMgr.cpp`: the window/palette list is per process;
  `DisposePixPat`/`DisposePixMap` ignore a dead handle like 7.5.5
  (`ROMlib_live_handle_p`).
* `file/fileHighlevel.cpp`, `file/fileUnimplemented.cpp`: `FSpExchangeFiles`
  and `PBExchangeFiles` swap contents and dates, keeping names and Finder
  info (upstream only did it for one application).
* `menu/menu.cpp`, `menu/stdmbdf.cpp`: `MenuDispatch` ($A825, D0 low byte):
  `InsertFontResMenu`, `InsertIntlResMenu`, private -6 (`IsSystemMenu`) and
  -5 (`DrawMenuBarMessage`, names guessed) which, like 7.5.5, has the MBDF
  (message 15) clear the bar and draw a bold message across it until the
  next `MenuSelect`/`MenuKey`/`DrawMenuBar`.
* `appleevent/AE_hdlr.cpp`: ExpandMem+$1AE (System heap reserve) is 64K;
  multiversal `AE_info_t` names it.
* `file/localvolume/localvolume.cpp`: host volumes report a 2 GB HFS volume
  holding the folder's real contents (capped by host free space) and its
  file/folder counts (Finder only rebuilds the desktop database of a volume
  with files), and bless their System Folder (`vcbFndrInfo[0]`).
* `menu/sysmenu.cpp`, `process.cpp`: the Apple menu from Finder's Apple Menu
  Items list (OSDispatch $31/$32, 22-byte $31); `AppendResMenu('DRVR')`
  with Apple's System file marks the Apple menu instead of listing desk
  accessories and Executor's items; `MenuSelect`/`MenuKey` bring it up to
  date; `stdmdef.cpp` draws each entry's small icon (18-pixel rows) and
  sizes items as 7.5.5 does (10-pixel margin, command-key room only with a
  key).
* `menu/sysmenu.cpp`, `desk.cpp`: `OpenDeskAcc` of an Apple Menu Items entry
  posts its owner the raw 28-byte 'aevt'/'amis' event (key parameter) the
  7.5.5 Process Manager sends; Finder parses it itself and opens the item.
* `osevent/hle.cpp`, `process.cpp`: `AcceptHighLevelEvent` fills in the
  sender (the current process's port, no location; Finder drops events
  from other machines); `GetProcessSerialNumberFromPortName` and
  `GetPortNameFromProcessSerialNumber` for the current process.
* `version.cpp`: with Apple's System file (it has `lpch`), the system
  version comes from its `vers` 1 and its resources are left alone
  (`ROMlib_apple_system_file`); `gestalt.cpp` `mach` 20 as on the
  reference boot.
* `tests/`: low-stack test thread, fixture path, ctest names; the PPC tests
  run (on mame-ppc), `breakpointPPC` skipped (a breakpoint lands on block
  starts only).
* `res/resOpen.cpp`: header version 9 compressed resources
  (`dcmp` 3 entry offsets, in-place from the end); `HOpenResFile` clears the
  map's handle fields before preload; the `dcmp` working buffer is sized as
  7.5.5 sizes it.
* `desk.cpp`, `device.cpp`, `hfs/hfsXbar.cpp`: desk accessories run in DA Handler processes
  (`LaunchDeskAccessory`, OSDispatch $36); RAM driver entry points fixed (no
  DRVR ever ran) and `JIODone` set; `PBClose`/`PBRead`/`PBWrite` route driver
  refnums to the Device Manager; `LayerDispatch` 9/$C/-10 (guessed names).
* `osevent/hle.cpp`: high-level events go to their receiver through one
  System-heap queue, always as `kHighLevelEvent`, in one block (header, then
  message); `GetSpecificHighLevelEvent`'s filter gets the sender's TargetID;
  `AcceptHighLevelEvent` copies what fits into a small buffer.
* `extensions.cpp` (new): `ROMlib_load_extensions` runs allowed INITs, cdevs,
  RDEVs and `fext` INITs before the Finder (Extensions, Control Panels, System
  Folder, name order; `sysz` checked); others move to `<folder> (Disabled)`.
  `jGNEFilter` chain; XPRAM from the Basilisk side.
* `alias.cpp`: `ResolveAlias`, `FollowFinderAlias`, `ResolveAliasFile`
  (relative path, then volume + path, then volume + directory ID);
  `AliasDispatch` $A (`FindFolderWithTable`, a guess).
* `file/fileUnimplemented.cpp`: file ID references (create, resolve, delete).
* `component.cpp` (new): the Component Manager (`$A82A`), see M3c.
* `appleevent/`: Executor's handler tables move out of ExpandMem (Apple's
  `PACK` 8 owns those fields); ExpandMem has its real header (version $144,
  $288 bytes); multiversal `bufferIsSmall`/`noOutstandingHLE` were swapped.
* `process.cpp`: `GetProcessInformation` fills name, spec and launcher;
  OSDispatch $40/$41 (`Begin`/`EndSystemMode`, guessed; system-mode files shared by every process since 2026-10-10); default directory
  per process; `LaunchApplication` of a running application returns it;
  Startup Items launch when Finder first idles (stand-in).
* `mman/mman.cpp`: `HandleZone` uses `TheZone` for an empty handle only when
  it is a real zone (Finder Scripting runs with `TheZone` set to a temp
  handle).
* `gestalt.cpp`: `GestaltValueDispatch` ($ABF1: `NewGestaltValue`,
  `ReplaceGestaltValue`, `SetGestaltValue`, `DeleteGestaltValue`), values
  on a host list consulted before the selector functions.
* `quickdraw/qMisc.cpp`: `ScrnBitMap` ($A833) as the Quadra ROM's: the main
  device's PixMap copied as a 14-byte BitMap.
* `menu/stdmbdf.cpp`, `menu/menu.cpp`: MBDF message 14 (`mbTitleRect`, a
  guess) and MenuDispatch -4..-1 on it (`GetSystemMenuTitlesRect`,
  `GetAppMenuTitlesRect`, `GetMenuBarRect`, `GetMenuTitleRect`, guesses),
  laid out as 7.5.5's MBDF 0 does; Date & Time's clock sits left of the
  system menus' rectangle.
* `process.cpp`: OSDispatch $5E stored (`SetHideDesktopInBackground`, a
  guess: General Controls' "Show Desktop when in background", inverted);
  `GetFrontProcess` is a plain multiversal function (its inline pushes a
  long -1).
* `extensions.cpp`, `init.cpp`: INITs run in the System heap (`NewGestalt`
  takes selector functions from there only); `AppPacks` holds the System
  file's `PACK` 0-7 as `InitAllPacks` leaves them, after every launch's
  lowmem reset too (Date & Time's clock checks `AppPacks[6]` before `Pack6`);
  stand-ins for the ROM packages 4, 5 and 7 (Apple's header, code = the
  package's trap), which Date & Time's panel checks before `NumToString`.
* `wind/windInit.cpp`: `CloseWindow` and a visible `NewWindow` call
  `CalcVisBehind` even with no window behind in their layer, so the
  layers behind get their visible regions recomputed.
* `sysroutines.cpp` (new): the System's low-memory routines $7B0
  (selector-table dispatch) and $668 (detached-package call), set at
  every launch's lowmem reset; Color Picker 2.0 calls its PACK 12 through
  them (`Package.yaml` names them). Clean room since 2026-10-21 (the first
  version held 7.5.5's code copied from a boot): callbacks into C++
  written from `cleanroom/system-routines.md`, as is `res/resPrivate.cpp`.
* `res/resGet.cpp`: `GetResource('PACK', n)` does the real lookup first;
  the ALRT stand-in (ResEdit on Executor's own System) only when nothing
  is found. `res/resOpen.cpp`: an open resource file is answered with its
  reference number for `fsCurPerm` too (`fsRdPerm` keeps a second map:
  the INIT loader's files).
* `component.cpp`: a file's `thng` resources register last first, so the
  head insertion keeps their order (Color Picker takes the first `cpkr`
  found: HSL on 7.5.5).
* `dial/dialHandle.cpp`: `ModalDialogMenuSetup` ($AA67), a no-op.
* `frontends/phoenix/phoenix_sound.cpp` (new), `sound/sounddriver.cpp`,
  `sound/sound.cpp`: a `SoundDriver` that resamples the 22255 Hz mix to
  48 kHz S16 stereo and pushes 20 ms frames to the IPC audio ring
  (`audio_direct_push_frame`); `sound_init` turns the Sound Manager on
  for a driver that plays; `SysBeep` plays `'snd ' 1`; the mixer's
  square-wave synthesizer (`freqCmd`, `noteCmd`, `waitCmd`, `restCmd`,
  `ampCmd`, `quietCmd`) with its state in `ModifierStub`.
* `base/trapglue.h`, `base/traps.cpp`, `base/traps.h`, `init.cpp`: the
  trap tables are in guest memory at `$400` (OS) and `$E00` (Toolbox),
  big-endian guest addresses, so code that reads or patches them directly
  sees the real thing (`gestaltToolboxTable`/`gestaltOSTable` point at
  them); `TrapTableEntry` wraps an entry; the per-process lowmem reset
  leaves the tables alone; `isPatched` is false until the tables exist
  (InitMemory calls traps first); the Quark `$1008` stand-in is gone.
* `device.cpp`, `desk.cpp`, `toolevent.cpp`, `base/emustubs.cpp`: the unit
  table as a Mac's: `UnitNtryCnt` = its size, `DrvrInstall`/`DrvrRemove`
  (a DCE on a 68k driver pointer dispatches like a RAM driver), a `DRVR`
  opened by name finds its existing DCE or a free unit when its ID's is
  taken, `GetNextEvent` calls `SystemTask`, which gives open drivers with
  `dNeedTime` their `accRun`.
* `finder.cpp`: an HFS volume's "Desktop DB" read whole: icons (type 1,
  bitmaps from "Desktop DF"), applications (2), comments (3); bundle icons
  only for applications the database lacks.
* `process.cpp`, `res/resOpen.cpp`, `launch.cpp`: system mode (OSDispatch
  $40/$41) makes a resource file the system's: `HOpenResFile` puts it
  just above the System file, the Process Manager links it into every
  other process's chain and the new-process template, exit and launch
  leave it open, `CloseResFile` unlinks it everywhere.
* `helppkg.cpp` (new), `textservices.cpp` (new), `quickdraw/qSaveBits.cpp`
  (new): Apple's Help Manager (`PACK` 14) and the private System pieces
  it stands on -- `SaveRestoreBits` ($A81E), the Text Services
  Manager's window lookups ($AA54 $16/$17, OSDispatch $64), DialogDispatch
  1/2/-1/-2 (`dial/dialDispatch.cpp`), ResourceDispatch -1
  (`res/resPrivate.cpp`). `patches.cpp` shows the Pack14 trap once the
  package is in; `gestalt.cpp` answers `'help'` then.
* `process.cpp` layers: the Layer Manager's view of them (`LayerDispatch`
  -1, -5, -7, 1-5): every layer is a window record (`$4A` = `$DEAD`, `+$94`
  its window list), processes have one, and `NewLayer` makes floating
  layers in front of every process whose lists `SetCurLayer` swaps into
  `WindowList`/`AuxWinHead`/`AuxCtlHead`; `DisposeWindow` of a layer
  disposes it; `FindWindow` with the root layer current looks in every
  layer. `wind/windInit.cpp`: `CloseWindow` repaints behind a window only
  if it was visible (Apple's balloon window is closed hidden).
* `menu/stdmdef.cpp`, `menu/menu.cpp`: the menu definition shows and
  removes item balloons as Apple's MDEF 0 does, and a balloon goes before
  a menu is pulled down (Apple's MBDF); `menu/sysmenu.cpp` keeps the
  system menu list at `$286` for the Help Manager's per-application Help
  menu copies, and handles the Help menu's own items.
  `SavedHandle` ($A28) is set while a menu is down (the Help Manager shows
  no window balloons then); `stdmbdf.cpp` keeps a menu's saved bits in
  the System heap, as Apple's SaveRestoreBits takes temporary memory (the
  Finder's heap has ~27K free).
* `textedit/teIMV.cpp`: `TEGetHeight` pins startLine to the line count
  too; the Help Manager asks (0, 2047) for the height of every line.
* `base/logging.cpp`: `--logtraps-nesting N` (`--executor-logtraps-nesting`)
  logs calls nested deeper in callbacks than the default 1.
* PowerPC on mame-ppc (milestone P): `base/cpu.cpp` returns from
  `executePPC` into `PowerCore::exitAddress()` (upstream: LR =
  `0xFFFFFFFC`) and gets the PowerCore from `PowerCore::instance()`;
  `base/builtinlibs.cpp` stubs hold `POWERCORE_OP_SYSCALL` (upstream:
  `sc`); `cfm.cpp` logs `CFM: unresolved import NAME` at load.
* StdCLib and MathLib for PowerPC (docs/executor/PPCLibs.md):
  `romlib/clib/`; `base/cpu.cpp` `callPPC` (a PowerPC routine called from
  host code, before main too); `cfm.cpp` runs PowerPC init and term
  routines (upstream's call worked only on a PowerPC host); `PowerCore`
  carries an exception out of a system call past the recompiler's frames
  and keeps the FPSCR; `builtinlibs` answers unresolved PowerPC imports
  with 0 and a log line; `sane/float4.cpp` `Fx2dec` sized its buffers for
  the number (two stack overflows from about 1e170 up).
* `base/functions.impl.h`: `callfromPPC::ParameterPasser` from upstream
  `b6290b62` (2026-10-19), with its gtests in `executor/tests/cpu.cpp`.
* `file/fileHighlevel.cpp`, multiversal `FileMgr.yaml`: `HDelete` and
  `HRename`, exported to InterfaceLib.
