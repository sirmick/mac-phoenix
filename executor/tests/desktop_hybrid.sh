#!/bin/bash
# First H2 bridge. Run against a private extract.py --hybrid directory.
set -euo pipefail
bin=$1 root=$2
system=${3:-}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
args=(--data "$work/data" --timeout 30 --screenshot "$work/s.png" --screenshot-delay 1 --quit)
if [[ -n $system ]]; then args+=(--system "$system"); fi
for name in bin/{ls,sh} shlib/{libc1_s,libmac1_s} mac/bin/{cmdo,%cmdo,Commando,CommandShell,%CommandShell} mac/lib/cmdo/l/ls; do
    [[ -f "$root/$name" ]] || { echo "Missing fixture $name" >&2; exit 1; }
    args+=(--request "aux-load /$name $root/$name")
done
QT_QPA_PLATFORM=offscreen EXECUTOR_AUX_TRACE=1 "$bin" "${args[@]}" \
    --request $'aux-exec /mac/bin/cmdo\nls' \
    --request 'aux-exec /mac/bin/CommandShell' --request app >"$work/log" 2>&1 || { tail -30 "$work/log"; exit 1; }
if grep -Eq '\[Executor\] fatal:|syn68k: illegal instruction' "$work/log"; then
    tail -40 "$work/log"
    exit 1
fi
grep -E 'trap(0|15) #|^  (path|unsupported|47e|InitGraf|PBOpenWD|UI_ATTACHLAYER|AUXDispatch|OSDispatch|EventAvail)|request aux-|^ls:' "$work/log"
[[ $(grep -c 'request aux-load .*: true$' "$work/log") == 10 ]]
grep -Fxq '  path /mac/bin/%cmdo' "$work/log"
grep -Fxq '  path /mac/bin/%CommandShell' "$work/log"
[[ $(grep -Ec '^  47e08352 NewPtr\(52\) -> [0-9a-f]{8} MemErr=0$' "$work/log") == 2 ]]
[[ $(grep -Ec '^  PBOpenWD result=-43 path\(hex\)=2f6d61632f62696e$' "$work/log") == 2 ]]
[[ $(grep -Fc '47e083ac DisposePtr(00e00000) MemErr=0' "$work/log") == 2 ]]
grep -Fq 'UI_ATTACHLAYER CurApRefNum=2 fork=334' "$work/log"
grep -Fq 'UI_ATTACHLAYER CurApRefNum=2 fork=75360' "$work/log"
for selector in 47 46; do
    [[ $(grep -Fc "AUXDispatch selector=$selector result=0" "$work/log") == 2 ]]
done
[[ $(grep -Fc 'EventAvail what=15 ' "$work/log") == 1 ]]
[[ $(grep -Fc 'EventAvail what=0 ' "$work/log") == 3 ]]
grep -Eq '^  InitGraf A5=00008000 slot=00007ffc port=00000000 seed=1 row=[1-9][0-9]* gray=aa55aa55$' "$work/log"
grep -Fq 'ls: {"status":139,"output":"","error":"unsupported Toolbox trap a8fe at 47e07928' "$work/log"
grep -Fq 'CommandShell: {"status":139,"output":"","error":"unsupported Toolbox trap a063 at 47e09762' "$work/log"
if [[ -n $system ]]; then grep -Fq 'request app: "Finder"' "$work/log"; fi
