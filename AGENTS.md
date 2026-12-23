# Working on MacPhoenix

Start with the [build dependencies](docs/Install.md) and [command reference](docs/Commands.md).
From the repository root on Linux, this runs two host tests without guest media.

```sh
cmake -S . -B build -DBUILD_NET_BRIDGE=OFF
cmake --build build --target test_mac_roman test_browser_shm -j2
ctest --test-dir build -R '^(mac_roman|browser_shm)$' --output-on-failure
```

- For the full build run `cmake --build build -j2`. Enable `BUILD_NET_BRIDGE`
  with Cargo for NAT work. Use `npm run test:unit` for client changes.
- Run [CTest](docs/Testing.md) for the affected backend with
  `ctest --test-dir build -L boot --output-on-failure` or replace `boot`
  with `executor`, `guest` or `api`. Check for skips due to missing media.
  Exercise new Toolbox behaviour from a guest as well as in host tests.
- Use disposable disk copies and `--config /dev/null` for scratch runs.
  [Check which System and disks will be used](docs/DeveloperGuide.md#isolated-guest-runs).
  Keep ROMs, guest software images and personal settings out of commits.
- Shared machine code uses `g_platform` for CPU and memory access.
  Keep backend selection separate from CPU core selection. See the
  [developer guide](docs/DeveloperGuide.md) and [architecture](docs/Architecture.md).
- For [Executor](executor/README.md), edit the definitions and
  [regenerate the committed output](docs/DeveloperGuide.md#executor-interfaces-and-traps).
  Check guest patches when a native call behaves differently.
- Follow the [licensing map](LICENSING.md). Implement new behaviour from
  specifications and observed results. Keep proprietary code out of the tree
  and preserve the notices and provenance of imported code.
