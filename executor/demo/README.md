# MacPhoenix demo disk

## Public browser demos

[Finder](https://sirmick.github.io/mac-phoenix/?finder) starts System 7.5.3.
Open **MacPhoenix** for the applications and games. The browser fetches the
[100 MiB system disk from Infinite Mac](https://github.com/mihaip/infinite-mac/blob/d7bb2575f69eacf02f26bf67838f975e1bde7840/Images/System%207.5.3%20HD.dsk)
and checks its SHA-256 against `library.json`. The demo ZIP contains no
Apple system disk. Choose **Special → Shut Down** before closing Finder.

[Classic](https://sirmick.github.io/mac-phoenix/?classic) boots Executor’s
own System. Each edition needs its own apps disk. When we shared one,
Finder’s changes prevented Classic from booting. Saves follow the disk
digest and browser origin. Export them with **Disks → Download** before
clearing site data or changing the base image.

### Release handoff · 18 December 2026

The [Pages workflow](../../.github/workflows/demo.yml) verifies and deploys
[demo-ac410acd2](https://github.com/sirmick/mac-phoenix/releases/tag/demo-ac410acd2).
The merge into main and subsequent cache fix did not redeploy Pages.
The release includes the Shared Library Manager fix that lets the unmodified
disk boot. Chromium launched both editions in one profile. At 1.5 device
pixel ratio, Auto chose 1116×540 and HiDPI displayed 2232×1080 device pixels.

On main, all 62 browser checks passed across runs. The 7.6.1 Photoshop
save test needs the [updated QuickTime image](../../docs/executor/CuratedQA.md#reproduce).
The separate PowerPC ROM test timed out after `tcp_nonblocking` on repeated
runs ([issue 66](../../docs/executor/STRAGGLERS.md)). Resume with
`ctest --test-dir build -R '^ot_retro68_ppc_rom_761$' -V` and compare
the async TCP callback with the passing 9.0.4 ROM run.

## Locally assembled editions

The private **Finder showcase** runs System 7.5.3. Double-click **Start Here**
at the upper left to open the desk. Close the window or press Command-Q
to return to Finder. SimpleText replaces Files on the Apps page.

The two Apple-free builds use Executor's own System and Browser. The
default is a 16 MiB disk. Add `--showcase` for a 32 MiB disk with the
expanded collection. None of the builds requires an Apple ROM. The [launcher](desk.c) is an ordinary 68k
application built with Retro68. It uses QuickDraw and TextEdit and starts
the other apps through LaunchApplication. Keep the volume name MacPhoenix
and the application folder names intact. The desk looks up absolute paths.

Click a tile, use the Desk menu, or press the arrow keys and Return.
Quit an application with File > Quit to return to the desk.

- **Note Pad** edits Documents > My Note, a single 8 KiB text file.
  Save before closing the tab. Back saves the note too.
- **NIH Image** opens the [public-domain imaging program](https://imagej.net/ij/nih-image/about.html).
  Choose File > Open and select Orbit.tif, a generated interference pattern.
  Only the application is copied from its archive.
- **GnuChessMac** opens a chess board. Select Players > Human vs Mac
  for a computer opponent.
- **MacGnuGo** starts with a menu bar. Choose File > New to set up a game.
- **Files** opens Executor's original Browser. Its initial godata.sav
  lives alongside it in the System Folder.

## Expanded showcase

The eight extra packages come from the [showcase table](../SHOWCASE.md#5-the-software).
Place their original archives in the same directory as the basic collection.
The builder includes the supporting files, original notices and a
[guide](Showcase.txt) in Documents > Read Me. Use the Apps and Games buttons or
Tab to switch. Note Pad and About remain accessible on both pages.

| Apps | Archive | Try |
| --- | --- | --- |
| BBEdit Lite 4.1 | `bbedit_lite_4.1.sit` | Use ⌘N for a second document and ⌘W to close it |
| MathPad 2.5.2 | `MathPad_2.5.2.bin` | Type `2+3`, press Return and use ⌘R to evaluate |
| SoundApp 2.4.3 | `SoundApp_Fat.sit_.hqx` | File > Play and select the generated Chimes.wav |
| Disinfectant 3.7.1 | `Disinfectant371.bin` | Browse the historical manual |

| Games | Archive | Try |
| --- | --- | --- |
| Scarab of RA 1.4 | `scarab_of_ra.sit` | Explore the pyramid |
| Bolo 0.99.7 | `bolo-0997.hqx` | Choose Practice for single-player |
| Continuum 1.03 | `Continuum.sit` | See the 15-day evaluation terms |
| Moria 1.1.1 | `Moria.SIT` | Create a character, save and use File > Open to resume |

In Moria's Open dialog, click Cancel or press Command-period. The Apple-free
showcase ignores Escape here.

These programs retain their original licensing and trial conditions.
No paid abandonware or Apple System image is bundled. Do not infer
permission for public hosting or commercial distribution from the fact
that a program was available at no charge.

## Finder edition

Pass `--finder /path/to/System7_5_3.img` to the same builder command below.
This implies `--showcase`. It accepts the exact local image identified by
SHA-256 in [the System notes](../SHOWCASE.md#1-a-system). The builder
creates a new HFS volume, copies the selected System components and
SimpleText, retargets the Control Panels alias and omits the extra HyperCard
and Scriptable Text Editor folder. Use the new disk only for private testing.
No Apple software is included in this repository.

Double-click **Documents > Read Me** in Finder to open BBEdit Lite or
**Documents > My Note** to open SimpleText. Click Back in Note Pad before editing
its file in SimpleText so an older copy won't overwrite your changes.

Use **Special > Shut Down** in Finder before reloading for a clean boot.
Reloading a running Mac can trigger System 7.5.3's improper shutdown alert.
Click OK to continue. The browser test exercises both paths.

## Assemble privately

Use Python 3.11+, Pillow, hfsutils, unar/lsar, CMake, Ruby and the Retro68
68k toolchain with the Multiversal headers generated from this tree.
Set RETRO68 to the toolchain prefix if it isn't
`~/opt/retro68/build-ppc/toolchain`. The builder checks the SHA-256 digest of every input archive and requires a fresh output path.

The [showcase table](../SHOWCASE.md#5-the-software) links to the original
NIH Image 1.62, GnuChessMac 4.0 and GnuGo MacPack 0.5 packages. Put
`nih-image162_fat.hqx`, `gnu-chess-mac-40.sit` and `gnu-go-05.hqx`
in the archive directory. Supply the [Mac chess sources](https://archive.org/download/Macintosh_Garden_Games_2020_G/gnu-chess-mac-40-src.sit)
and [GNU Go 2.6](https://ftp.gnu.org/gnu/gnugo/gnugo-2.6.tar.gz)
in the source directory. These two archives go into Sources on the disk.
MacGnuGo's port sources, patches and README_code stay in its original
folder. The games retain their COPYING files. Review source completeness,
toolchain terms and notices before any public distribution.

From the repository root, with the archives and sources described above.
Append `--showcase` to the disk builder command for the expanded edition.
Both builds use the same launcher. It detects Documents > Read Me at startup.

```sh
out=$(mktemp -d)
python3 tools/web/make_demo_disk.py "$out/MacPhoenix.img" \
    --archives "$HOME/storage/public/showcase" --sources private/demo/source
build/executor-desktop --direct-system --system "$out/MacPhoenix.img" --data "$out/state" --scale 2

bash tools/web/make_site.sh "$out/site" build-wasm
python3 tools/web/static_library.py "$out/site" "$out/MacPhoenix.img"
node executor/tests/web/tab_demo.mjs build-wasm/executor/frontends/wasm "$out/MacPhoenix.img" "$out/shots"
```

Use a build containing the direct Browser boot support. Serve the private
site on localhost or HTTPS and open
`index.html?local=1&system=MacPhoenix.img&scale=2`.
The [browser test](../tests/web/tab_demo.mjs) runs its own loopback static
server, clicks the actual launcher, saves and reopens a note across reload,
opens Orbit.tif and both boards, and checks the return to the desk.
The Finder run also copies text from BBEdit into SimpleText, saves it on
the desktop, reopens it by double-clicking the new icon, and checks the
next boot after Shut Down. Rebuild the disk to pick up Note Pad changes.
