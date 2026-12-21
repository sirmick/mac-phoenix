#!/bin/bash
# Original Commando ls or grep. Run against a private extract.py --hybrid directory.
set -euo pipefail
bin=$1 root=$2
system=${3:-}
pairs=${4:-1}
[[ $pairs =~ ^[1-9][0-9]*$ ]] || exit 2
jobs=$((2 * pairs))
command=${AUX_COMMAND:-ls}
[[ $command == ls || $command == grep ]] || exit 2
pick=${AUX_FILES:-0}
[[ $pick == 0 || ($pick == 1 && $command == grep) ]] || exit 2
option=${AUX_ALL:-0}
[[ $command == ls || $option == 0 ]] || exit 2
[[ $option == 0 || $option == 1 ]] || exit 2
redirect=${AUX_REDIRECT:-0}
[[ $redirect == 0 || ($redirect == 1 && $command == ls && $option == 0) ]] || exit 2
key=${AUX_KEY:-return}
[[ $key == return || $key == command-period ]] || exit 2

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
args=(--data "$work/data" --timeout 30 --screenshot "$work/s.png" --screenshot-delay 3 --quit)
if [[ -n $system ]]; then args+=(--system "$system"); fi
for name in "bin/$command" bin/sh shlib/{libc1_s,libmac1_s} mac/bin/{cmdo,%cmdo,Commando,CommandShell,%CommandShell} "mac/lib/cmdo/${command:0:1}/$command"; do
    [[ -f "$root/$name" ]] || { echo "Missing fixture $name" >&2; exit 1; }
    args+=(--request "aux-load /$name $root/$name")
done
if ((pick)); then
    printf 'alpha\nbeta\n' >"$work/lines"
    args+=(--request "aux-load /tmp/lines $work/lines")
fi
for ((i=0; i<pairs; ++i)); do
    # Run the actual child shell through CommandShell's TMKey callback.
    args+=(--request 'aux-exec /mac/bin/CommandShell')
    for ((n=0; n<32; ++n)); do args+=(--request aux-poll); done
    args+=(--request app)
    for message in 0e65 0863 0468 1f6f 3120 2370 1174 1079 return; do
        args+=(--request "aux-key $message")
        for ((n=0; n<4; ++n)); do args+=(--request aux-poll); done
    done
    for ((n=0; n<12; ++n)); do args+=(--request aux-poll); done
    args+=(--request drawn --request aux-stop --request app)
    args+=(--request $'aux-exec /mac/bin/cmdo\n'"$command")
    # Layout takes several bounded turns. The outer Qt request list is fixed.
    for ((n=0; n<24; ++n)); do args+=(--request aux-poll); done
    args+=(--request app)
    # Delay(8) needs real elapsed time. Send the last key and allow the
    # normal event loop to finish the job before the screenshot.
    if ((i + 1 == pairs)); then
        if [[ $command == grep ]]; then
            # Same pattern and stdin as the reference. The ADB messages
            # enter the live text field and trigger the preview callbacks.
            if ((!pick)); then args+=(--request $'aux-input alpha\nbeta\n'); fi
            args+=(--request aux-eof --request 'aux-key 0e65' --request aux-poll --request 'aux-key 1174' --request aux-poll)
            if ((pick)); then
                # Files to search, type tmp, Open, Add, Done.
                for event in 'aux-click 185 182' 'aux-key 1174' 'aux-key 2e6d' 'aux-key 2370' \
                             'aux-click 437 322' 'aux-click 437 322' 'aux-click 437 219'; do
                    args+=(--request "$event")
                    for ((turn=0; turn<5; ++turn)); do args+=(--request aux-poll); done
                done
            fi
        elif ((redirect)); then
            # Actual mouse-down and release positions in the two popup menus.
            # Type h4ot and h4err in the two SFPPutFile dialogs.
            for event in 'aux-click 495 254' 'aux-drag 150 145 150 161' \
                         'aux-key 0468' 'aux-key 1534' 'aux-key 1f6f' 'aux-key 1174' 'aux-key return' \
                         'aux-drag 370 145 370 161' 'aux-key 0468' 'aux-key 1534' 'aux-key 0e65' \
                         'aux-key 0f72' 'aux-key 0f72' 'aux-key return' 'aux-click 503 263'; do
                args+=(--request "$event")
                for ((turn=0; turn<5; ++turn)); do args+=(--request aux-poll); done
            done
        elif ((option)); then
            args+=(--request 'aux-click 107 221' --request aux-poll --request aux-poll)
        fi
        args+=(--request "aux-key $key")
    else
        args+=(--request aux-stop)
    fi
done
QT_QPA_PLATFORM=offscreen EXECUTOR_AUX_TRACE=1 "$bin" "${args[@]}" >"$work/log" 2>&1 || { tail -30 "$work/log"; exit 1; }
if grep -Eq '\[Executor\] fatal:|syn68k: illegal instruction' "$work/log"; then
    grep -A18 -E '\[Executor\] fatal:|syn68k: illegal instruction' "$work/log"
    exit 1
fi
grep -E 'trap(0|15) #|^  (bridge|path|unsupported|47e|InitGraf|manager|MenuKey|OpenPort|TENew|First control|EqualString|PtrToHand|callback|TESetText|DialogSelect|NewDialog|ShowWindow|UpdateDialog|WNE|Pack3|PopUpMenuSelect|ExitToShell|GetMenu|InsertMenu|OpenResFile|Get1Resource|InitZone|LoadSeg|PBGetWDInfo|PBOpenWD|UI_ATTACHLAYER|AUXDispatch|OSDispatch|EventAvail)|request aux-|request drawn: .*"# echo pty","pty","# "|^ls:' "$work/log"
[[ $(grep -c 'request aux-load .*: true$' "$work/log") == "$((10 + pick))" ]]
grep -Fxq '  path /mac/bin/%cmdo' "$work/log"
grep -Fxq '  path /mac/bin/%CommandShell' "$work/log"
[[ $(grep -Ec '^  47e08352 NewPtr\(52\) -> [0-9a-f]{8} MemErr=0$' "$work/log") == "$((jobs + pairs))" ]]
[[ $(grep -Ec '^  PBOpenWD result=-43 path\(hex\)=2f6d61632f62696e$' "$work/log") == "$jobs" ]]
[[ $(grep -Fc '47e083ac DisposePtr(00e00000) MemErr=0' "$work/log") == "$((jobs + 1))" ]]
[[ $(grep -Fc 'UI_ATTACHLAYER CurApRefNum=2 fork=334' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'UI_ATTACHLAYER CurApRefNum=2 fork=75360' "$work/log") == "$pairs" ]]
for selector in 47 46; do
    [[ $(grep -Fc "AUXDispatch selector=$selector result=0" "$work/log") == "$jobs" ]]
done
[[ $(grep -Fc 'EventAvail what=15 ' "$work/log") == "$jobs" ]]
[[ $(grep -Fc 'EventAvail what=0 ' "$work/log") == "$((3 * jobs))" ]]
[[ $(grep -Ec '^  InitGraf A5=00008000 slot=00007ffc port=00000000 seed=1 row=[1-9][0-9]* gray=aa55aa55$' "$work/log") == "$jobs" ]]
for op in a912 a930 a9cc a97b; do
    [[ $(grep -Fc "manager $op port=00008100" "$work/log") == "$jobs" ]]
done
[[ $(grep -Fc 'manager a8fe port=00000000' "$work/log") == "$jobs" ]]
[[ $(grep -Fc 'MenuKey a047 vector=00e00000 result=0' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'PBOpenWD default ref=8003' "$work/log") == "$jobs" ]]
[[ $(grep -Fc 'PBGetWDInfo ref=0000 result=0' "$work/log") == "$pairs" ]]
for mark in 'GetMenuBar handle=00009000' "OpenResFile /mac/lib/cmdo/${command:0:1}/$command ref=-1 err=-39" \
            'InitZone size=200000 masters=64' 'OpenResFile /mac/bin/Commando ref=4 err=0' \
            'Get1Resource type=434f4445 id=0 bytes=1952' 'LoadSeg id=1 count=120 bytes=26838' \
            'LoadSeg id=14 count=1 bytes=2574' 'LoadSeg id=3 count=24 bytes=10874' \
            'LoadSeg id=11 count=2 bytes=2950' 'GetResource type=636d646c id=129 bytes=506'; do
    [[ $(grep -Fc "$mark" "$work/log") == "$pairs" ]]
done
[[ $(grep -Fc 'LoadSeg id=2 count=21 bytes=15722' "$work/log") == "$((3 * pairs))" ]]
[[ $(grep -Ec '^  OpenPort port=[[:xdigit:]]+ vis=[[:xdigit:]]+ clip=[[:xdigit:]]+ bounds=01e00280 clipTL=80018001' "$work/log") == "$jobs" ]]
[[ $(grep -Fc 'TENew handle=' "$work/log") == "$pairs" ]]
if [[ $command == grep ]]; then
    items=30
    dialogs=1
    grep -Fq 'NewDialog items=30 bytes=604' "$work/log"
    grep -Fq 'callback CDEF 10 ' "$work/log"
    grep -Fq 'callback CDEF 0 ' "$work/log"
    grep -Fq 'callback userItem 25 ' "$work/log"
    [[ $(grep -Fc 'bridge a9dc 0 returned' "$work/log") == 2 ]]
    grep -Eq '^  TESetText .* bytes=7$' "$work/log"
else
    items=28
    dialogs=3
    for mark in 'PtrToHand bytes=682 first=001b' 'NewDialog items=28 bytes=682' \
                'NewDialog items=25 bytes=608' 'NewDialog items=16 bytes=248'; do
        [[ $(grep -Fc "$mark" "$work/log") == "$pairs" ]]
    done
    # The successful Q800 path up to ShowWindow. The environment contains
    # fewer variables, so check the two successful SHELL lookups separately.
    [[ $(grep -Fc 'First control type=6 titleBytes=10 value=0' "$work/log") == "$pairs" ]]
    [[ $(grep -Fc 'EqualString lengths=00050005 result=0' "$work/log") == "$((2 * pairs))" ]]
    for expected in a98d=65 a954=24 a98e=30 a95d=22 a963=30 a95b=3 a958=4 a813=3 a9d1=3 \
                    a931=2 a826=11 a943=22 a946=2 a024=11 a025=11; do
        extra=0
        case ${expected%=*} in
            a98d) extra=$((2 + 2 * option)) ;;
            a95d) extra=2 ;;
            a963) extra=$option ;;
        esac
        # Exclude each CommandShell startup from the Commando counts.
        count=$(awk -v op="${expected%=*}" '$1 == "path" { if ($2 == "/mac/bin/%cmdo") cmdo=1; if ($2 == "/mac/bin/%CommandShell") cmdo=0 }
            cmdo && $1 == "bridge" && $2 == op && $4 == "returned" { n++ }
            END { print n+0 }' "$work/log")
        # Redirection reuses some of the startup APIs.
        baseline=$((${expected#*=} * pairs + extra))
        ((count == baseline || (redirect && count > baseline)))
    done
    grep -Fq 'callback CDEF 9 ' "$work/log"
    grep -Fq 'callback userItem 21 ' "$work/log"
    grep -Fq 'callback userItem 23 ' "$work/log"
    if ((redirect)); then
        [[ $(grep -Fc 'PopUpMenuSelect menu=235 choice=2' "$work/log") == 2 ]]
        for name in h4ot h4err; do
            grep -Fxq "  Pack3 redirect reply=1 name=$name" "$work/log"
            if [[ $key == return ]]; then grep -Fxq "  path /$name" "$work/log"; fi
        done
    fi
    if ((option)); then
        grep -Fq 'DialogSelect item=4 part=11' "$work/log"
        grep -Eq '^  TESetText .* bytes=5$' "$work/log"
    fi
fi
# The first dialog owns the front layer and receives an update before
# keyboard delivery. Repeated pairs reuse the imported files.
[[ $(grep -Fc 'request app: "cmdo"' "$work/log") == "$pairs" ]]
grep -Fq "request aux-key $key: true" "$work/log"
[[ $(grep -Fc 'bridge a983 0 returned' "$work/log") == "$dialogs" ]]
if grep -Eq 'DisposePtr.*MemErr=-' "$work/log"; then exit 1; fi
grep -Fq 'ExitToShell SIGTERM handler=10000496' "$work/log"
if [[ $key == return ]]; then
    grep -Fq 'WNE key=0000240d' "$work/log"
    grep -Fq 'bridge a916 0 returned' "$work/log"
    grep -Fxq '  path /bin/sh' "$work/log"
    if [[ $command == grep ]]; then
        if ((pick)); then
            grep -Fq 'Pack3 files=1 ' "$work/log"
            grep -Fxq '  path /tmp/lines' "$work/log"
        fi
        grep -Eq '^2 .* trap0 #4 00000001 [0-9a-f]+ 00000005$' "$work/log"
    fi
    grep -Fxq "  path /bin/$command" "$work/log"
    grep -Eq '^2 .* trap0 #59 ' "$work/log"
    grep -Eq '^2 .* trap0 #4 00000001 ' "$work/log"
    grep -Eq '^2 .* trap0 #1 00000000 ' "$work/log"
    grep -Eq '^1 .* trap0 #1 00000000 ' "$work/log"
else
    grep -Fq 'WNE key=00002f2e' "$work/log"
    grep -Eq '^1 .* trap0 #1 00000001 ' "$work/log"
    if grep -q '^1 .* trap0 #59 ' "$work/log"; then exit 1; fi
fi
awk -v count="$items" '$1 == "NewDialog" && $2 == "items=" count { first=$4 }
     /ShowWindow dp=/ && $2 == first && substr($3,7) == substr(first,4) { visible=1 }
     /UpdateDialog dp=/ && visible && $2 == first { updates++; visible=0 }
     END { exit updates != expected }' expected="$pairs" "$work/log"
# Each CommandShell launch builds a private menu bar and initializes its hidden terminal.
for id in 128 129 130 131 132 133 134; do
    [[ $(grep -Fc "GetMenu id=$id " "$work/log") == "$pairs" ]]
    [[ $(grep -Fc "InsertMenu id=$id before=0 " "$work/log") == "$pairs" ]]
done
for op in a94d a951 a9ba a992; do
    [[ $(grep -Fc "bridge $op 0 returned" "$work/log") == "$pairs" ]]
done
for selector in 1025 1281 769; do
    [[ $(grep -Fc "bridge a08b $selector returned" "$work/log") == "$pairs" ]]
done
[[ $(grep -Fc 'bridge a08b 796 returned' "$work/log") == "$((5 * pairs))" ]]
for selector in 799 770; do
    [[ $(grep -Fc "bridge a08b $selector returned" "$work/log") == "$((3 * pairs))" ]]
done
[[ $(grep -Fc 'bridge a913 0 returned' "$work/log") == "$((3 * pairs))" ]]
[[ $(grep -Fc 'request app: "CommandShell"' "$work/log") == "$pairs" ]]
[[ $(grep -Fc '  path /dev/ptyC1' "$work/log") == "$pairs" ]]
[[ $(grep -Fc 'bridge a08b 772 returned' "$work/log") == "$((9 * pairs))" ]]
[[ $(grep -Fc '"# echo pty","pty","# "' "$work/log") == "$pairs" ]]
if grep -Eq 'bridge .* stopped|"status":139' "$work/log"; then exit 1; fi
if [[ -n $system ]]; then
    grep -Fq 'app Finder)' "$work/log"
    [[ $(grep -Fc 'request app: "Finder"' "$work/log") == "$pairs" ]]
fi
