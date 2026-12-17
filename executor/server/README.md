# Executor standalone server

This Go program serves [Executor for WebAssembly](../web/README.md),
the disk library and a single browser session. The browser executes the
Mac application. For static hosting with browser-local saves, follow
[the static site instructions](../web/README.md#serve-static-files).

## Build and run

Build [the tab](../web/README.md#build-the-tab) first. Use Go 1.24 or
later and run Make from the repository root.

```bash
make -C executor/server
./executor/server/executor-standalone --open
```

The [Makefile](Makefile) stages the page from `build-wasm`, compresses
the large assets and embeds them in the executable. It regenerates
`executor/server/site/`, so keep edits in [web/](../web/) and disks in
a separate directory. For another build tree, pass an absolute path
such as `WASM_BUILD="$PWD/build-wasm-release"`.

## Iterate on the page

After the first build, point the server directly at the page target's
output. The example uses a separate data directory for development.

```bash
./executor/server/executor-standalone --site "$PWD/build-wasm/executor/frontends/wasm" \
  --data "$HOME/.local/share/executor-web-dev" --port 8092
```

In another terminal run `cmake --build build-wasm --target executor-web-page`
after source edits and reload the tab. Rebuild and restart the executable
for Go changes. To test or package the embedded build, use these targets.

```bash
make -C executor/server test
make -C executor/server dist
```

`dist` replaces the generated distribution directory. See the
[server reference](../../docs/executor/Standalone.md) for releases, flags,
session ownership and API endpoints. The [deployment guide](../../docs/executor/WebSite.md)
covers HTTPS, library preparation and backups.
