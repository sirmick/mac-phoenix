#!/bin/bash
# test_multiversal_retro68.sh — the Multiversal Interfaces as Retro68 sees them.
#
# Generates the C headers and glue library from Executor's API definitions
# (executor/core/multiversal, `make-multiverse.rb -G CIncludes`) and builds
# Mac programs with Retro68's m68k compiler against them alone: Apple's
# Universal Interfaces, if the toolchain has them installed, are left out.
#
#   tests/test_multiversal_retro68.sh [--gcc PATH] [--ppc-gcc PATH] [--work DIR]
#
# Builds tests/multiversal/mvtest.c into an application (headers, glue
# library, the calls MacPhoenix added to the definitions) and compiles
# Retro68's own samples when its source tree is next to the toolchain.
# Exit 77 (skip) without Retro68 or ruby.
set -uo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
MV="$REPO/executor/core/multiversal"
GCC=""
PPC_GCC=""
WORK="${TMPDIR:-/tmp}/multiversal-retro68.$$"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --gcc)  GCC="$2"; shift 2 ;;
        --ppc-gcc) PPC_GCC="$2"; shift 2 ;;
        --work) WORK="$2"; shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

[[ -n "$GCC" ]] || GCC="$(command -v m68k-apple-macos-gcc || true)"
if [[ -z "$GCC" || ! -x "$GCC" ]]; then
    echo "SKIP: no Retro68 m68k-apple-macos-gcc"; exit 77
fi
if ! command -v ruby >/dev/null; then
    echo "SKIP: no ruby"; exit 77
fi

TOOLCHAIN="$(cd "$(dirname "$GCC")/.." && pwd)"
SYSINC="$TOOLCHAIN/m68k-apple-macos/include"
GCCINC="$("$GCC" -print-file-name=include)"

rm -rf "$WORK"
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

fail=0
pass() { echo "PASS: $1"; }
failed() { echo "FAIL: $1"; fail=1; }

# 1. Generate. The generator compiles the glue library with the same gcc
#    (found on PATH), so a definition that isn't valid C fails here.
echo "--- generating CIncludes from $MV/defs"
[[ -n "$PPC_GCC" ]] || PPC_GCC="$(command -v powerpc-apple-macos-gcc || true)"
GENPATH="$(dirname "$GCC"):$PATH"
[[ -n "$PPC_GCC" ]] && GENPATH="$(dirname "$PPC_GCC"):$GENPATH"
if (cd "$MV" && PATH="$GENPATH" \
        ruby make-multiverse.rb -G CIncludes -o "$WORK/out") > "$WORK/generate.log" 2>&1 \
   && ! grep -qE 'error|No such file' "$WORK/generate.log"; then
    pass "headers and glue library generated ($(ls "$WORK/out/CIncludes" | wc -l) headers)"
else
    grep -E 'error|No such file' "$WORK/generate.log" | head -20
    failed "generation"
    exit 1
fi

# 2. A header directory: the toolchain's own (newlib, Retro68's) without
#    whatever interfaces are linked in, then ours.
VIEW="$WORK/include"
mkdir -p "$VIEW"
for f in "$SYSINC"/*; do
    case "$(readlink "$f")" in
        *Interfaces*/CIncludes/*|*universal/CIncludes/*|*multiversal/CIncludes/*) ;;
        *) ln -s "$f" "$VIEW/" ;;
    esac
done
ln -sf "$WORK/out/CIncludes/"* "$VIEW/"
# -Wno-pointer-sign: "\p" literals are char[], the Toolbox takes unsigned
# char strings.
CFLAGS=(-nostdinc -isystem "$GCCINC" -isystem "$VIEW" -O2 -Wall -Wno-pointer-sign
        -Werror=implicit-function-declaration)

# 3. mvtest: compile and link, with the generated glue library first.
if "$GCC" "${CFLAGS[@]}" -L "$WORK/out/lib68k" -o "$WORK/mvtest.code.bin" \
        "$REPO/tests/multiversal/mvtest.c" > "$WORK/mvtest.log" 2>&1; then
    "$GCC" "${CFLAGS[@]}" -H -fsyntax-only "$REPO/tests/multiversal/mvtest.c" \
        > "$WORK/includes.log" 2>&1
    if grep -q "$VIEW/Multiverse.h" "$WORK/includes.log"; then
        pass "mvtest.c built ($(stat -c %s "$WORK/mvtest.code.bin") bytes)"
    else
        failed "mvtest.c did not include the generated Multiverse.h"
    fi
else
    head -30 "$WORK/mvtest.log"
    failed "mvtest.c"
fi

# 3b. mvtest for PowerPC too, with a Retro68 that has it (the declarations
#     without 68k inlines: InterfaceLib & co. imports). Compiled only;
#     RetroTest (tests/guest/retro68) links and runs. And OTTest, with Open
#     Transport's PowerPC glue library (custom/OpenTransportGlue.c; linked
#     and run by tests/guest/ot/build-retro68.sh and ot_retro68_ppc_executor).
if [[ -n "$PPC_GCC" && -x "$PPC_GCC" ]]; then
    PPC_SYSINC="$(cd "$(dirname "$PPC_GCC")/.." && pwd)/powerpc-apple-macos/include"
    PVIEW="$WORK/include-ppc"
    mkdir -p "$PVIEW"
    for f in "$PPC_SYSINC"/*; do
        case "$(readlink "$f")" in
            *Interfaces*/CIncludes/*|*universal/CIncludes/*|*multiversal/CIncludes/*) ;;
            *) ln -s "$f" "$PVIEW/" ;;
        esac
    done
    ln -sf "$WORK/out/CIncludes/"* "$PVIEW/"
    if "$PPC_GCC" -nostdinc -isystem "$("$PPC_GCC" -print-file-name=include)" -isystem "$PVIEW" \
            -Wall -Wno-pointer-sign -Werror=implicit-function-declaration -fsyntax-only \
            "$REPO/tests/multiversal/mvtest.c" > "$WORK/mvtest-ppc.log" 2>&1; then
        pass "mvtest.c compiled for PowerPC"
    else
        head -20 "$WORK/mvtest-ppc.log"
        failed "mvtest.c for PowerPC"
    fi
    if "$PPC_GCC" -nostdinc -isystem "$("$PPC_GCC" -print-file-name=include)" -isystem "$PVIEW" \
            -Wall -Wno-pointer-sign -Werror=implicit-function-declaration -fsyntax-only \
            "$REPO/tests/guest/ot/OTTest.c" > "$WORK/ottest-ppc.log" 2>&1; then
        pass "OTTest.c compiled for PowerPC"
    else
        head -20 "$WORK/ottest-ppc.log"
        failed "OTTest.c for PowerPC"
    fi
    if [[ -s "$WORK/out/libppc/libOpenTransportApp.a" ]]; then
        pass "Open Transport's PowerPC glue library"
    else
        failed "no libppc/libOpenTransportApp.a"
    fi
else
    echo "(no powerpc-apple-macos-gcc: PowerPC not compiled)"
fi

# 3c. OTTest for 68k: Open Transport through the Shared Library Manager,
#     the generated wrappers and the glue in lib68k/libOpenTransportApp.a
#     (linked and run by tests/guest/ot/build-retro68.sh and the
#     ot_retro68_68k_* cells).
if "$GCC" "${CFLAGS[@]}" -fsyntax-only "$REPO/tests/guest/ot/OTTest.c" > "$WORK/ottest-68k.log" 2>&1; then
    pass "OTTest.c compiled for 68k"
else
    head -20 "$WORK/ottest-68k.log"
    failed "OTTest.c for 68k"
fi
# Read the full symbol list. With pipefail, grep -q can close the pipe
# after finding OTBind and make nm fail with SIGPIPE on a large archive.
if "$(dirname "$GCC")/m68k-apple-macos-nm" "$WORK/out/lib68k/libOpenTransportApp.a" 2>/dev/null \
        | grep -i " T OTBind$" >/dev/null; then
    pass "Open Transport's 68k glue library"
else
    failed "no OTBind in lib68k/libOpenTransportApp.a"
fi

# 4. MacPhoenix's own guest programs, against these headers alone: all
#    but CLibTest (tests/guest/clib), which tests Apple's C library and so
#    is built with that library's own headers (fp.h, fenv.h, ...).
for s in BridgeAgent/BridgeAgent.c MacBrowser/MacBrowser.c MacBrowser/browser_shm.c \
         tests/guest/mpw-hello/hello.c tests/guest/retro68/rtest.c \
         tests/guest/bridgedemo/demo.c \
         tests/guest/suite/main.c tests/guest/suite/finder.c \
         tests/guest/suite/keyboard.c tests/guest/suite/net.c \
         tests/guest/suite/netdeep.c tests/guest/suite/files.c \
         tests/guest/suite/audio.c tests/guest/suite/ascript.c \
         tests/guest/suite/mactcp.c tests/guest/suite/tcpip.c \
         tests/guest/hfsplus/FSRefTest.c tests/guest/hfsplus/MakeLongNames.c \
         tests/guest/hfsplus/VolDump.c tests/guest/hfsplus/VolWrite.c \
         tests/guest/notify/notify.c tests/guest/ppc-hello/hello.c; do
    if "$GCC" "${CFLAGS[@]}" -w -Werror=implicit-function-declaration \
            -I "$REPO/src/common/guest" -I "$REPO/src/common/include" \
            -fsyntax-only "$REPO/$s" > "$WORK/guest.log" 2>&1; then
        pass "guest program $s"
    else
        head -10 "$WORK/guest.log"
        failed "guest program $s"
    fi
done

# 5. Retro68's samples, when its source tree is there (toolchain at
#    <retro68>/build/toolchain, samples at <retro68>/src/Samples).
SAMPLES="$TOOLCHAIN/../../src/Samples"
if [[ -d "$SAMPLES" ]]; then
    for s in HelloWorld/hello.c Dialog/dialog.c WDEF/wdef.c WDEF/wdefshell.c \
             Launcher/Launcher.c Raytracer/raytracer.c; do
        [[ -f "$SAMPLES/$s" ]] || continue
        if "$GCC" "${CFLAGS[@]}" -w -Werror=implicit-function-declaration \
                -c -o "$WORK/sample.o" "$SAMPLES/$s" > "$WORK/sample.log" 2>&1; then
            pass "Retro68 sample $s"
        else
            head -10 "$WORK/sample.log"
            failed "Retro68 sample $s"
        fi
    done
else
    echo "(no Retro68 source tree at $SAMPLES: samples not compiled)"
fi

exit $fail
