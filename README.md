<img align="right" src="client/machines/executor.png" width="112" alt="">

# MacPhoenix

Run classic **68k and PowerPC Macintosh software** on a modern computer.
Use **Executor** to run applications without a Mac ROM, or boot a **Mac SE,
IIci, Quadra 650 or Power Mac G3** from its ROM and use it in your browser.

## [▶ Launch System 7.5.3 with Finder in your browser](https://sirmick.github.io/mac-phoenix/?finder)

Double-click **MacPhoenix** on the desktop to explore the apps and games.
Toggle **HiDPI** to see Executor redraw Finder’s menus and labels at 2×.

[![System 7.5.3 running in MacPhoenix with the apps disk open. Click to launch Finder.](executor/docs/showcase/finder-753-demo.png)](https://sirmick.github.io/mac-phoenix/?finder)

Your browser downloads the 100 MiB [System 7.5.3 disk](https://github.com/mihaip/infinite-mac/blob/d7bb2575f69eacf02f26bf67838f975e1bde7840/Images/System%207.5.3%20HD.dsk)
directly from [Infinite Mac](https://infinitemac.org/). Changes stay in this browser.
Choose **Special → Shut Down** before closing the tab.

**[Try Executor Classic without an Apple disk](https://sirmick.github.io/mac-phoenix/?classic)** · [Download Classic for offline use](https://github.com/sirmick/mac-phoenix/releases/download/demo-808506085/MacPhoenix-Site.zip) (11 MB)

[Get started](#get-started) · [Screenshots](#screenshots) · [What works](#what-works-in-executor) · [Compatibility](#compatibility) · [Documentation](docs/README.md)

## High DPI for Classic Mac!

**Apple’s Mac OS 8.6 Finder, running in a browser tab without a Mac ROM.**
Executor runs the original Finder from your System Folder. Finder sees a
640 × 480 screen, while Executor draws it at 1280 × 960.

[![The same Finder window with doubled pixels on the left and HiDPI QuickDraw on the right](executor/docs/showcase/finder-compare.png)](executor/docs/showcase/finder-compare-full.png)

**Left** · The original Mac pixels doubled in size.<br>
**Right** · Executor’s C++ Toolbox redraws the menus, window controls and
labels at 2×. The bitmap icons, text layout and click targets stay in place.

[Compare both desktops at full size](executor/docs/showcase/finder-compare-full.png)

[![Mac OS 8.6 Finder in Executor at 2×, showing the System Folder and the Finder application](executor/docs/showcase/finder-86-2x.png)](executor/docs/showcase/finder-86-2x.png)

<details>
<summary>See the same comparison in BBEdit Lite</summary>

![BBEdit Lite with doubled pixels on the left and Executor’s 2× drawing on the right](executor/docs/showcase/compare-1x-2x.png)

</details>

[How HiDPI QuickDraw works](docs/executor/HiDPI.md) · [Try the software showcase](executor/SHOWCASE.md)

## Get started

[Executor Classic](https://sirmick.github.io/mac-phoenix/?classic) includes Note Pad, NIH Image, GNU Chess and GNU Go on Executor’s own System.
No Mac ROM or extra disk image required. Changes stay in your browser
profile. Use **Disks → Download** to keep a copy.

<details>
<summary>Run the downloaded demo locally</summary>

Extract the ZIP and run this command inside the extracted folder
(use `py -3` instead of `python3` on Windows).

```sh
python3 -m http.server 8091 --bind 127.0.0.1
```

Open [the demo](http://127.0.0.1:8091/) in Chromium or Chrome.

</details>

| Choose a setup | Where the Mac runs |
| --- | --- |
| [Executor desktop](#executor-on-the-desktop) | On your Linux or Windows computer. Start here if you have an application disk. |
| [Executor in a browser tab](#executor-in-a-browser-tab) | WebAssembly runs in the tab. Keep changes in the browser or on the Go server. |
| [MacPhoenix ROM machines](#boot-a-mac-from-its-rom) | On a host you control. Your browser streams the screen and sound. |

Executor includes its own System and launcher. Bring an application disk or
follow the [guide to 18 classic titles](executor/SHOWCASE.md). For a local Finder
setup, supply a disk with an Apple System Folder. Mac ROMs, Apple system
software and commercial applications are separate from this repository.

### Executor on the desktop

Build from source on Ubuntu 24.04. For other platforms see the
[build guide](docs/Install.md) and [Windows instructions](executor/README.md#windows).

```bash
sudo apt install build-essential cmake pkg-config git libssl-dev zlib1g-dev libyuv-dev qt6-base-dev
git clone https://github.com/sirmick/mac-phoenix.git
cd mac-phoenix
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_NET_BRIDGE=OFF
cmake --build build -j4 --target executor-desktop
./build/executor-desktop
```

On first launch, you’ll see a blue desktop and a single disk named **executor**.
Open **Disks → Add Image…** or drop a disk image on the window, then tick it
to mount it. Executor saves changes in a separate overlay. To get the sharp
text shown above, [build with Skia](executor/SHOWCASE.md#3-the-desktop-application)
and turn on **HiDPI**.

![GNU Chess and Scarab of RA running in Executor at 2×](executor/docs/showcase/games-2x.png)

### Executor in a browser tab

For a setup like the live demo, follow the [static hosting guide](executor/web/README.md#serve-static-files).
The browser saves changes in the current profile for that site.
Use **Disks → Download** before clearing site data.

The [standalone server](docs/executor/Standalone.md) is a single Go program
that serves the WebAssembly build, reads disk images on demand and stores
your changes. The first browser to connect owns the session until the server
stops. [Build the tab and server](executor/SHOWCASE.md#4-in-a-browser) with
Emscripten and Go 1.24 or later.

```bash
./executor/server/executor-standalone --images ~/MacDisks --open
```

Choose a System and insert disks from the **Disks** panel. You can switch on
PowerPC for applications that need it. [Disk library and backups](docs/executor/WebSite.md)

### Boot a Mac from its ROM

MacPhoenix runs on the host. Your browser receives video over WebRTC, sends
keyboard and mouse input over a WebSocket and can play sound over Opus.
The client falls back to WebSocket images or HTTP polling when needed.

| Mac | ROM | Guest Systems |
| --- | --- | --- |
| SE | 256 KB | 6.0.8, monochrome |
| IIci | 512 KB | 6.0.8, colour |
| Quadra 650 | 1 MB | 7.1 (IIci machine ID), 7.5.5, 7.6.1 |
| Power Mac G3 | 4 MB | 7.5.5, 7.6.1, 8.6, 9.0.4 |

From the Ubuntu checkout above, add the video and audio codecs and build the server.

```bash
sudo apt install libopenh264-dev libvpx-dev libwebp-dev libopus-dev
cmake -S . -B build
cmake --build build -j4 --target mac-phoenix
./build/mac-phoenix --audio
```

Put ROMs in `~/storage/roms/` and disks in `~/storage/images/`. Open
[the local web UI](http://localhost:11000/), pick a profile in **Settings**
and press **Start**. Existing Basilisk II and SheepShaver disk images work too.
Anyone who can reach the server can control the Mac. See the
[deployment guide](docs/Deployment.md) before giving it network access.

<details>
<summary>Command-line examples and automation</summary>

```bash
# Quadra 650 with the guest automation agent
./build/mac-phoenix ~/storage/roms/quadra.rom --disk 7.6.1.img --bridge

# Power Mac G3 with MAME's PowerPC recompiler
./build/mac-phoenix --backend kpx --core mame-ppc --jit ~/storage/roms/g3.rom --disk 9.0.4.img --ram 128

# Executor with the same web UI and HTTP API
./build/mac-phoenix --backend executor
```

Run one command, start the Mac in the browser, then try these from a second terminal.

```bash
curl -s localhost:11000/api/status
curl -s localhost:11000/api/screenshot -o screen.png
curl -s localhost:11000/api/ui
```

MacPhoenix reads windows, menus and controls from guest memory.
[BridgeAgent](docs/CommandBridge.md) handles actions such as launching
applications and running scripts. See the [HTTP API](docs/API.md),
[CPU and machine options](docs/Commands.md) and [guest networking](docs/Networking.md).

</details>

## Screenshots

Select an image to see the full-resolution capture.

### Executor · applications at 2×

ClarisWorks sees an 800 × 600 screen. Executor draws the letter at 1600 × 1200.
The other applications below run at 640 × 480 and draw at 1280 × 960.

| ClarisWorks 4.0 · System 7.6.1 | Excel 4.0 · Mac OS 8.6 |
| :---: | :---: |
| [<img src="docs/images/gallery/clarisworks.png" alt="A letter typed and saved in ClarisWorks" width="420">](docs/images/gallery/clarisworks.png) | [<img src="docs/images/gallery/excel.png" alt="A worksheet listing six generations of Macintosh computers" width="420">](docs/images/gallery/excel.png) |

| Kid Pix 2.5 · System 7.6.1 | Photoshop 5.5 · Mac OS 8.6 |
| :---: | :---: |
| [<img src="docs/images/gallery/kid-pix.png" alt="A six-colour rainbow drawn in Kid Pix" width="420">](docs/images/gallery/kid-pix.png) | [<img src="docs/images/gallery/photoshop.png" alt="A smiling compact Mac drawn with the Photoshop brush" width="420">](docs/images/gallery/photoshop.png) |

| HyperCard 2.4.1 · System 7.6.1 | CodeWarrior Pro 4 · System 7.6.1 |
| :---: | :---: |
| [<img src="docs/images/gallery/hypercard.png" alt="Home stack and a HyperTalk expression in the message box" width="420">](docs/images/gallery/hypercard.png) | [<img src="docs/images/gallery/codewarrior.png" alt="The console showing output from a freshly built 68k program" width="420">](docs/images/gallery/codewarrior.png) |

<details>
<summary>More development tools</summary>

| THINK Pascal 4.5 · System 7.6.1 | ResEdit 2.1.3 · System 7.6.1 |
| :---: | :---: |
| [<img src="docs/images/gallery/think-pascal.png" alt="Pascal source and the result of six times seven" width="420">](docs/images/gallery/think-pascal.png) | [<img src="docs/images/gallery/resedit.png" alt="Editing a new string resource in ResEdit" width="420">](docs/images/gallery/resedit.png) |

</details>

### Executor · games

| SimTower · System 7.6.1 | Lemmings · System 7.6.1 |
| :---: | :---: |
| [<img src="docs/images/gallery/simtower.png" alt="A newly built lobby and the remaining construction budget" width="420">](docs/images/gallery/simtower.png) | [<img src="docs/images/gallery/lemmings.png" alt="Two lemmings have entered the first level" width="420">](docs/images/gallery/lemmings.png) |

| Apeiron · System 7.6.1 | Mars Rising · Mac OS 8.6 |
| :---: | :---: |
| [<img src="docs/images/gallery/apeiron.png" alt="The first wave of Apeiron" width="420">](docs/images/gallery/apeiron.png) | [<img src="docs/images/gallery/mars-rising.png" alt="Player one flying over the city in Mars Rising" width="420">](docs/images/gallery/mars-rising.png) |

### ROM machines · streamed to Chromium

The toolbar above each Mac belongs to the browser. The host runs the guest System and streams the screen over WebRTC.

| Mac SE · System 6.0.8 | Quadra 650 · Mac OS 7.6.1 |
| :---: | :---: |
| [<img src="docs/images/gallery/mac-se.png" alt="About the Macintosh Finder on a monochrome SE" width="420">](docs/images/gallery/mac-se.png) | [<img src="docs/images/quadra-web.png" alt="Jigsaw Puzzle on the Quadra" width="420">](docs/images/quadra-web.png) |

| Power Mac G3 · Mac OS 8.6 | Power Mac G3 · Mac OS 9.0.4 |
| :---: | :---: |
| [<img src="docs/images/gallery/g3-86.png" alt="About This Computer on Mac OS 8.6" width="420">](docs/images/gallery/g3-86.png) | [<img src="docs/images/gallery/g3-904.png" alt="About This Computer on Mac OS 9.0.4" width="420">](docs/images/gallery/g3-904.png) |

<details>
<summary>More Power Mac G3 screenshots</summary>

| Apple FM Radio · Mac OS 8.6 | Sherlock 2 · Mac OS 9.0.4 |
| :---: | :---: |
| [<img src="docs/images/gallery/fm-radio.png" alt="FM Radio control window on the desktop" width="420">](docs/images/gallery/fm-radio.png) | [<img src="docs/images/gallery/sherlock.png" alt="Sherlock 2 file search window" width="420">](docs/images/gallery/sherlock.png) |

These show the interfaces. The G3 has no emulated radio tuner.

</details>

## What works in Executor

These are good starting points from our browser tests on System 7.6.1
and Mac OS 8.6. The right column describes what we actually tried.
Individual features, extensions and other versions can behave differently.

| Software | What we tested |
| --- | --- |
| ClarisWorks 4.0v4, AppleWorks 5.0.3, WordPerfect 3.5e, Microsoft Works 4.0b | Typed and saved word-processing documents. |
| Excel 4.0, FileMaker Pro 4.0, Persuasion 3.0 | Saved a worksheet, defined a database field and entered a record, and saved a presentation. Persuasion needs a printer selected. |
| Kid Pix 2.5, Photoshop 4.0 and 5.5 | Drew and saved pictures. Photoshop 4 on 7.6.1 needs QuickTime components for previews. |
| ClarisDraw 1.0v4, Illustrator 6 and 8, FreeHand 5.5, PageMaker 6.5 | Created and saved drawings or page layouts. Use 8.6 with PowerPC for Illustrator 8 and PageMaker 6.5. |
| HyperCard 2.4.1, MacPerl 5.2 | Evaluated HyperTalk in the Home stack and ran a Perl script. |
| CodeWarrior Pro 4, THINK C 6, THINK Pascal 4.5, MPW Shell | Built and ran example projects in the IDEs and compiled C in MPW. Enable PowerPC for CodeWarrior. |
| BBEdit Lite 4.1 and 6.1.2, ResEdit 2.1.3 | Saved text and created a string resource. BBEdit 4.1 also reopened the saved text after a browser reload. |
| SimTower, Lemmings | Built a lobby and checked the debit in SimTower. Entered the first playable level in Lemmings. |

Apeiron and Mars Rising reached gameplay. We haven't tested them through
to completion. **Known problems** include saving in Canvas 5, an abort in
Avara and a QuickTime 3 requirement in EV Nova.

[Explore the 18-title showcase](executor/SHOWCASE.md) · [See the test results and limitations](#compatibility)

## Compatibility

Executor implements the Mac Toolbox in C++. Some applications work through
a full edit and save cycle. Others open a window but fail on a particular
dialog, drawing operation or sound format. Test with copies of important files.

In our [December compatibility run](docs/executor/CuratedQA.md)
we compiled and ran a CodeWarrior project, asked HyperCard to evaluate
a script and reopened a BBEdit document after reloading the browser.
The report covers a development build and distinguishes complete workflows
from games that only reached a menu or title screen.

- [Software showcase](executor/SHOWCASE.md#5-the-software) · Versions, downloads and known issues.
- [Application tests](docs/executor/M1.md) · What each browser test actually does.
- [Differential tests](docs/executor/DiffTest.md) · How we run the same probe against Apple's Toolbox on a ROM machine and against Executor.

[**Report a compatibility problem**](https://github.com/sirmick/mac-phoenix/issues/new?template=compatibility.yml).
A short sequence of steps and the first thing that looks wrong are especially helpful.

## For developers

[Architecture](docs/Architecture.md) · [Executor internals](docs/executor/README.md) ·
[Building disk images](docs/Provisioning.md) · [MPW tools](docs/MPW.md) ·
[Running tests](docs/Testing.md) · [All documentation](docs/README.md)

MacPhoenix descends from Christian Bauer’s Basilisk II and SheepShaver
via [macemu](https://github.com/kanjitalk755/macemu). Executor builds on
Abacus Research & Development’s original work and Wolfgang Thaller’s
[Executor 2000](https://github.com/autc04/executor). Both paths use CPU
cores from [MAME](https://www.mamedev.org/).

MacPhoenix as a whole is [GPL-2.0-or-later](LICENSE). Original MacPhoenix
code is also [MIT](LICENSE-MIT). Executor uses the [MIT license](executor/COPYING),
including [the contributions here](executor/LICENSE-CONTRIBUTIONS).
See [licensing by component](LICENSING.md) for dependencies and exceptions.
