# MacPhoenix demo disk

A 16 MiB writable HFS image for direct boot on Executor. This is a
private test build. No Apple ROM, System, Finder, extensions or installer
snapshots are required. The [launcher](desk.c) is an ordinary 68k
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

## Assemble privately

Use Python 3.11+, Pillow, hfsutils, unar/lsar, CMake, Ruby and the Retro68
68k toolchain with the Multiversal headers generated from this tree.
Set RETRO68 to the toolchain prefix if it isn't
`~/opt/retro68/build-ppc/toolchain`. The builder checks all five input
SHA-256 digests and requires a fresh output path.

The [showcase table](../SHOWCASE.md#5-the-software) links to the original
NIH Image 1.62, GnuChessMac 4.0 and GnuGo MacPack 0.5 packages. Put
`nih-image162_fat.hqx`, `gnu-chess-mac-40.sit` and `gnu-go-05.hqx`
in the archive directory. Supply the [Mac chess sources](https://archive.org/download/Macintosh_Garden_Games_2020_G/gnu-chess-mac-40-src.sit)
and [GNU Go 2.6](https://ftp.gnu.org/gnu/gnugo/gnugo-2.6.tar.gz)
in the source directory. These two archives go into Sources on the disk.
MacGnuGo's port sources, patches and README_code stay in its original
folder. The games retain their COPYING files. Review source completeness,
toolchain terms and notices before any public distribution.

From the repository root, with the archives and sources described above:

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
