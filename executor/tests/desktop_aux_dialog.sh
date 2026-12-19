#!/bin/bash
# Synthetic COFF on Executor's built-in System. No Apple inputs.
set -euo pipefail
command -v m68k-linux-gnu-as >/dev/null && command -v m68k-linux-gnu-objcopy >/dev/null || exit 77
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for truncate in 0 1; do
    m68k-linux-gnu-as --defsym "truncate=$truncate" "$(dirname "$0")/aux_dialog.s" -o "$work/test.o"
    m68k-linux-gnu-objcopy -O binary -j .text "$work/test.o" "$work/$truncate"
done
QT_QPA_PLATFORM=offscreen "$1" --data "$work/data" --timeout 30 \
    --screenshot "$work/s.png" --screenshot-delay 1 --quit \
    --request "aux-load /good $work/0" --request "aux-load /short $work/1" \
    --request 'aux-exec /good' --request aux-poll --request 'aux-exec /short' \
    --request 'aux-exec /good' --request aux-poll \
    >"$work/log" 2>&1 || { tail -25 "$work/log"; exit 1; }
grep -F 'request aux-' "$work/log"
[[ $(grep -Fc 'request aux-poll: {"status":0,"output":"","error":""}' "$work/log") == 2 ]]
grep -Fq 'request aux-exec /short: {"status":139,"output":"","error":"unsupported Toolbox trap a97d ' "$work/log"
