# MacPhoenix ROM emulator

Run a classic Macintosh on the host and control it from a browser. The
host runs the guest CPU, ROM and system software. The browser receives
video and audio and sends input. To run applications on the client
without a ROM, use [Executor for WebAssembly](../executor/web/README.md)
or [Executor for Qt](../executor/frontends/desktop/README.md).

## Choose a machine

MacPhoenix grew out of Basilisk II and SheepShaver. `--backend` picks the
machine, and with it the architecture; `--core` picks the CPU emulator.

| Backend | Machine | `--core` | Notes |
|---|---|---|---|
| `uae` (default) | 68k: Mac SE, IIci, Quadra 650 | `uae` (default), `mame-68k` | `--jit` for UAE's JIT |
| `kpx` | Power Mac G3 | `kpx` (default), `mame-ppc` | `--jit`: Kheperix's dyngen, or MAME's native x86-64/arm64 back-end |
| `executor` | none: Executor (below) | `mame-68k` | no ROM; PowerPC code on `mame-ppc` |

| Machine | ROM | Systems | Notes |
|---|---|---|---|
| Mac SE | Mac SE (256 KB) | System 6.0.8 | 512×342 mono, 4 MB |
| Mac IIci | IIci (512 KB) | System 6.0.8 | in colour, 8 MB |
| Quadra 650 | Quadra 650 (1 MB) | System 7.1, 7.5.5, Mac OS 7.6.1 | 7.1 runs with the IIci's machine type (`--model-id 5`) |
| Power Mac G3 | G3 (4 MB) | System 7.5.5, Mac OS 7.6.1, 8.6, 9.0.4 | |

The machine is worked out from the ROM. The web UI has a built-in profile
for each row (ROM, disks, RAM, screen, CPU core), shown when its ROM and
disk images are in storage. For PowerPC, the examples use `--core mame-ppc` to
avoid Kheperix's low-address mapping requirement. See
[host settings](../docs/Install.md#host-settings) before choosing `--core kpx`.
See the [CPU roadmap](../docs/cpu/PLAN.md) for the transition to MAME.

## Build on Linux

From a new checkout on Ubuntu 24.04 (other distributions and macOS: [docs/Install.md](../docs/Install.md)):

```bash
sudo apt install build-essential cmake pkg-config git libssl-dev libyuv-dev qt6-base-dev \
    libopenh264-dev libvpx-dev libwebp-dev libopus-dev \
    cargo rustc hfsutils python3

git clone https://github.com/sirmick/mac-phoenix.git
cd mac-phoenix
cmake -B build
cmake --build build -j4
```

This default build includes Executor and, with Qt Widgets, the desktop
application. For a separate build of just the ROM emulator, use the same
checkout and a fresh build directory.

```bash
cmake -B build-rom -DBUILD_EXECUTOR=OFF
cmake --build build-rom -j4 --target mac-phoenix
```

The examples below use `build/`. Substitute `build-rom/` for that build.
For guest networking build the Rust net-bridge too (the default all-target
build includes it when enabled). See [installation options](../docs/Install.md)
for codecs, compiler versions and the committed BridgeAgent binary.

## First boot

Put a matching ROM and bootable disk under the [storage root](#roms-and-disks).
A blank HFS disk alone cannot start the Finder. Keep a working copy of any
disk you want to preserve. Run commands from the checkout root.

```bash
./build/mac-phoenix
```

Open `http://localhost:11000` and choose a profile or set the ROM and
disk in Settings. Alternatively, launch the server with one of these
configurations from the command line.

```bash
./build/mac-phoenix ~/storage/roms/quadra.rom --disk 7.5.5.img
./build/mac-phoenix --backend kpx --core mame-ppc --jit ~/storage/roms/g3.rom --disk 9.0.4.img --ram 128
```

With the normal web server, press **Start** to boot. Look for the Finder
menu bar and the startup disk on the desktop. Use the Mac's Shut Down
command before stopping the host. Add further disks by repeating `--disk`.

![System 7.5.5 in the MacPhoenix browser UI](../docs/images/browser-desktop.png)

## ROMs and disks

ROMs and Apple's system software aren't included. MacPhoenix looks for
them under `~/storage` (`--storage-dir`):

```
~/storage/
  roms/       ROM files, found by checksum
  images/     disk and CD images (.img, .dsk, .iso, .toast)
```

An existing Basilisk II or SheepShaver disk image works, and Settings →
Disk Images → New makes a blank HFS or HFS+ one. MacPhoenix can also build
images: [provisioning](../docs/Provisioning.md) fetches pinned installers
(Apple's System releases, developer tools, games, productivity software),
runs each installer inside the guest, and assembles images such as
`7.5.5`, `9.0.4`, `dev-7.6.1` or `games` from the results.

Relative `--rom` paths resolve under `roms/`, and relative `--disk` and
`--cdrom` paths under `images/`. Use `--storage-dir PATH` for another root.
To assemble your own collection, [find media](../docs/MacFetch.md) or
[build a boot disk](../docs/Provisioning.md#build-mac-os-761). For example,
a 7.6.1 development machine uses two volumes.

```bash
./build/mac-phoenix --rom quadra.rom --disk dev-7.6.1.img --disk dev-tools-system-7.img
```

## Operating the machine

**Web UI.** Settings (machine, ROM, disks, RAM, screen, CPU core, sound,
network), Start / Shut Down / Restart, codec and mouse mode, fullscreen,
and a debug pane with the clipboard (synced both ways), logs and stats.
Changes are saved to `~/.config/mac-phoenix/config.json`.

**Transports.** The browser gets the screen over WebRTC (H.264/VP9), a
WebSocket (PNG/WebP) or HTTP long-poll, sound as Opus, and sends input
over the WebSocket: [docs/Deployment.md](../docs/Deployment.md).

**API.** Start the server with `--bridge` for application control. After
booting, substitute the Macintosh path of an application on your disk
in the launch request. The last command shuts down the guest.

```bash
curl -s localhost:11000/api/status
curl -s localhost:11000/api/screenshot -o screen.png
curl -s -X POST localhost:11000/api/launch -d '{"path":"Macintosh HD:SimpleText"}'
curl -s -X POST localhost:11000/api/wait   -d '{"condition":"app=SimpleText","timeout":10}'
curl -s localhost:11000/api/ui             # the front application's windows, controls, menus
curl -s -X POST localhost:11000/api/shutdown
```

Reads (front application, windows, controls, text on screen) come straight
from guest memory. Actions (launch, scripts, copies, shut down) go through
BridgeAgent, an application the emulator starts inside the guest when
`--bridge` is on (and with `--headless-http`). That is enough to drive
installers and test suites unattended. Reference: [docs/API.md](../docs/API.md),
protocol: [docs/CommandBridge.md](../docs/CommandBridge.md).

**Networking.** `--network socket` gives the guest a NAT to the Internet
through `net-bridge` (DHCP, TCP, UDP, ICMP; no root) and puts every
running MacPhoenix on one Ethernet segment, so guests see each other over
IP and AppleTalk: [docs/Networking.md](../docs/Networking.md).

## Headless runs and automation

In normal mode the server owns the HTTP listener and starts a guest child.
A guest crash leaves the server available for diagnosis. For a script,
`--headless-http` starts the ROM guest in-process with BridgeAgent enabled
and no audiovisual encoding. The process exits with the guest. To run
without HTTP at all, use `--no-webserver`.

```bash
./build/mac-phoenix --config /dev/null --headless-http --port 11001 \
  --rom quadra.rom --disk 7.5.5.img --timeout 120
```

In a second terminal, inspect the guest while it runs.

```bash
curl -fsS http://localhost:11001/api/status
curl -fsS http://localhost:11001/api/screenshot -o screen.png
```

Use `--config /dev/null` for a run independent of your saved UI settings.
For a persistent setup see [configuration](../docs/JsonConfig.md) and
[command-line options](../docs/Commands.md). For remote access read
[deployment](../docs/Deployment.md) before exposing the control API.

## Executor behind the same API

With the default build, `--backend executor` runs the reimplemented
Toolbox as a child of MacPhoenix. It provides the same remote UI and
automation API. The [MPW development environment](../docs/MPW.md)
uses this mode to compile guest programs.

```bash
./build/mac-phoenix --backend executor
./build/mac-phoenix --backend executor --executor-system 7.5.5.img
```

The first command uses Executor's own System. The second extracts the
image's System Folder into `executor-systems/` under the storage root.

## Verification and troubleshooting

With the default test-enabled build, run the configuration check and a
Quadra boot to the Finder. The boot test uses the configured
Quadra ROM and a scratch copy of `tests-7.5.5.img` by default. See
[Testing](../docs/Testing.md) for fixtures and overrides. A skip means the
guest boot was not verified.

```bash
ctest --test-dir build --output-on-failure -R '^(config_api|boot_uae_interp)$'
```

| Symptom | Check |
|---|---|
| Built-in profile missing | Check the ROM checksum, disk names and storage root. A profile needs all its media. |
| Mac starts but cannot find a System | Check the boot disk and the ROM/System pairing above. For System 7.1 use `--model-id 5`. |
| Screen stalls over a proxy | Try PNG over WebSocket. WebRTC needs a reachable UDP path. See [transports](../docs/Deployment.md#transports). |
| A script can see the screen but cannot launch apps | Check `--bridge` and guest support. System 6 and 7.1 lack the Host volume used by BridgeAgent. |

For code changes, start at [main.cpp](main.cpp), then see the
[architecture](../docs/Architecture.md) and [developer guide](../docs/DeveloperGuide.md).
The browser client lives in [client/](../client/), alongside the native
[HTTP server](webserver/), [IPC](ipc/) and [CPU cores](cpu/).
