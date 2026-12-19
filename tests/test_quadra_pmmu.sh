#!/bin/bash
# Run two independent guest apps on fresh copies of the System 7 test disk.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
retro="${RETRO68:-$HOME/opt/retro68/build/toolchain}"
toolchain="$retro/m68k-apple-macos/cmake/retro68.toolchain.cmake"
if [[ ! -f "$toolchain" || ! -f "$retro/m68k-apple-macos/include/Gestalt.h" ]]; then
    echo "SKIP: Retro68 with Universal Interfaces required for the PMMU probes"
    exit 77
fi
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cmake -S "$here/guest/pmmu" -B "$work" -DCMAKE_TOOLCHAIN_FILE="$toolchain"
cmake --build "$work"
for app in PMMUProbe PMMUAlias; do
    echo "Running $app"
    bash "$here/test_guest_suite.sh" --quadra-pmmu --network none --port 18434 \
        --app "$work/$app.bin" "$@"
done
