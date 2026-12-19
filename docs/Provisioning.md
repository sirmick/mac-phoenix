# Provisioning

Start with the artifact you need. Commands below run from the repository root.

| Goal | Start here |
|---|---|
| Plan an A/UX 3.1.1 userland from original media | [A/UX provisioning milestones](executor/AUX-Roadmap.md#p1--original-media-to-a-clean-installed-reference) |
| Find or verify an installer | [macfetch](MacFetch.md) |
| Build a boot disk from original media | [Build Mac OS 7.6.1](#build-mac-os-761) |
| Choose disks for a desktop | [System and development](#the-system-and-development-disks), [games](#the-game-disks), [productivity and creative](#the-productivity-disks) |
| Compile a C program from the host | [MPW on Executor](MPW.md#compile-and-run-a-c-program) |
| Add software | [Bake recipes](#bakepy), then [image definitions](#buildpy) |

## From media to disks

1. **Media**: `tools/macfetch/macfetch.py` finds files on the Macintosh
   Garden (its mirror FTP and Internet Archive snapshot), Info-Mac and the
   Internet Archive, and pins them in `provisioning/media.json`: name, size,
   MD5 and every place the file can come from. A file is fetched from
   whichever source works and checked against its pin.
2. **Bake**: classic Mac software installs through its own installer
   (Installer VISE, Apple Installer, StuffIt InstallerMaker), which runs on
   the Mac. `provisioning/bake.py` runs a bake (`provisioning/bakes/*.json`)
   in a scratch guest and captures what it installed as a *snapshot*:
   `baked/<name>.img`, one per product. Archives are expanded the same way,
   by StuffIt Expander in the guest, and items on CDs and disk images are
   copied by the guest (BridgeAgent `COPY`). The host can also unpack
   outer containers with `unar` and `lsar` to prepare the guest's media.
3. **Build**: [build.py](../provisioning/build.py) reads
   [image definitions](../provisioning/images/) and assembles HFS volumes
   on the host. It reuses installed software without driving the GUI.

## Build Mac OS 7.6.1

**If you have snapshots**, run `python3 provisioning/build.py 7.6.1`.
If a snapshot is missing, the error names the bake. A named build can
assemble its prerequisite images, but it expects their snapshots to exist.

**Starting from media** requires a bootable seed System. The names in
[bases.json](../provisioning/bases.json) distinguish the seed `7.6.1`,
the installed snapshot `os-7.6.1` and the finished image `standard-7.6.1`.
The seed boots the installer and needs Disk Copy for the update floppies.
The first bake cannot create its own seed.

For this 68k example, [build MacPhoenix](Install.md) with BridgeAgent and
net-bridge, and install Python 3, hfsutils and unar. The guest driver uses
`build/mac-phoenix` (override with `MACPHOENIX_EMULATOR`) and
`~/roms/quadra.rom` (override with `MACEMU_ROM`). PowerPC recipes use
`roms/g3.rom` under the storage root. Check these local inputs first.

```bash
storage=${MACEMU_STORAGE:-$HOME/storage}
ls -l "${MACEMU_ROM:-$HOME/roms/quadra.rom}" \
  "$storage/images/macos-7.6.1.img.orig" \
  "$storage/images/macos-7.6-cd.iso" \
  "$storage/images/apple-legacy-recovery.iso"
```

The two CDs must match the [media pins](../provisioning/media.json).
The following sequence fetches the other media as needed. Stop at the
first error and rerun that step after fixing the input.

```bash
python3 provisioning/bake.py os-7.6.1
python3 provisioning/bake.py stuffit-expander-5.5
python3 provisioning/bake.py disk-copy-6.3.3
python3 provisioning/build.py tools-7.6.1
python3 provisioning/bake.py macsbug-6.6.3
python3 provisioning/bake.py network-dhcp
python3 provisioning/build.py 7.6.1
```

Look for `images/7.6.1.img` and `images/7.6.1.img.json` under the storage
root. The intermediate `tools-7.6.1` supplies StuffIt and Disk Copy for
subsequent recipes. The final build adds MacsBug and the TCP/IP preferences.

### Change one product or refresh the collection

For example, with the tools layer ready, `python3 provisioning/bake.py
frontier-5.0.1` updates one snapshot. Rebuild the images that use it once
their other snapshots are present. A change to folder layout alone needs
only `build.py`. To refresh the full collection, run the commands below
individually. This can require additional seed images, ROMs, local media
and owner-supplied serial numbers.

```bash
python3 provisioning/bake.py --list
python3 provisioning/bake.py --all --jobs 3
python3 provisioning/build.py --list
python3 provisioning/build.py --all
```

- `bake.py --all` orders work by base dependencies and skips `wip` and
  `stage` recipes. Inspect `work/bake-NAME.log` under the storage root
  for failures. Rerun a single bake in the foreground to see its steps.
- `--list` checks freshness. Resolving a built base can itself invoke
  the builder. On a partial installation, a missing base can interrupt
  the listing. Use the JSON directories to browse definitions offline.
- A bake key tracks its recipe, media hashes and base identity. A build
  uses snapshot content hashes, so reinstalling identical software can
  leave an image current. Keep personal changes on copies of generated
  disks. Rebuilding replaces the output.
- To check an assembled pair, run `python3 provisioning/test_image.py
  dev-7.6.1 dev-tools-system-7 --machine 68k`. It boots copies, checks
  that listed apps come to the foreground and checks rewritten aliases
  when Frontier is available. This is a launch smoke test.

## Snapshots

An HFS image holding what one product adds to a Mac:

```
:Items:            the installed items, as they'd sit at the top of a volume
:System Folder:    files added or changed in the System Folder (new
                   preferences included; the System's own churn left out)
:Snapshot Info     JSON: bake, key, base, OS, machines, target volume name,
                   apps to launch (with facts: no_quit, needs_serial), and a
                   content listing (type/creator, flags, MD5 per fork)
```

`provisioning/snapshot.py` reads and writes them. The content hash ignores
dates and the resource fork's system-reserved bytes, so a re-bake that made
the same software is recognised as the same.

## The System and development disks

For an interactive IDE, attach a matching pair. For example,
[dev-7.6.1](../provisioning/images/dev-7.6.1.json) installs the libraries
and preferences from `system_from`, while
[dev-tools-system-7](../provisioning/images/dev-tools-system-7.json)
puts the IDEs on the Development volume via `place`. The boot definition's
`aliases_to` lets the builder point shortcuts at that volume. For the
headless compiler service use [MPW's own disk pair](MPW.md) instead.

Boot images start from a base in `provisioning/bases.json`: an `os` bake's
snapshot (`os-7.5.5`), a build layer made from it (`tools-7.5.5`: StuffIt
Expander and Disk Copy, what bakes start from) or a standard image
(`standard-7.5.5` = `7.5.5.img`).

| Image | What |
|---|---|
| `7.5.5.img`, `7.6.1.img` | the standard boot disks, 68k and PowerPC: `tools-7.5.5` (Open Transport 1.1.2) / `tools-7.6.1` plus TCP/IP on DHCP (`network-dhcp-7.5.5`, `network-dhcp`) and MacsBug 6.6.3 |
| `tests-7.5.5.img`, `tests-7.6.1.img`, `tests-9.0.4.img` | what the guest tests boot (a copy each run, `tests/lib/refresh_test_disk.sh`): the standard disks, on 7.x plus MacPerl 5.2.0r4 (68k), Frontier 5.0.1 and MPW 3.4.2 |
| `dev-tools-system-7.img` | 1 GB HFS volume "Development": MPW 3.4.2 and Interfaces&Libraries (E.T.O. #22), CodeWarrior Pro 4, THINK C 6, Symantec C++ 7; under `Languages ƒ`: THINK Pascal 4.5, MacPerl 5.2, MacPython 1.5.2, HyperCard 2.4.1, Frontier 5.0.1; under `Tools ƒ`: ResEdit 2.1.3, Resorcerer 2.0, BBEdit Lite 4.1, Disk Copy 6.3.3, StuffIt Expander 5.5, ZTerm, MacsBug 6.6.3 |
| `dev-7.5.5.img`, `dev-7.6.1.img` | the standard disks (`standard-7.5.5`, `standard-7.6.1`) plus the System Folder parts of CodeWarrior Pro 4, MacPerl, MacPython and Disk Copy: MetroNub, CFM-68K and PowerPC libraries, PythonCore, ... |
| `7.1.img` | System 7.1 for the Quadra 650 (`os-7.1`): boots with `--model-id 5` (bases.json `args`; web UI profile `7.1-68k`); no BridgeAgent (no File System Manager, so no Host volume) |
| `6.0.8.img` | System 6.0.8, universal (boots the SE and the IIci: Color, Monitors, AppleShare, AppleTalk Responder, all printer drivers, 32-Bit QuickDraw), installed from the Legacy CD's floppies by Apple's Installer on the IIci (`os-6.0.8`), with the floppies' utilities at the top and StuffIt Expander 4.0.2 and Disk Copy 4.2 in Utilities (`tools-6.0.8`); AppleShare set aside in Disabled Items (`"disable"`: its INIT takes the high memory Silicon Beach's games need on the SE) |
| `8.6.img`, `9.0.4.img` | Mac OS 8.6 and 9.0.4 for the PowerPC machine (G3 ROM): installed from their CDs (`os-8.6`, `os-9.0.4`), with CarbonLib 1.6, StuffIt Expander 6.0.1, Disk Copy 6.3.3, MacsBug, TCP/IP on DHCP (8.6 by `network-dhcp-8.6`, 9.0.4 as installed) |
| `dev-tools-macos-8-9.img` | the 8.6 / 9 development volume: CodeWarrior Pro 7.2 (7.1 Tools CD + the 7.2 PowerPC plugins; needs CarbonLib 1.3.1+), MPW-GM; `Languages ƒ`: MacPerl 5.6.1r2, MacPython-OS9 2.3.5, HyperCard 2.4.1, Frontier 5.0.1; `Tools ƒ`: ResEdit, Resorcerer, BBEdit Lite 6.1.2, Disk Copy, StuffIt Expander 6.0.1, ZTerm, MacsBug |
| `dev-8.6.img`, `dev-9.0.4.img` | the 8.6 / 9.0.4 disks plus those tools' System Folder parts; boot with `dev-tools-macos-8-9.img` |
| `mpw.img`, `mpw-cw.img` | the MPW service disks `tools/mpw/mpw` runs (docs/MPW.md) |

The 7.5.5 and 7.6.1 disks run on the 68k machine (`--backend uae`) and the
PowerPC one (`--backend kpx`); 8.6 and 9.0.4 on the PowerPC one only; 7.1
and 6.0.8 on 68k only.

```bash
# With the development snapshots available, build and boot the pair.
python3 provisioning/build.py dev-tools-system-7 dev-7.6.1
storage=${MACEMU_STORAGE:-$HOME/storage}
./build/mac-phoenix --disk "$storage/images/dev-7.6.1.img" \
  --disk "$storage/images/dev-tools-system-7.img" "${MACEMU_ROM:-$HOME/roms/quadra.rom}"

# every app the snapshots list launches, on each machine:
python3 provisioning/test_image.py dev-7.6.1 dev-tools-system-7
python3 provisioning/test_image.py dev-9.0.4 dev-tools-macos-8-9      # PowerPC only (the base's "machines")
```

The E.T.O. #22 disc is a local-only pin: a machine without it gets
`local-only media missing; put it at ...`.

## The game disks

| Image | What | Boot with |
|---|---|---|
| `games-classic.img` | Silicon Beach's Airborne!, Enchanted Scepters, Dark Castle, Beyond Dark Castle, Apache Strike; Rescue! 2.0.4, SimCity 1.3c, Shufflepuck Café, Glider 4.0.4, Crystal Quest, Oregon Trail, Spaceward Ho! 3.0.1 | `6.0.8` on the SE or IIci |
| `games.img` | Ambrosia (Maelstrom, Escape Velocity, EV Override, Apeiron, Barrack, Swoop, Chiral, Bubble Trouble, Ares, Avara, Cythera), Digital Messiah, Maxis (SimCity 2000, SimAnt, SimEarth, SimLife, SimTower, SimFarm, A-Train), Civilization I and II, Marathon 1/2/Infinity, Pathways into Darkness, Spectre, Bolo, Glider PRO, Master of Orion, Warcraft II, Lemmings, Populous II, Afterlife; Prince of Persia 1 and 2, Monkey Island 1 and 2, Wolfenstein 3D, Flashback, Spiderweb's Exile I–III, Oids, Pararena 2 | `7.5.5` / `7.6.1`, 68k or PowerPC |
| `games-ppc.img` | EV Nova, Ferazel's Wand 1.0.3, Mars Rising, Slithereens, Master of Orion II (Large Install; its CD image can be attached too); GameBox Classic 1.2.0, a library to launch them from | `8.6` / `9.0.4` |
| `world-builder-1.2.img` | World Builder 1.2 and Mountain of Mayhem | any 68k |

One bake per game (`provisioning/bakes/`, the media pinned in `media.json`):
archives expanded, floppies and CD images copied from, installers run.
Ambrosia's own installers are driven by Drive and Install; Installer VISE
ones by Switch Disk, or by the Install Location popup, set to the target.
Many of these games run only in 256 colours: the 68k machine starts in a
chosen depth with `--depth 8` (`test_image.py 7.6.1 games --depth 8`); the
PowerPC machine offers 32-bit only so far. Afterlife and Warcraft II's map
editor want their CD. The installer bakes name their target volume `Games` (`"target"`), so a
check for the target's name can't match the Install button. An image's
`place` can carry `launch` for a snapshot baked without one.

## The productivity disks

| Image | What | Boot with |
|---|---|---|
| `productivity-system-7.img` | AppleWorks 5.0.3, ClarisWorks 4.0v4, ClarisDraw 1.0v4 (68k), Corel WordPerfect 3.5e (with the 3.5e2 update), Microsoft Excel 4.0, Microsoft Office 98 (PowerPC), GraphicConverter 3.9.1, Acrobat Reader 3.01, FileMaker Pro 4.0 and Aldus Persuasion 3.0 (68k; personalised with the owner's serial numbers), Microsoft Works 4.0b (68k; Microsoft's shared tools in its folder) | `productivity-7.6.1`, 68k or PowerPC |
| `creative-system-7.img` | Kid Pix 2.5 (68k), Adobe Photoshop 4.0, Adobe Illustrator 6.0, Macromedia FreeHand 5.5 and Deneba Canvas 5.0.2 (68k; personalised with the owner's serial numbers) | `creative-7.6.1`, 68k or PowerPC |
| `creative-macos-8.img` | PowerPC, personalised with the owner's serial numbers: Adobe Illustrator 8.0 (its upgrade installer found the owner's Illustrator 6.0 on the bake's startup disk: base `tools-8.6-ai6`), Adobe Photoshop 5.5 (with ImageReady 2.0), Adobe PageMaker 6.5 (with the Acrobat 3.0 it installs: Reader, Distiller); Illustrator's and Photoshop's bakes run on an 832x624 screen (their `"args"`) | `creative-8.6` |
| `productivity-macos-9.img` | AppleWorks 5.0.4, Corel WordPerfect 3.5e, Microsoft Excel 4.0, Microsoft Office 98, GraphicConverter 3.9.1, Acrobat Reader 3.01, Microsoft Works 4.0b (68k) | `productivity-9.0.4` |
| `icons.img` | Custom icon collections: The Iconfactory's classic collection (its icons are 'icns', shown by 8.5 and later), MacUser's Custom Icon Pack IV, Nitrozac's icons from MacAddict #63 | any 7.x-9 boot disk |

The boot disks are the standard ones plus the apps' System Folder parts
(AppleWorks' translators, dictionaries and libraries). AppleWorks' 5.0.4
updater won't run before Mac OS 9, so System 7 gets 5.0.3. The installers
put each machine's own build on it; the merge makes them fat. First-launch
personalisation is typed (`{"type": "Mac Phoenix"}`). Word 5.1a
(`word-5.1a`, `"wip"`) doesn't install yet: see its note. Office 98 is its CD's
drag-install folder; its first launch asks for the CD key, which is left to
the user (`needs_serial`). Products whose installer takes a serial number
and can't be installed with the owner's serial are only on the Installers
disk: the QuarkXPress 4.0 upgrade is a `"kind": "stage"` bake (pinned media, no
snapshot; it wants a QuarkXPress 3.x to upgrade), and the bakes still `"wip"` are
staged the same way (Photoshop 3.0.5, whose bake rejects the owner's serial;
QuarkXPress 3.31, whose installer waits for a disk-insert event; FreeHand 8, whose
installer data is damaged). Canvas comes from its 5.0.2 CD. No
serial is typed for them, and serials that came inside an archive are left out
of it (a bake's `"exclude"` paths, `"Folder:Name"`, leave them off the Installers
disk too: Office 98's "Serial number" file). Photoshop 4.0 and 5.5, Illustrator 6.0 and 8.0,
PageMaker 6.5, FileMaker Pro 4.0, Persuasion 3.0, FreeHand 5.5 and Canvas 5.0.2 install with the owner's serial numbers
(`{"serial": ID}` steps), and keep what their installers and registrations
wrote about the owner's licence (registration data, preferences, installer logs:
the images are private, and Photoshop 4.0 won't start without its Pipeline
Preferences). Only what came from an archive's original owner is left out.

## The showcase disk

| Image | What | Boot with |
|---|---|---|
| `showcase.img` | Only software its makers released free: Corel WordPerfect 3.5e, NIH Image 1.62 (public domain), Glider PRO 1.1.2, Glypha III 1.0.2, Marathon 1.2, Hotline Connect Client 1.9.1 (PowerPC) | `7.6.1` / `8.6` / `9.0.4`; Executor on 8.6 with `--executor-ppc` (all six) |

For showing Executor off (executor/SHOWCASE.md), so nothing on it needs a
serial or a licence. NIH Image's archive is Compact Pro, which StuffIt
Expander 4 can't open, so its bake is a `copy` from the host's expansion.
Glypha III's zip holds its application as a bare resource fork
(`XtraStuf.mac`, copied off a CD without its Mac side). A media item's `"fork"`
(`{"type", "creator"}`) makes that into a Mac file. Glider PRO wants 256
colours. The others run in any depth.

## The internet disk

| Image | What | Boot with |
|---|---|---|
| `internet-macos-8-9.img` | MR Browser 0.39 (Macintosh Repository's own client: the classic 68k build, which runs on Executor too, and the PowerPC one, which needs CarbonLib; signing in takes an MR account's PIN), Hotline Connect Client 1.9.1 (the classic build, `HLclient19.Classic`, and the Carbon one), Serial MReader 0.03 with the Serial Box 2021-08 database (68k and PowerPC; an archive only: its serials are never used) | `8.6` / `9.0.4` |

Each is its archive expanded in the guest (MR Browser's 68k build is the
application in MacBinary, copied off the Media volume). MR Browser's files
are pinned by Macintosh Repository's direct URLs; Serial MReader's has none (MR's
downloads are a form POST, guests 10 minutes apart), so it is a local pin
carrying MR's page, file id and SHA1. Hotline's bake adds ten trackers to the one it ships with (hltracker.com),
through its own add-tracker dialog; the list was gathered on 2026-11-01 from
hlwiki, preterhuman and the Hotline fandom wiki and not probed, so some may
be gone. Both builds read it (`Data:Hotline Prefs`). Through the net bridge
(`--network socket`) Hotline lists hltracker.com's servers and connects to
them, and MR Browser reaches MR's API.

## The utilities disk

| Image | What | Boot with |
|---|---|---|
| `utilities.img` | Speedometer 4.0, MacBench 5.0 (PowerPC), TattleTech 2.84, Gestalt.Appl 2.7.9, Newer Technology's Gauge Series (Clockometer, Cache-22, RAMometer, SCSI Info, Slot Info) | any 7.x-9 profile |

Each is its archive expanded in the guest. What they report (2026-11-07;
Executor native = `tests/test_utilities_executor.sh`, the tab = the
`executor.web.site.*.utilities` cell / `executor/tests/web/tab_site.mjs`,
2026-11-03; the ROM machines dismiss alerts at once, so theirs were caught
by screenshots taken right after the launch):

| | Quadra 650, 7.6.1 | G3, 8.6 | Executor 7.6.1 (68k) | Executor 8.6 (PowerPC) | tab 7.6.1 / 8.6 |
|---|---|---|---|---|---|
| Gestalt.Appl: selectors | 111 | 158 | 68 (`--executor-ppc`: 73) | 81 | 59 / 65 |
| TattleTech: machine | runs | Power Mac 9500/9600 (67), 32-bit capable | exits at once (below); `--executor-ppc`: as the G3 | as the G3 | — / not in front |
| Clockometer | 68040, ??.?? MHz, hangs | "Unknown processor type" | 68040, about 630 MHz (`--executor-ppc`: as the G3) | as the G3 | |
| Cache-22 | "requires a PowerPC" | "Unknown processor type" | as the Quadra (`--executor-ppc`: as the G3) | as the G3 | |
| Speedometer 4.0 | splash until a click, then its registration screen | registration form | as the Quadra; Hardware Information as the Quadra but ROM $007C, 128K and the RAM Executor has | as the G3 (Power Macintosh, MC68020, PowerPC Math, Integral MMU), ROM and RAM as on 7.6.1 | |
| MacBench 5.0 | needs a PowerPC | licence | needs a PowerPC 601 | licence | — / quits at Cmd-. (its licence's Quit) |

Gestalt: the machine Executor says it is (romlib/gestalt.cpp) is the
Quadra 650 on 7.x with 68k code and the G3 with PowerPC code (8.x, or
`--executor-ppc`): machine type, CPU, FPU, MMU, addressing, hardware
attributes and clocks as each answers (`tests/guest/gestalt`, ctest
`gestalt_executor_*`). 7.5.5 with `--executor-ppc` keeps a 68k
architecture (its components' PowerPC side runs wild at boot) and so has
none of the Power Mac's own selectors. What the G3 answers that Executor
doesn't is mostly managers it hasn't got (QuickTime, QuickDraw 3D,
AppleScript, AppleTalk, the Communications Toolbox, Apple Guide, the PPC
Toolbox, the Dictionary Manager) and hardware (serial, sound input, power,
video); the ROM is none (`'romv'` 0x7C, `'rom '` 128K; INITs patch the ROM
by its version). The 8.6 differences, one reason each:
`tests/guest/difftest/expected/sys-executor-8.6.txt`.

Speedometer 4.0 runs every test on Executor, 68k and PowerPC. Its Color
QuickDraw test opens a window with a 256-colour palette (WIND/pltt 507)
for each test, and the palette stays in the heap after DisposeWindow, on
the Quadra too (Windows.DisposeWindowKeepsItsAutomaticPalette); its 1.5 MB
heap fills by the fourth or fifth depth. The Quadra's Toolbox survives a
full heap; Executor's does not yet everywhere (TENew, pattern data:
host code that doesn't check its allocations), so all five depths in one
session crash it now and then (`tools/bench/run.py` takes the rest in a
new session).

The benchmarks' numbers, every machine and core: docs/executor/Speed.md
(`tools/bench/run.py`).

TattleTech switches to its own resource file with `UseResFile` on a local
it sets only on its Name Registry path (Gestalt `'nreg'`, a PowerPC
architecture, `NameRegistryLib`): the G3 takes that path, and so does
Executor with PowerPC code (its Name Registry: the root and `Devices`);
on the Quadra the local is stack junk, not a file, and the call does
nothing; on Executor's 68k Mac the stack there is still zero, so it makes
the System file current, doesn't find its own `'tCFG'`, and quits
(2026-11-03). Left as the application's bug: no stack filling, no
special case for it; it runs on 8.6 and on 7.6.1 with `--executor-ppc`.

## CDs

Magazine cover discs, kept as they came: `provisioning/cds.json` lists
them (title, magazine, issue, date, publisher, notable contents, cover),
`media.json` pins each image and its cover scan (dir `images`, MD5 and
SHA-256, the archive.org item), and `provisioning/cds.py [--fetch]` checks
them (pinned digests, an HFS volume behind the partition map with the
expected name) and writes each record, `NAME.iso.json`, beside the image.
They mount as CDs on the ROM machines (`--cdrom`) and as read-only disks on
Executor (`--disk`); `tools/web/make_library.py` puts them in the web
library (the directory `executor/server` serves) with their covers.

| Image | Volume | What |
|---|---|---|
| `macaddict-016-1997-12.iso` | MacAddict16 | MacAddict #16, December 1997: Quake, Fallout and Photoshop 4.0 demos, Mac OS 7.6.1 Update, QuickDraw 3D 1.5.3, OpenDoc, SK8 |
| `macaddict-025-1998-09.iso` | MacAddict 25 | #25, September 1998: Mac OS 8.5 Preview Pack, Myth demo, QuickTime 3.0, Drive Setup 1.5 |
| `macaddict-058-2001-06.iso` | MacAddict 58 | #58, June 2001: Classic and early Mac OS X (Carbon) software, Marathon Rubicon |
| `macaddict-063-2001-11.iso` | MacAddict 63 | #63, November 2001: Alice, Aliens vs. Predator and Escape from Monkey Island demos, REALbasic 3.5 |

Toast made them all: an Apple partition map of 512-byte blocks, one
`Apple_HFS` partition. #16 has a second dump on archive.org
(`macaddict-cd-016`, 300 KB longer); its item has the sleeve scans, the
cover used here.

## The Installers disks

| Image | What |
|---|---|
| `installers-games.img` | every game bake's installer or archive |
| `installers-productivity.img` | the productivity bakes' installers, and those only staged: FreeHand 8, QuarkXPress 4.0 upgrade, Word 5.1a, Photoshop 3.0.5, QuarkXPress 3.31 |
| `installers-development.img` | System 7's: CodeWarrior Pro 4, MPW 3.4.2, ToolServer, the ASLM SDK, THINK C/Pascal, Symantec C++, MacPerl 5.2, MacPython 1.5.2, HyperCard, Frontier, ResEdit, Resorcerer, BBEdit Lite 4.1, ZTerm, MacsBug |
| `installers-development-macos-8-9.img` | Mac OS 8–9's: CodeWarrior Pro 7.2, MPW-GM, MacPerl 5.6.1, MacPython 2.3.5, BBEdit Lite 6.1.2 (one HFS volume can't hold both CodeWarrior CDs) |
| `installers-internet.img` | the internet bakes' archives: MR Browser 0.39 (68k and PowerPC), Hotline Connect Client 1.9.1, Serial MReader 0.03 |
| `installers-system.img` | System 6.0.8 to Mac OS 9.0.4, Open Transport 1.1.2, CarbonLib 1.6, Disk Copy, StuffIt Expander |

One per category (development in two), a folder per product (`"installers"` in
`provisioning/images/installers-*.json`), holding what its bakes gave the
guest in the form it got it (`installers.py`): Media volume items as
they were, an expand bake's archive typed for StuffIt Expander, floppies
as Disk Copy 4.2 images, and from a CD or another big volume a folder named
after it with only what the steps used (an installer's folder, the items
copied). They are the one kind of disk the host fills with software
itself, the same preparation a bake's Media volume gets: installers to
run, not installed software. Mount one beside any boot disk to run an installer by hand: one
that stops at a serial number, say. Every bake with media must be on one
(the build warns of any that isn't); `--list` shows when one is stale
(a bake or its media changed).

## Folder names

At the top of a data image there are only folders, each
`<Product> <version> ƒ` (`Marathon 1.2 ƒ`, `Microsoft Excel 4.0 ƒ`, and the
categories `Languages ƒ`, `Tools ƒ`), placed with `take` + `as` or with
`to`; the build fails otherwise. Snapshots keep the names installers gave
them. Not renamed: `MPW` and `Interfaces&Libraries`, which MPW finds by
name, and the boot disks' System layout.

## bake.py

A bake runs in a guest booted from a copy of a base System, with a blank
volume (`{target}`, named `Install`) as the install target. Kinds:

| Kind | How |
|---|---|
| `install` | the product's installer, driven by `steps` |
| `expand` | `archive`: StuffIt Expander expands it in the guest (then any `steps`: a first launch) |
| `copy` | `steps` of `{"copy": {"from": ..., "to": "{target}:"}}` from attached CDs or disk images |
| `stage` | no snapshot: the media only, put on an Installers disk (an installer that stops at a serial number) |
| `derive` | a snapshot made on the host from other snapshots (`from`) |
| `os` | a System: its installer (and updaters) run by `steps` onto a blank target (`Macintosh HD`), then the guest restarts from it for any `first_boot` steps; the snapshot is the whole bootable volume |

`"machines": ["68k", "ppc"]` runs a bake on both machines
(`baked/parts/<name>@<machine>.img`) and merges the runs: files only one
has are kept, CFM code that differs becomes one fat file
(`provisioning/fat_cfm.py`; a classic 68k app and a PowerPC one too: the
68k build's resources plus the `cfrg`, the PowerPC code as the data
fork), aliases keep the first, anything else that
differs fails unless `"prefer"` says which run's file to keep.
Machines: `68k` (Quadra 650), `ppc` (G3), `se` (Mac SE) and `iici` (Mac IIci, colour; both System 6, so no
BridgeAgent; `launch`/`open` go through the Finder by name and Command-O,
`copy` drags the item onto the target's desktop icon, `quit` is
Command-Q, shutdown through Special > Shut Down; labels the Finder drew
before the text feed, or a window clips, are found in the draw log or
redrawn with Select All). A bake without `"machines"` runs on its base's (`bases.json`: 8.6 and
9.0.4 are PowerPC only), else on the 68k machine. A medium with `"as_is":
true` goes onto the Media volume as the MacBinary file it is, not opened on
the host: a self-mounting HFS+ image (CarbonLib 1.6) that only the guest
can mount. An `os` bake run from a System whose volume has the target's
name has its boot disk renamed `Bootstrap`. Scripted guests are capped at
640x480 (`--max-resolution`): 8.6 and later take the driver's largest mode
at their first boot. A bake's `"args"` can raise it (Photoshop 5.5 wants
832x624).

Steps (see `provisioning/guest.py`) click by name where they can: `/api/ui`
gives the front process's windows, controls, dialog items and open menus
from guest memory (the front process as BridgeAgent reports it). The text
feed sees 68k code's drawing only: a PowerPC-native installer's text (VISE
in MacPython-OS9) isn't there, and its recipe works from controls alone.

```json
{"launch": "Install 1:Installer"},
{"wait_for": {"button": "Continue…"}, "timeout": 90},
{"popup": {"text": "Easy Install"}, "choose": "Custom Install"},
{"click": {"text": "Open Transport for 68K Macintoshes", "front": true}},
{"check": {"text": "Selected size: 1,933K"}},
{"click": {"row": "System Software", "exact": true}},
{"check": {"button": "AppleScript 1.1.1", "value": 0}},
{"click": {"button": "Install"}}
```

What an app draws itself is found by its drawn text (`/api/text`):

* `{"popup": {"text": ...}, "choose": ...}` presses a popup where its
  current value is drawn (`{"button": ...}` for a popup control) and
  releases on the named item of the open menu.
* `{"click": {"text": ...}}` clicks a label; in the Apple and VISE
  installers' option lists that ticks the row's box.
* `{"click": {"row": ...}}` clicks at the start of the list row with that
  text: the left edge of the dialog user item holding it, plus `inset`
  (default 8). This is for a disclosure triangle, which has no text of
  its own.
* `{"type": "Mac Phoenix"}` types ASCII on a US keyboard into the field
  with the focus: a name, a serial number.
* `{"serial": "photoshop-3.0.5"}` types that product's serial number from
  the owner's serials file, `<storage>/serials.json` (private, mode 600,
  never committed; `MACPHOENIX_SERIALS` names another); `"field": "name"`
  or `"organization"` types those (the product's, else the file's
  `defaults`). The value stays out of the bake's key, its log, the web UI's
  annotations and `--do`'s answer; a screenshot taken while the field shows
  it (`shot`, a failure's `failed.png`) stays in the work directory. A
  missing or empty value stops the bake before a guest boots: `serial
  needed for ID`, exit status 3 (`--all`: `NO SERIAL`). Never a serial
  from an archive, a keygen or a crack.
* `{"check": ...}` makes a click prove itself. It fails the bake at that
  step unless the front window shows the text (`text`, exact or a
  prefix), doesn't start any string with `text_not`, or a control has a
  `value`. Recipes check after every option they set, using the
  installer's Selected size or the checkbox's value.

`offset` (relative to drawn text) and `[x, y]` points remain for
exploring. No recipe uses screen coordinates; an `offset` that is still
needed gets a `note` saying why.

**Watching.** Every bake and explore session prints a `watch:` URL: the
guest's web UI on this host's LAN address with `?view` (nothing you do in
the page reaches the guest). The step being run shows over the screen
(`/api/annotate`). `--port N` fixes the port, so the URL stays the same
between sessions. A system error alert on screen fails the step at once
(with a `bomb.png`), and `--abort` stops a session even mid-wait; edits to
`guest.py` apply to a running explore session from its next `--do`.

Working out a new bake:

```bash
python3 provisioning/bake.py NAME --explore --record   # boot with its media, leave the guest up
python3 provisioning/bake.py --do '{"look": "front"}'   # the UI + a half-size shot of the front window
python3 provisioning/bake.py --do '{"click": {"button": "Continue"}}'
python3 provisioning/bake.py --finish                    # capture, and save the steps (--record)
```

Floppy sets go on a "Media" volume and are mounted through the guest's
Disk Copy, so installers can eject and ask for them as on real floppies
(raw floppy images are converted to Disk Copy 4.2 first: `"dc42": true`).
A bake's key holds what its base *is* (`base_identity`: an os snapshot's
content hash, a built image's content: `build.content_identity`, its
definition and its snapshots' contents, not `FORMAT`), not the base
file's bytes: a rebuilt image differs in its dates alone, and neither that
nor a `FORMAT` bump may make every bake stale. An os bake leaves the Apple menu's Recent folders empty.

Several bakes can run at once (`--jobs`, default 3); scratch space is
`$MACEMU_STORAGE/work`. A bake marked `"wip"` is left out of `--all`.

## build.py

```json
{"label": "Development", "size_mb": 1024,
 "place": [{"snapshot": "mpw-3.4.2"},
           {"snapshot": "frontier-5.0.1", "take": "Frontier 5.0.1", "to": "Languages ƒ", "as": "Frontier 5.0.1 ƒ"},
           {"snapshot": "think-c-6", "take": "Development", "as": "THINK C 6.0 ƒ"}]}
{"base": "standard-7.6.1", "system_from": ["codewarrior-pro-4", "macperl-5.2.0r4"],
 "aliases_to": "dev-tools-system-7"}
```

A data image is a blank volume with snapshots' `:Items:` placed (`take` an
item, `to` a folder, `as` a new name); a boot image is a base System with
snapshots' System Folder parts, later ones replacing earlier ones and the
System's own files. Two snapshots placing the same file fail the build.
Beside each image, `<name>.img.json` records its snapshots and the apps to
launch as paths on the image (what `test_image.py` runs), plus the
definition's `title`, `tags` and `note` for the web UI's disk list.
Aliases point at the bake's target volume; those whose target is placed
are rewritten to where it landed, a boot image's System Folder aliases to
the data image named by `aliases_to`; a place's `"redirect"` ({old: new}
paths in the snapshot) follows a target an updater renamed after the alias
was made (CodeWarrior 7.2's IDE), and `"external_aliases": "drop"` leaves
out aliases to anything not placed (E.T.O. #22's documentation). On an
Installers disk, aliases into a CD staged as a folder point at the folder.
`build.py --list` shows each
definition's state.

## macfetch

See [Downloading classic Mac software](MacFetch.md) for discovery, pinning,
destination paths, verification and handling local-only media.

## Other tools

| Script | What |
|---|---|
| `containers.py`, `ndif.py` | read media: archives (unar), HFS images, CDs with partition maps, Disk Copy 4.2 and 6 (NDIF) |
| `aliases.py` | broken aliases on images, read from the HFS catalog on the host: `aliases.py dev-7.6.1 dev-tools-system-7`, `--all` (every image, looked up together); states ok, by-id, missing, external |
| `create_hfs.py`, `create_hfs_plus.py` | blank HFS / HFS+ images |
| `populate_disk.py` | copy everything in `~/storage/installers` onto an image (unar, MacBinary) |
| `hfs_bless.py`, `fix_hfs_header.py` | bless a System Folder; repair a volume header |
| `install_bridge_agent.sh` | BridgeAgent into an image's Startup Items, by hand (the emulator launches it from the Host volume instead) |
| `build_retro68.sh` | the Retro68 cross toolchain (host side) |
| `tools/mpw/mpw` | MPW's 68k tools in a headless Executor session (docs/MPW.md) |
