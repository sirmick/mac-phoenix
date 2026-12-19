# Executor compatibility queue, 17–18 December 2026

[CuratedQA.csv](CuratedQA.csv) tracks one row per title on the curated
disks. The 55 launch entries and 66 M1 targets overlap by 46 titles.
All 75 names were checked against their HFS catalogs. The System 7.5.3
demo already covered BBEdit Lite 4.1 and Bolo, so those two have no rank.

Rank is the next testing or repair priority. Data loss comes first, then
crashes, common document workflows and games with little coverage.
Media-dependent tests and recently verified workflows come later.
The Launch and M1 columns preserve the 16 December Chromium audit below.
An empty cell means no result in that suite. XPASS and XFAIL record
unexpected success and expected failure respectively. Current result
covers only the action and systems in the row. QUEUED means this pass has
yet to exercise that title. Keep the baseline columns intact when updating
the current result, systems, observations, next check and rank.

## 18 December arcade and strategy checks

Qt ran these tests at 800×600 on disposable direct HFS overlays with
keyboard and mouse input. Chromium M1 coverage remains at smoke level.

**Prince of Persia 2 on 7.6.1.** After the window breaks, hold Right
and Up. The prince left the first room and appeared at the left edge
of the adjacent tower scene. The jump fell short. Command-N restarted
the opening. This verifies movement and the room change only.

**Bubble Trouble on 8.6.** Use arrows to position the fish and Space
to push bubbles. Level 2 started at 2,206 points and level 3 at 5,160.
A temporary meter in Qt's audio push path measured the left channel
after resampling to 48 kHz. All 41 one-second intervals from mixer
seconds 930 through 970 had nonzero samples, including the transitions.
The host used a null playback device. Listening quality remains untested.

**Ares on 8.6.** Continue past the QuickTime warning, start Tutorial
Lesson 1 and follow the ship computer prompts. Exercise zoom, steering,
thrust, warp and both weapons. The results screen confirmed completion
in 7:27 with two simulated transports destroyed, zero losses and 30 points.

**Slithereens on 8.6.** Turn off Use Input Sprocket, confirm the arrow
keys in Configure Controls and start a one-player game. The green player
turned through the maze and the score increased. The high-score screen
confirmed 4,075 points on level 1. Level 2 remains unverified.

## 18 December game saves on System 7.6.1

Each Qt test used an independent direct HFS overlay and a new process
for the reload. The Chromium M1 checks exercise gameplay separately.
The December 16 launch and smoke results below remain the baseline.

| Game | Qt save and restart | Chromium M1 |
|---|---|---|
| Marathon Infinity | Use Command-Option-click on Begin New Game to select level 32. Save Checkpoint at the starting corridor's pattern buffer. Continue Saved Game restored the same view and the player moved on the map. | Start Ne Cede Malis, hold M to open the automap and press it again to return to the solo view. |
| Master of Orion | In the Klackon run, send the colony ship to the nearby red star and name the colony Astra. Save Outpost in 2304, reopen and advance to 2305. | Accept the setup defaults and verify Next Turn changes the map title from 2300 to 2301. |
| SimAnt Color | In Quick Game, let the black nest expand. Pause and save Burrow. Reload and resume to see activity in the tunnels. | Start Quick Game and open the colony status screen with Command-T. Use a local test name if prompted on the disposable disk. |
| SimEarth Color | Start Aquarium, save Reef at 27.5 million years and reload. The clock continued to 35.5 million years. | Start Aquarium and check for two distinct ages in the World Map title. |

The restored pattern buffer view, nest interior and terrain matched their
saved screenshot regions pixel for pixel. The Outpost data fork contained
both the homeworld name Kholdan and the new name Astra.

## 18 December publishing and illustration checks

Qt used a separate direct HFS overlay for each application at 800×600.
All three documents reopened after a process restart. Readback from
the committed overlay blocks provided a second check on the file contents.

Chromium M1 closes each saved document, waits for its title to disappear,
opens it by name and checks that the title returns. This covers FreeHand
on both systems and PageMaker and Illustrator 8 on 8.6. The browser
uses a text publication and simple rectangles. The checks below exercise
the richer Qt documents.

**PageMaker 6.5 on 8.6.** Place Flowers.tif from Extras > Tutorial >
Lesson 2 as an independent graphic. In Links Manager, select the file,
open Options and clear Store copy in publication. Save Botany and reopen
it. Links Manager showed the grayscale TIFF on page 1 as up to date and
the copy option remained off. The publication contained the source name
and the path to Lesson 2.

**FreeHand 5.5 on 7.6.1.** Group a rectangle and an ellipse, rotate the
group 30 degrees in the Transform palette and save Orbit. The rotated
shapes reopened as one group in the Inspector. The AGD1 data fork
contained Group, Rectangle and Oval records. File > Close uses
Command-Option-W.

**Illustrator 8.0 on 8.6.** Draw a closed path with three smooth anchors
and add Blue Horizon with the type tool. Save Horizon in Illustrator 8
format. The reopened drawing showed both objects. The saved layer
contained two cubic segments, a closing curve and the title split across
three text runs.

## 18 December development and artwork checks

These Qt runs used direct HFS and disposable overlays. The application
checks below go further than the Chromium M1 runs, which create and save
documents or compile the unmodified stationery.

**ResEdit 2.1.3 on 7.6.1.** Duplicate STR 128, save a longer value in 129,
then shorten it. ResEdit warned that the file was damaged even though both
strings were intact. Executor compacted the data and moved the map but
left the old tail. A Quadra 650 probe measured 352 bytes before and after
shortening in place, 343 after compaction and 319 after removing 129.
Executor now matches each length. The Qt document also has a one-byte
name list. Its 344-byte fork ended at the map and contained the Pascal
strings Original and Revised. Both reopened without repair.

**CodeWarrior Pro 4.** Use PowerPC on both 7.6.1 and 8.6. Create a
Standard Console C 68K project, Make and Run, then change Hello to
Greetings in HelloWorld.c and repeat. Both consoles printed the new
message. On 8.6 the project save dialog previously stalled when Qt
mounted Development first. Navigation Services called FindFolder for the
desktop on volume −1, got fnfErr and continued with an invalid name.
Qt now mounts the startup image first during direct boot. Application
disk order and startup volume identification by image are unchanged.

**Photoshop 5.5 on 8.6.** Draw an X on a transparent layer, select the
left half and choose Layer > Add Layer Mask > Reveal Selection. Reopen
after restart. Shift-clicking the mask restored the X and clicking again
with Shift hid its right half. The saved PSD contained two layers and a
separate mask channel (−2).

**Illustrator 6 on 7.6.1.** Drag three anchors with the pen, close the
path and move the top anchor with Direct Selection. The reopened artwork
retained the new curve. Its saved path included the edited endpoint
(324, 531). Chromium M1 now reads the toolbox and document from a single
window list so a Finder event between requests cannot replace either.

## 18 December productivity workflows

Qt used System 7.6.1, 800×600, 128 MiB and separate direct HFS overlays.
Each restart launched a new process on the same overlays. In ClarisDraw,
group a rectangle and an ellipse, save, move the group and save again.
After restart selecting one edge selected the pair and enabled Ungroup.
WordPerfect retained a bold heading and an italic paragraph through an
open, edit, save and restart. Persuasion played Compass in full screen
with North followed by South, including after a restart.

**Microsoft Works 4.0b chart labels.** Enter 12 and 18 in A1 and B1
and `=A1+B1` in C1. Change A1 to 25 and check C1 changes from 30 to 43.
Select A1:C1 and choose Tools > Create New Chart. The bars were correct
but the vertical axis showed format placeholders. Works passed
`###','###','###','###','###','##0.0` to the Script Manager. Parsing
the first quoted comma as a suffix left the remaining digits as literal
text. Executor now places separators relative to the rightmost integer
digit after rounding and padding. A field overflow returns status 8 and
leaves the destination unchanged.

Use the Quadra 650 ROM with the MAME 68K core and a copy of
`productivity-7.6.1.img` for reference. The plain system lacked the OLE
support files and the UAE run showed N/A instead of a plotted series.
The MAME chart and the reopened Qt chart both showed 0.0 through 43.0
in steps of 4.3. A guest probe comparing 24 formats at seven values each
matched the MAME reference for all strings and statuses.

Chromium M1 passed all four titles on 7.6.1 and 8.6. It checks the Works
chart labels at the bottom, middle and top in addition to the existing
document checks. The restart and slideshow checks above were done in Qt.

## 18 December game workflows

Tested the curated disks in Qt at 800×600 with 128 MiB and separate
direct HFS overlays. Restart means a new Qt process using the same data
directory. The 68K games used 7.6.1 and the PowerPC games used 8.6.
Chromium M1 also verified that building a SimTower lobby debited funds
and ran smoke checks on the other four. Save and reload results below
are from Qt.

**Civilization II.** Start a small world and accept Warlord. At the next
dialog the game calls SectRect with (6,6,7,4) and (0,0,132,116) in
top, left, bottom, right order. Executor returned false with a width of
−2. The guest subsequently overwrote its stack with repeated $29 bytes.
A Retro68 probe on the Quadra 650 returned false and four zeros for
inverted, zero-width and edge-touching rectangles. The fixed Executor
matched all five probe cases, including a positive intersection.
Founded Cardiff in 4000 BC and reloaded Cardiff.sav in 3950 BC.

**Marathon 2.** Command-Q during Waterloo Waterpark reached MenuKey with
a shortcut in a submenu without a path to the menu bar. The search now
returns no selection for a missing parent or a cycle. The regression also
checks a reachable submenu. To repeat the save test, Command-Option-click
Begin New Game, choose level 14 and use Tab at the pattern buffer in the
starting corridor. Continue Saved Game restored the same panel and map
after restart. This tests a checkpoint independently of campaign progress.

**SimTower.** Build a ground-floor lobby, save Skyline and restart.
Launching while the Finder shutdown warning was present could reach
DrawDialog with no item list. Dismissing the warning crashed the host.
DrawDialog now draws controls and skips missing items. The saved lobby
reopened with $1,838,000 and the simulation reached the weekend.

**Lemmings and Escape Velocity.** Assign diggers on Just Dig! and check
that the second level starts. In Escape Velocity buy ten tons of food
on Levo at 120 each, leave, quit and relaunch. The pilot retained the
cargo and 8,800 credits. Selling on Levo restored 10,000 credits.

### Second game pass on 7.6.1

**Warcraft II v.1.22.** The curated disk has the application and data.
Single Player needs the CD. Use [macfetch](../MacFetch.md) to search
for `Warcraft_II.toast` and fetch the exact archive `Warcraft_II.toast_.sit` (MD5
`fa362de4b5d66550c40797e5d7ae628b`). Extract with unar and add
`--cdrom "Warcraft II.toast"` to the Qt launch. Check for the volume
Warcraft II CD. In the human campaign at Hillsbrad, have a peasant
build a farm. Save via the game menu, restart with the CD, then Load
from the game menu. Snowfarm restored the new farm at 400/400 with
500 gold and 750 lumber. The regular Chromium smoke check uses no CD.

**Glider PRO and Prince of Persia.** Qt and the web tab passed raw ADB
codes straight to the Event Manager. Right Arrow ($3C) acted as right
Shift, leaving GetKeys without the virtual Right bit ($7C). The Phoenix
child already translated these codes. All three now translate once in
`executor_host::key`. The guest keyboard test compares the four arrow
characters on the Quadra and Executor. In Slumberland, holding Right
moved the glider from Welcome to Come As You Are. Chromium M1 checks the
room title and also accepts Koo-Koo if the glider has moved on. In Prince
of Persia, run right to the lower ledge, then back left through the loose
floor. The next room showed two health points out of three.

**Monkey Island.** Enter the Scumm Bar, wait for the cook to leave the
kitchen and pick up the meat from the table. Save with Game > Save,
restart Qt and use Game > Open. Galley restored the kitchen and the
meat in inventory. Chromium checked startup for this game and Prince
of Persia.

## 18 December follow-up

**HyperCard stack persistence fixed on 7.6.1.** Create a stack, add a
second card, name it 42, quit and restart. The old build wrote 2 at byte
44 of the STAK header and a new CARD block at file offset 4928. PBWrite,
PBFlushFile and close reported success. The committed image still had
a count of 1 and a FREE block there. The first card was intact.

In `hfs/hfsFile.cpp`, PBReadWrite sent the changed sectors to the image
but in-place writes did not schedule a sync. Allocating space or changing
the catalog happened to schedule one. A later flush could therefore skip
the image entirely. Nonempty writes now mark the volume for its next sync.
The overlay format and flush boundaries are unchanged. The ImageIO test
overwrites one byte at a time and verifies both explicit flush and close.
Qt now reads back both CARD blocks and the name of card 2 after restart.
Chromium with local storage returned 2 after a reload.

**Photoshop 4.0 Open after Save fixed.** The guest privilege violation
at $91460000 occurred before the Open dialog appeared. The Save popup
left 17 entries in MENU 10000. Open reused that handle and added 22,
so CountMItems returned 39. At index 23 the format lookup returned nil
and the guest made an indirect call through it. The last completed trap,
SetControlValue, was a clue to the menu, not the faulting instruction.

CloseWindow used to free raw control handles after destroying the window
regions. That skipped the control definition's disposal message. It now
calls KillControls while the owner still has a usable port, palette and
regions. The auxiliary control list returns to its starting state in the
native test. Qt reopened flat and layered files on 7.6.1. Chromium reopened
a saved PSD on both 7.6.1 and 8.6. Check custom controls if another program
regresses on window close.

**Avara local start fixed on 7.6.1.** The 68K glue pops its return address,
points A0 at two output pointers on the stack, executes `700D A0DD`, then
removes eight argument bytes and stores the word result. A Quadra probe
with both outputs initialized to $A5 returned notLoggedInErr (−923) and
left both untouched. Executor now implements that no-login case, without
exporting the 68K glue signature to InterfaceLib. Starting Training Grounds
works locally. This does not implement network login or multiplayer.

**ClarisWorks overwrite fixed.** During a cross-folder exchange HFS
left open forks pointing at the old parent, so close could fail with
−127. Qt now reopens three revisions across a restart on 7.6.1 and 8.6.
The second revision had 3637 data bytes and 462 resource bytes on both.
Chromium reopened both lines on each system. The new M1 target uses the
New Document dialog's OK item and checks two save and reopen cycles.
The native regression checks both fork contents and the old document.

**Canvas 8.6 save fixed.** Canvas disposed the active graphics device
between preview icons. Executor now switches to the main device before
freeing that device. Qt saved and reopened a drawing twice with the
default previews. M1 checks the full Canvas window title on both systems.

**Canvas Save and FileMaker Find fixed on 7.6.1.** Both failures started
during Command-S (Sort in FileMaker). Executor cached the address of a
shared KCHR resource. Once unlocked, its data could move while the cached
address stayed behind. In Canvas the S key translated to zero on release
and kept repeating. In FileMaker the map moved down 16 bytes and Shift-Z
produced 6. Removing fonts or extensions changed whether the bug appeared.

The Quadra reference used a bootable 7.6.1 image and copies of the same
application disks, without installing their additions. ExpandMem+$0E
pointed to $20970 throughout Save As and Sort/Find. All 1,422 bytes there
matched Executor's original keyboard layout. Executor now keeps the active
layout in a separate system heap block for both the Script Manager and
ExpandMem. Opening and closing resource files leaves it in place.

With all disk additions installed, Qt saved and reopened recttest with a
rectangle and an ellipse. FileMaker reopened two records, sorted Bob first
and found Zoe alone. Chromium M1 verified Canvas Save on both systems and
FileMaker record entry on 7.6.1. Find was exercised in Qt and on the Quadra.

## First seven workflows before the fixes

Tested at 0fc09a54f using Qt at 800×600, scale 2, with fresh direct HFS
overlays, the selected disk's additions and 128 MiB RAM. The ClarisWorks
Chromium checks used local browser storage. Canvas 8.6 also reproduced
in the browser M1 test. Use disposable files for overwrite tests.

1. **ClarisWorks 4.0v4 loses data.** Save a word processing document on
   Productivity, close it, reopen it, append a second line, save, close
   and reopen. Qt and Chromium reported “Unexpected end of file” on both
   7.6.1 and 8.6. In Qt both files had zero-byte data forks and 462-byte
   resource forks. On 7.6.1 this also happened without the intermediate
   close. The trace shows FSpExchangeFiles returning noErr. Compare the
   temporary file and destination forks before and after that call.
   **Save As with a fresh name** preserved both revisions in the 7.6.1
   Qt control. AppleWorks 5.0.3 and Excel 4.0 both retained edits on 7.6.1.
2. **Canvas 5.0.2 crashes on Save on 8.6.** Draw a rectangle and save
   with the defaults. Both stacks lead from NewGWorld through NewGDevice
   to NewPixMap. In Qt, clearing only **Use Preview Icon** allowed the
   document to reopen. Clearing only **Create Preview** still crashed.
   On 7.6.1, disabling both let the drawing reopen under a garbled name.
3. **Avara aborts on 7.6.1.** Click Not Yet at the shareware notice.
   Native Qt confirmed the earlier PPCDispatch failure below.

Kid Pix and Maelstrom passed their specific Qt exercises. The CSV records
what was checked and what remains, including save replacement in Kid Pix.

---

# Executor curated library audit, 16 December 2026

Chromium on Linux, Release WASM with Skia, based on 97c822b8 with the
QuickDraw, provisioning and test changes through 3accdcc20.
The library contained 55 launch entries. The separate M1 suite exercised
66 targets. Each row below counts application and System pairs.

| System | Workflow passed | Game smoke only | Known limitation | Failed |
| --- | ---: | ---: | ---: | ---: |
| 7.6.1 | 20 | 23 | 2 | 1 |
| 8.6 | 24 | 13 | 2 | 1 |
| Total | 44 | 36 | 4 | 2 |

The first CTest session was interrupted after 65 results. A fresh run
in smaller groups covered all 86 pairs. Focused reruns replaced earlier
results after fixes to the tests. Generic game checks were reclassified
as SMOKE. The runner now writes each result to M1_RESULTS immediately.
Use the status field for coverage. The legacy ok field includes expected
stops. A worker failure overrides an expected stop or a changed frame.

## Where to resume

- **Avara, 7.6.1, FAIL.** The roster stays on screen after the worker
  aborts on PPCDispatch ($A0DD) selector $0D. Capture the same interaction
  on the Quadra and measure the arguments, result and side effects before
  adding a selector. This is the Program-to-Program Communications Toolbox.
- **Canvas 5, 8.6, FAIL.** The save path hits a WASM memory access out of
  bounds in C_NewPixMap via C_NewGDevice and C_NewGWorld. The former
  expected save timeout masked that exception. Trace the device and
  current port at entry and compare with the native build.
- **Canvas 5, 7.6.1, KNOWN.** Its palette draws again after fixing
  ditherCopy shrinking a 32-bit GWorld. Save As remains open with
  garbled filename text. Check the dialog against the Quadra.
- **Other KNOWN stops.** Pathways into Darkness asks for the manual.
  Ferazel's Wand asks for its CD. EV Nova requires QuickTime 3 or later.
  The curated 8.6 boot disk still omits those components.

The separate launch check ran all 78 entries across their declared
Systems, including pairs outside the CTest site selection. 73 passed,
including five previously expected failures. Four expected failures
remained (CodeWarrior on 68k 7.6.1, Word 98 at Office First Run, EV Nova
and Ferazel's Wand). MacBench stopped at its license agreement. The
CodeWarrior workflow enables PowerPC on 7.6.1 and runs the compiled
console program successfully. Hotline and TattleTech both display a
one-item File menu. The old large sampling box missed that menu.

## What the tests establish

- BBEdit Lite 4.1 saves on the Development disk, quits, reloads the tab,
  reopens the file and draws the original text on both Systems. A
  deliberately incorrect text expectation failed with the file open.
  Most other saves still only check the new window title.
- Photoshop 4 on 7.6.1 stopped with noCodecErr (-8961) building its
  preview. Restoring just QuickTime™ to a copy of that boot disk allowed
  the save. The new library recipe reproduced the fix.
- SimTower builds a lobby and checks the debit. SimCity 2000 reaches
  Start New City after local personalization in the temporary overlay.
  A blank name previously produced a failure window that passed the
  pixel check. Lemmings reached the first playable level.
- SMOKE means a screen change and basic liveness checks. A-Train and
  Civilization II stopped at setup, Marathon Infinity showed credits
  and SimEarth still displayed No Game in Progress. EV Override's ship
  screen was monochrome. These need title-specific input and state checks.
- All 84 focused native tests passed, including the new dither regression,
  ROM and Executor QuickTime tests and the 9.0.4 differential probes.
  Nine browser checks passed for disks, volume sync, persistence, stdio,
  HiDPI, AppleWorks and library details. No hardware board was tested.

## Reproduce

Use a staging copy of the provisioned library. Set `LIBRARY` to its path.
Rebuild the 7.6.1 disk in that copy with
`tools/web/make_library.py "$LIBRARY" --only boot-7.6.1.img --force`.
Existing images are cached by source image timestamp. Keep the old disk
and any associated overlays together.

With a configured WASM build, set NODE_PATH to the directory containing
Playwright and CHROMIUM to the browser executable. Point the CMake
setting EXECUTOR_WEB_LIBRARY at the staging directory for CTest. To
reproduce the Avara failure alone, run the following command.

```bash
export M1_SHOTS="$(mktemp -d)"
export M1_RESULTS="$M1_SHOTS/results.jsonl"
M1_LOG=1 M1_APPS=Avara node executor/tests/web/tab_m1.mjs \
  build-wasm/executor/frontends/wasm \
  "$LIBRARY" 7.6.1 games-68k.img
```

For Canvas use `M1_APPS='Canvas™ 5'`, `8.6` and `creative.img`.
The launch check uses tab_site.mjs and the disk record's launch list.
The workflow check uses tab_m1.mjs and its own TARGETS.

## Closeout checks

Both Release builds succeeded. The workflow matrix above was run
separately from these standing suites. The initial CTest runs and the
individual reruns gave the following results.

| Suite | Passed initially | Failed initially | Skipped | Disabled | Rerun |
| --- | ---: | ---: | ---: | ---: | --- |
| Native | 685 | 2 | 2 | 1 | Both passed |
| WASM excluding M1 | 491 | 2 | 8 | 1 | Both passed |

- The 7.6.1 G3 Open Transport test and the Chromium 8.6 input test
  passed individually. Both have a history of intermittent failures.
- Firefox 8.6 input timed out. The cached browser directory had a stale
  lock symlink. It passed with PLAYWRIGHT_BROWSERS_PATH pointing to a
  clean copy of the same browser revision without the lock files.
- The Retro68 symbol check failed in isolation too. OTBind was present.
  Under pipefail, grep -q exited after its match and nm sometimes
  received SIGPIPE. The check now consumes the full list and passed five
  consecutive runs after the fix.
- All 28 client unit tests and the standalone Go server tests passed.

The 18 December follow-up above supersedes these historical failures.
For current priorities use the ranked CSV at the top of this file.
