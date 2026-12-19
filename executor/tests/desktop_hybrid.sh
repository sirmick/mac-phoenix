#!/bin/bash
# First H2 bridge. Run against a private extract.py --hybrid directory.
set -euo pipefail
bin=$1 root=$2
system=${3:-}
pairs=${4:-1}
[[ $pairs =~ ^[1-9][0-9]*$ ]] || exit 2
jobs=$((2 * pairs))

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
args=(--data "$work/data" --timeout 30 --screenshot "$work/s.png" --screenshot-delay 1 --quit)
if [[ -n $system ]]; then args+=(--system "$system"); fi
for name in bin/{ls,sh} shlib/{libc1_s,libmac1_s} mac/bin/{cmdo,%cmdo,Commando,CommandShell,%CommandShell} mac/lib/cmdo/l/ls; do
    [[ -f "$root/$name" ]] || { echo "Missing fixture $name" >&2; exit 1; }
    args+=(--request "aux-load /$name $root/$name")
done
for ((i=0; i<pairs; ++i)); do
    args+=(--request $'aux-exec /mac/bin/cmdo\nls')
    # Layout takes several bounded turns. The outer Qt request list is fixed.
    for ((n=0; n<24; ++n)); do args+=(--request aux-poll); done
    args+=(--request app --request aux-stop --request 'aux-exec /mac/bin/CommandShell' --request app)
done
QT_QPA_PLATFORM=offscreen EXECUTOR_AUX_TRACE=1 "$bin" "${args[@]}" >"$work/log" 2>&1 || { tail -30 "$work/log"; exit 1; }
if grep -Eq '\[Executor\] fatal:|syn68k: illegal instruction' "$work/log"; then
    grep -A18 -E '\[Executor\] fatal:|syn68k: illegal instruction' "$work/log"
    exit 1
fi
grep -E 'trap(0|15) #|^  (bridge|path|unsupported|47e|InitGraf|manager|MenuKey|OpenPort|TENew|First control|EqualString|PtrToHand|NewDialog|ShowWindow|UpdateDialog|WNE|GetMenuBar|OpenResFile|Get1Resource|InitZone|LoadSeg|PBGetWDInfo|PBOpenWD|UI_ATTACHLAYER|AUXDispatch|OSDispatch|EventAvail)|request aux-|^ls:' "$work/log"
[[ $(grep -c 'request aux-load .*: true$' "$work/log") == 10 ]]
grep -Fxq '  path /mac/bin/%cmdo' "$work/log"
grep -Fxq '  path /mac/bin/%CommandShell' "$work/log"
[[ $(grep -Ec '^  47e08352 NewPtr\(52\) -> [0-9a-f]{8} MemErr=0$' "$work/log") == "$jobs" ]]
[[ $(grep -Ec '^  PBOpenWD result=-43 path\(hex\)=2f6d61632f62696e$' "$work/log") == "$jobs" ]]
[[ $(grep -Fc '47e083ac DisposePtr(00e00000) MemErr=0' "$work/log") == "$jobs" ]]
[[ $(grep -Fc 'UI_ATTACHLAYER CurApRefNum=2 fork=334' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'UI_ATTACHLAYER CurApRefNum=2 fork=75360' "$work/log") == "$pairs" ]]
for selector in 47 46; do
    [[ $(grep -Fc "AUXDispatch selector=$selector result=0" "$work/log") == "$jobs" ]]
done
[[ $(grep -Fc 'EventAvail what=15 ' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'EventAvail what=0 ' "$work/log") == "$((3 * pairs))" ]]
[[ $(grep -Ec '^  InitGraf A5=00008000 slot=00007ffc port=00000000 seed=1 row=[1-9][0-9]* gray=aa55aa55$' "$work/log") == "$jobs" ]]
for op in a912 a930 a9cc a97b; do
    [[ $(grep -Fc "manager $op port=00008100" "$work/log") == "$jobs" ]]
done
[[ $(grep -Fc 'manager a8fe port=00000000' "$work/log") == "$jobs" ]]
[[ $(grep -Fc 'MenuKey a047 vector=00e00000 result=0' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'PBOpenWD default ref=8003' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'PBGetWDInfo ref=0000 result=0' "$work/log") == "$pairs" ]]
for mark in 'GetMenuBar handle=00009000' 'OpenResFile /mac/lib/cmdo/l/ls ref=-1 err=-39' \
            'InitZone size=200000 masters=64' 'OpenResFile /mac/bin/Commando ref=4 err=0' \
            'Get1Resource type=434f4445 id=0 bytes=1952' 'LoadSeg id=1 count=120 bytes=26838' \
            'LoadSeg id=14 count=1 bytes=2574' 'LoadSeg id=3 count=24 bytes=10874' \
            'LoadSeg id=11 count=2 bytes=2950' 'GetResource type=636d646c id=129 bytes=506' \
            'PtrToHand bytes=682 first=001b' 'NewDialog items=28 bytes=682' \
            'NewDialog items=25 bytes=608' 'NewDialog items=16 bytes=248'; do
    [[ $(grep -Fc "$mark" "$work/log") == "$pairs" ]]
done
[[ $(grep -Fc 'LoadSeg id=2 count=21 bytes=15722' "$work/log") == "$((3 * pairs))" ]]
[[ $(grep -Ec '^  OpenPort port=[[:xdigit:]]+ vis=[[:xdigit:]]+ clip=[[:xdigit:]]+ bounds=01e00280 clipTL=80018001' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'TENew handle=' "$work/log") == "$pairs" ]]
# The successful Q800 path up to ShowWindow. The environment contains
# fewer variables, so check the two successful SHELL lookups separately.
[[ $(grep -Fc 'First control type=6 titleBytes=10 value=0' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'EqualString lengths=00050005 result=0' "$work/log") == "$((2 * pairs))" ]]
for expected in a98d=65 a954=24 a98e=30 a95d=22 a963=30 a95b=3 a958=4 a813=3 a9d1=3 \
                a931=2 a826=11 a943=22 a946=2 a024=11 a025=11; do
    [[ $(grep -Fc "bridge ${expected%=*} 0 returned" "$work/log") == "$((${expected#*=} * pairs))" ]]
done
# The first dialog owns the front layer and receives an update before
# cancellation. The subsequent job reuses the imported files.
[[ $(grep -Fc 'request app: "cmdo"' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'request aux-stop: true' "$work/log") == "$pairs" ]]
awk '/NewDialog items=28 / { first=$4 }
     /ShowWindow dp=/ && $2 == first && substr($3,7) == substr(first,4) { visible=1 }
     /UpdateDialog dp=/ && visible && $2 == first { updates++; visible=0 }
     END { exit updates != expected }' expected="$pairs" "$work/log"
[[ $(grep -Fc 'CommandShell: {"status":139,"output":"","error":"unsupported Toolbox trap a08b at 1002825a' "$work/log") == "$pairs" ]]
if [[ -n $system ]]; then
    [[ $(grep -Fc 'request app: "Finder"' "$work/log") == "$pairs" ]]
fi
