# Open bugs

## Executor child can crash under a write watchpoint

On Linux x86-64, watching the guest KeyMap with `--watch 174:16` produced
a write report at guest address `$174`, then the child crashed during
keyboard input. A separate run reported a crash after a watched `read()`.
Neither failure has been rechecked on the current revision.

Reproduce with a disposable Executor session, send a key with and without
the watch, and capture the faulting thread and backtrace. Compare the
single-step and `report_syscall_write` paths in
[src/common/guest_watch.cpp](src/common/guest_watch.cpp) before assuming
the crashes share a cause.

## G3 guest crashes during asynchronous TCP on 7.6.1

With Open Transport 1.1.1, `ot_retro68_ppc_rom_761` reached `tcp_async`
and then took PowerPC exceptions in low memory in five consecutive runs,
including four isolated runs. See [issue 66](docs/executor/STRAGGLERS.md)
and the [flaky test list](tests/flaky.txt).

The test needs a built `mac-phoenix`, the G3 ROM, a 7.6.1 test disk and
the echo service provided by `net-bridge`. The [quick start](AGENTS.md)
leaves `BUILD_NET_BRIDGE=OFF` in the CMake cache. With Cargo available,
enable it and build the bridge beside the emulator.

```sh
cmake -S . -B build -DBUILD_NET_BRIDGE=ON
cmake --build build --target net-bridge -j2
```

Skip that step if `net-bridge` is already installed in `/usr/local/bin`
or `/usr/bin`. Repeat the isolated test with
`ctest --test-dir build -R '^ot_retro68_ppc_rom_761$' -V` and compare the
first notifier call and return with a passing run on 9.0.4.
