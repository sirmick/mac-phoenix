#!/bin/bash
# Use a private copy of the original 3.1.1 tools. No Apple files in Git.
set -euo pipefail
bin=$1 system=$2 root=$3
[[ -f "$system" && -f "$root/bin/sh" ]] || exit 77
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
args=(--data "$work/data" --system "$system" --screenshot "$work/screen.png" --screenshot-delay 1 --quit --timeout 45)
for file in bin/{sh,cat,expr,grep,ls} shlib/libc1_s; do
    args+=(--request "aux-load /$file $root/$file")
done
if [[ -f "$root/bin/probe" ]]; then
    args+=(--request "aux-load /bin/probe $root/bin/probe" --request "aux-exec /bin/probe")
fi
QT_QPA_PLATFORM=offscreen "$bin" "${args[@]}" \
    --request 'aux-shell echo one | grep one | cat; expr 6 + 7; exit 23' \
    --request 'aux-shell echo hello | cat | cat' \
    --request 'aux-shell echo first >/tmp/a; echo second >>/tmp/a; cat /tmp/a' \
    --request 'aux-shell exit 42' --request app >"$work/log" 2>&1 || { tail -25 "$work/log"; exit 1; }
grep -F '[desktop] request' "$work/log"
grep -Fq '{"status":23,"output":"one\u000a13\u000a","error":""}' "$work/log"
grep -Fq '{"status":0,"output":"hello\u000a","error":""}' "$work/log"
grep -Fq '{"status":0,"output":"first\u000asecond\u000a","error":""}' "$work/log"
grep -Fq '{"status":42,"output":"","error":""}' "$work/log"
grep -Fq 'request app: "Finder"' "$work/log"
if [[ -f "$root/bin/probe" ]]; then
    grep -Fq '{"status":9,"output":"ok","error":""}' "$work/log"
fi
