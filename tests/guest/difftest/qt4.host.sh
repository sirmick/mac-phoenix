#!/bin/bash
# qt4.host.sh DIR: the qt4 probe's movies on Host: (tests/lib/qtmovie.py).
set -e
python3 "$(cd "$(dirname "$0")/../../.." && pwd)/tests/lib/qtmovie.py" "$1" >/dev/null
rm -f "$1/manifest.txt"
