# MacPhoenix

**Executor runs classic Macintosh applications in a browser tab or a native
desktop window, without a Mac ROM.** Start with the included System and
launcher, or supply an Apple System Folder to use the Finder.

## [▶ Launch System 7.5.3 with Finder in your browser](https://sirmick.github.io/mac-phoenix/?finder)

Double-click **MacPhoenix** on the desktop to explore the apps and games.
Toggle **HiDPI** to see Executor redraw Finder’s menus and labels at 2×.

[![System 7.5.3 running in MacPhoenix with the apps disk open. Click to launch Finder.](executor/docs/showcase/finder-753-demo.png)](https://sirmick.github.io/mac-phoenix/?finder)

Your browser downloads the 100 MiB [System 7.5.3 disk](https://github.com/mihaip/infinite-mac/blob/d7bb2575f69eacf02f26bf67838f975e1bde7840/Images/System%207.5.3%20HD.dsk)
directly from [Infinite Mac](https://infinitemac.org/). Changes stay in this browser.
Choose **Special → Shut Down** before closing the tab.

**[Try Executor Classic without an Apple disk](https://sirmick.github.io/mac-phoenix/?classic)** · [Download Classic for offline use](https://github.com/sirmick/mac-phoenix/releases/download/demo-808506085/MacPhoenix-Site.zip) (11 MB)

**[Build for the browser (WebAssembly)](executor/web/README.md)**
 · **[Build the desktop app (Qt 6)](executor/frontends/desktop/README.md)**
 · **[Run a ROM-based Mac](src/README.md)**

![BBEdit Lite 4.1 on System 7.5.3 in Executor at 2×](executor/docs/showcase/bbedit-2x.png)

## Try Executor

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

The [showcase](executor/SHOWCASE.md) walks through setting up System 7.5.3
and a disk of 18 freely available applications and games. You can also
start with your own disk image. Open **Disks** to add it, then launch an
application from the Mac desktop.

| Where to run | What runs there | Where changes go |
|---|---|---|
| [Browser with the Go server](executor/web/README.md#run-with-the-go-server) | The tab runs Executor. One executable serves the page, WASM and disk library. | On the server |
| [Browser with static hosting](executor/web/README.md#serve-static-files) | The same WASM build runs with `?local=1` and a static catalogue or imported disks. | In that browser profile, tied to the site address |
| [Native desktop](executor/frontends/desktop/README.md) | The Qt 6 application runs Executor in-process on Linux or Windows. | In the desktop data folder |

Executor implements the Macintosh Toolbox in C++ and runs 68k and PowerPC
code on MAME CPU cores. With [HiDPI drawing](docs/executor/HiDPI.md),
it can redraw text and window controls at twice the resolution while the
application still sees its original 72 dpi screen.

![BBEdit at 1× scaled up, left, and redrawn at 2×, right](executor/docs/showcase/compare-1x-2x.png)

See the [Executor source guide](executor/README.md) for the shared core,
platforms and tests, and the [technical index](docs/executor/README.md)
for implementation notes and compatibility.

## Emulate a Macintosh from its ROM

[MacPhoenix's ROM emulator](src/README.md) runs a Mac SE, IIci, Quadra 650
or Power Mac G3 with your ROM and boot disk, covering System 6 through
Mac OS 9.0.4. The native host emulates the machine and streams its screen
and sound to a browser. Choose this path for ROM-based software testing or
remote operation through the [HTTP API](docs/API.md). The same host can
also [run Executor behind that API](src/README.md#executor-behind-the-same-api).

## Software and development

- [Download original media](docs/MacFetch.md) — search archives, pin a release and verify local files.
- [Provision disks](docs/Provisioning.md) — run installers, capture snapshots and assemble boot and application volumes.
- [Develop classic Mac software](docs/MPW.md) — compile and run a C program from the host with MPW, or build with CodeWarrior.
- [Contribute to MacPhoenix](docs/DeveloperGuide.md) — [dependencies](docs/Install.md), [tests](docs/Testing.md), [packaging](docs/Packaging.md) and the [documentation index](docs/README.md).

## Heritage

MacPhoenix descends from the Basilisk II / SheepShaver family created by
Christian Bauer (via [kanjitalk755/macemu](https://github.com/kanjitalk755/macemu)).
Executor is [Executor 2000](https://github.com/autc04/executor)
(Abacus Research & Development, Wolfgang Thaller); the MAME cores come from
[MAME](https://www.mamedev.org/).

## License

![License](https://img.shields.io/badge/license-GPL--2.0--or--later%20(whole)%20%7C%20MIT%20(most%20code)-blue)

MacPhoenix as a whole is **GPL-2.0-or-later** ([LICENSE](LICENSE)): it
contains GPL code from UAE, Basilisk II and SheepShaver. Everything written
for MacPhoenix (the web server, WebRTC, browser UI, encoders, config,
CPU-core interface, net-bridge, BridgeAgent, provisioning, tools and tests)
is also **MIT** ([LICENSE-MIT](LICENSE-MIT)). Executor is MIT
([executor/COPYING](executor/COPYING)), and so are MacPhoenix's changes to
it and the rest of `executor/`: the front ends, the tab and its server
([executor/LICENSE-CONTRIBUTIONS](executor/LICENSE-CONTRIBUTIONS)). The
MAME CPU cores are BSD-3-Clause. File by file: [LICENSING.md](LICENSING.md).
