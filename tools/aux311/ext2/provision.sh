#!/bin/bash
# Build only a fresh private image. A failed copy or fsck never publishes it.
set -euo pipefail
umask 077
if [[ $# != 3 || $3 != *.ext2 ]]; then
    echo "usage: $0 PROVISION_BINARY Q800.raw NEW.ext2" >&2
    exit 2
fi
if [[ -e $3 || -L $3 ]]; then
    echo "refusing existing destination" >&2
    exit 1
fi
image=$(mktemp -- "$3.XXXXXXXX")
trap 'rm -f -- "$image"' EXIT
mke2fs -q -t ext2 -b 4096 -I 256 -O none,filetype,sparse_super,large_file -F "$image" 1024M
"$1" "$2" "$image"
e2fsck -fn "$image"
ln -T -- "$image" "$3"
