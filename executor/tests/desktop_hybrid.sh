#!/bin/bash
# H1 baseline. Run against a private extract.py --hybrid directory.
set -euo pipefail
bin=$1 root=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
args=(--data "$work/data" --timeout 30 --screenshot "$work/s.png" --screenshot-delay 1 --quit)
for name in bin/{ls,sh} shlib/{libc1_s,libmac1_s} mac/bin/{cmdo,%cmdo,Commando,CommandShell,%CommandShell} mac/lib/cmdo/l/ls; do
    [[ -f "$root/$name" ]] || { echo "Missing fixture $name" >&2; exit 1; }
    args+=(--request "aux-load /$name $root/$name")
done
QT_QPA_PLATFORM=offscreen EXECUTOR_AUX_TRACE=1 "$bin" "${args[@]}" \
    --request $'aux-exec /mac/bin/cmdo\nls' \
    --request 'aux-exec /mac/bin/CommandShell' >"$work/log" 2>&1 || { tail -30 "$work/log"; exit 1; }
grep -E 'trap(0|15) #|^  (path|unsupported)|request aux-|^ls:' "$work/log"
[[ $(grep -c 'request aux-load .*: true$' "$work/log") == 10 ]]
grep -Fxq '  path /mac/bin/%cmdo' "$work/log"
grep -Fxq '  path /mac/bin/%CommandShell' "$work/log"
[[ $(grep -Fc '"status":1,"output":"Can'\''t open user interface device\u000a/dev/uinter0: No such file or directory\u000a","error":""' "$work/log") == 2 ]]
