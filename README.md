<img align="right" src="client/machines/executor.png" width="112" alt="">

# MacPhoenix

Run classic **68k and PowerPC Macintosh software** on a modern computer.
Use **Executor** to run applications without a Mac ROM, or boot a **Mac SE,
IIci, Quadra 650 or Power Mac G3** from its ROM and use it in your browser.

[Get started](#get-started) · [Software showcase](executor/SHOWCASE.md) · [Compatibility](#compatibility) · [Documentation](docs/README.md)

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

[How HiDPI QuickDraw works](docs/executor/HiDPI.md) · [Try it with the software showcase](executor/SHOWCASE.md)

## Get started

| Choose a setup | Where the Mac runs |
| --- | --- |
| [Executor desktop](#executor-on-the-desktop) | On your Linux or Windows computer. Start here if you have an application disk. |
| [Executor in a browser tab](#executor-in-a-browser-tab) | In the tab via WebAssembly. A standalone server stores your disks and changes. |
| [MacPhoenix ROM machines](#boot-a-mac-from-its-rom) | On a host you control. Your browser streams the screen and sound. |

Executor includes its own System and launcher. Bring an application disk or
follow the [guide to 18 freeware titles](executor/SHOWCASE.md). For Apple's
Finder, supply a disk with an Apple System Folder. Mac ROMs, Apple system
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

![Jigsaw Puzzle on a Quadra 650 running Mac OS 7.6.1, streamed to Chromium over VP9](docs/images/quadra-web.png)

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

## Compatibility

Executor implements the Mac Toolbox in C++. Some applications work through
a full edit and save cycle. Others open a window but fail on a particular
dialog, drawing operation or sound format. Test with copies of important files.

In our [December compatibility run](https://github.com/sirmick/mac-phoenix/blob/6fadecad6f46d0cee946f3a61664e869a5a994f3/docs/executor/CuratedQA.md)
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
