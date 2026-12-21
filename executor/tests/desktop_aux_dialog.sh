#!/bin/bash
# Synthetic COFF on Executor's built-in System. No Apple inputs.
set -euo pipefail
command -v m68k-linux-gnu-as >/dev/null && command -v m68k-linux-gnu-objcopy >/dev/null || exit 77
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for truncate in 0 1 2 3 4 5 6 7 8 9 10 11; do
    m68k-linux-gnu-as -I "$(dirname "$0")" --defsym "truncate=$truncate" "$(dirname "$0")/aux_dialog.s" -o "$work/test.o"
    m68k-linux-gnu-objcopy -O binary -j .text "$work/test.o" "$work/$truncate"
done
m68k-linux-gnu-objcopy -O binary -j .menu "$work/test.o" "$work/R"
m68k-linux-gnu-objcopy -O binary -j .tool "$work/test.o" "$work/T"
QT_QPA_PLATFORM=offscreen "$1" --data "$work/data" --timeout 30 \
    --screenshot "$work/s.png" --screenshot-delay 1 --quit \
    --request "aux-load /T $work/T" --request "aux-load /terminal $work/10" \
    --request "aux-load /badconfig $work/11" --request 'aux-exec /badconfig' \
    --request 'aux-exec /terminal'  --request aux-poll --request drawn \
    --request "aux-load /good $work/0" --request "aux-load /short $work/1" \
    --request "aux-load /R $work/R" --request "aux-load /menu $work/7" --request 'aux-exec /menu' \
    --request "aux-load /baditem $work/8" --request 'aux-exec /baditem' \
    --request "aux-load /badmdef $work/9" --request 'aux-exec /badmdef' \
    --request "aux-load /tmnew $work/5" --request 'aux-exec /tmnew' \
    --request "aux-load /ctbptr $work/6" --request 'aux-exec /ctbptr' \
    --request "aux-load /month $work/3" --request 'aux-exec /month' \
    --request "aux-load /pointer $work/4" --request 'aux-exec /pointer' \
    --request "aux-load /wrap $work/2" --request 'aux-exec /wrap' \
    --request 'aux-exec /good' --request aux-poll --request 'aux-exec /short' \
    --request 'aux-exec /good' --request aux-poll \
    >"$work/log" 2>&1 || { tail -25 "$work/log"; exit 1; }
grep -F 'request aux-' "$work/log"
[[ $(grep -Fc 'request aux-poll: {"status":0,"output":"","error":""}' "$work/log") == 3 ]]
grep -Fq 'request aux-exec /short: {"status":139,"output":"","error":"unsupported Toolbox trap a97d ' "$work/log"
grep -Fq 'request aux-exec /wrap: {"status":139,"output":"","error":"unsupported Toolbox trap a886 ' "$work/log"
grep -Fq 'request aux-exec /month: {"status":139,"output":"","error":"unsupported Toolbox trap a9c7 ' "$work/log"
grep -Fq 'request aux-exec /pointer: {"status":139,"output":"","error":"unsupported Toolbox trap a039 ' "$work/log"
grep -Fq 'request aux-exec /tmnew: {"status":139,"output":"","error":"unsupported Toolbox trap a08b ' "$work/log"
grep -Fq 'request aux-exec /ctbptr: {"status":139,"output":"","error":"unsupported Toolbox trap a08b ' "$work/log"
grep -Fq 'request aux-exec /menu: {"status":0,"output":"","error":""}' "$work/log"
for name in baditem badmdef; do
    grep -Fq "request aux-exec /$name:"' {"status":139,"output":"","error":"unsupported Toolbox trap a9bf ' "$work/log"
done
grep -F 'request drawn:' "$work/log" | grep -Fq '"COFF terminal","Ready"'
grep -Fq 'request aux-exec /badconfig: {"status":139,"output":"","error":"unsupported Toolbox trap a08b ' "$work/log"
