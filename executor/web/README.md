# Executor in the browser

The browser runs the Macintosh CPU and Toolbox in a Web Worker. The
[Go server](../server/README.md) can serve the app and keep your disks,
or you can serve static files and keep changes in the browser. Both use
the same WebAssembly build. For a Mac emulated on a remote host, see
[MacPhoenix with a ROM](../../src/README.md).

## Build the tab

Run these commands from the repository root. On Linux you need CMake,
Make, Python 3, Bash, gzip and an installed, activated Emscripten SDK.
The example assumes the SDK lives at `~/emsdk`. The WASM configuration
bypasses the native Qt and WebRTC dependencies.

```bash
source ~/emsdk/emsdk_env.sh
emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm -j4 --target executor-web-page
```

Look in `build-wasm/executor/frontends/wasm/` for `index.html`,
`executor-web.js` and `executor-web.wasm`. The `executor-web-page` target
builds the module and copies the page assets. Rerun it after JavaScript
edits, then refresh the served files using the appropriate step below.

For sharp 2× text and controls, build Skia with
`tools/skia/build-wasm.sh`, add `-DEXECUTOR_SKIA=ON` to the configure
command and rebuild. See [HiDPI](../../docs/executor/HiDPI.md) and the
[showcase](../SHOWCASE.md) for a sample System and application disk.

## Run with the Go server

With Go 1.24 or later, embed the tab in a single executable.

```bash
make -C executor/server
./executor/server/executor-standalone --open
```

The server prints its address (port 8090 by default). On a fresh profile,
expect Executor's built-in launcher. Use **Disks** to add images or start
the server with `--images DIR` to supply a library. The first browser to
open the page holds the session until the server stops. Save your work
before restarting it to switch browsers.

For a remote host, run the following instead and open the LAN address
printed by the server. Keep the service on a trusted network.

```bash
./executor/server/executor-standalone --bind 0.0.0.0 --tls auto
```

The server keeps settings, volumes and writes to disk images. Back up
the data directory **and** any adjacent library overlay files. See
[backups](../../docs/executor/WebSite.md#backups). For experimental
direct boot from a library System image, append `direct=1` to the query.
[Direct HFS boot](../../docs/executor/Storage.md#browser-direct-boot-with-the-go-server)
uses separate server saves.

## Serve static files

Choose this route for browser-local saves. Start with a fresh directory
and an empty catalogue so visitors can import their own raw HFS images.

```bash
site=$(mktemp -d)
bash tools/web/make_site.sh "$site" build-wasm
printf '[]\n' > "$site/library.json"
python3 -m http.server 8091 --bind 0.0.0.0 --directory "$site"
```

On the serving machine open `http://localhost:8091/index.html?local=1`.
For remote use, publish the directory through **HTTPS**. A plain LAN HTTP
address lacks the secure browser context needed for local storage.
Choose **Add disk image** and import a bootable HFS image. Local mode
boots directly from HFS and skips the Go APIs and networking relay.

To offer a catalogue instead, use Python 3.11+ and images with matching
`.img.json` records from the [library builder](../../docs/executor/WebSite.md#the-library).
Stop the example server before changing the directory, then restart it.

```bash
lib="$HOME/storage/web-library"
python3 tools/web/static_library.py "$site" "$lib/boot-8.6.img" "$lib/development.img"
```

This copies the named disks into the served tree. Anyone with access can
download them. Old disk directories remain available on repeat runs.
Use a fresh directory when removing software from a published collection.

**Save location matters.** One tab at a time can write to the browser's
origin-private file system (OPFS). Changing browser profile, hostname,
port or protocol can make earlier saves inaccessible. Use **Disks →
Download** to export a merged disk before clearing site data or moving
to another origin. Eject keeps changes. Revert discards them. A failed
Go connection never switches to local mode automatically. See
[browser-local storage](../../docs/executor/Storage.md#browser-local-mode).

## Check the build

Install Node.js, Playwright and Chromium for the browser tests. With
Playwright in the checkout's `node_modules`, configure the test paths
in the same SDK shell.

```bash
emcmake cmake -B build-wasm -DEXECUTOR_WEB_NODE_PATH="$PWD/node_modules"
ctest --test-dir build-wasm --output-on-failure -R '^executor\.web\.(tab|local)$'
```

`executor.web.tab` needs Go and checks rendering and menu input with the
built-in System. `executor.web.local` checks static hosting, persistence
and export with `boot-8.6.img` under `EXECUTOR_WEB_LIBRARY` (default
`~/storage/web-library`). Missing fixtures can cause a skip. Set
`-DEXECUTOR_WEB_CHROMIUM=/path/to/chromium` to use a specific browser.

If the page still shows old code, rebuild `executor-web-page` and rerun
`make -C executor/server` for embedded assets or `make_site.sh` for a
static site. For faster development use the server's
[external site directory](../server/README.md#iterate-on-the-page).
