"""Probe /FILES and command directories on a trusted private Q800 disk. No arguments,
closed input and a fresh unsaved UNIX session per path. Emit JSON lines.
This measures startup and missing syscall routes, not command correctness.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from extract import read_files


def probe(binary, raw, overlay, path):
    try:
        run = subprocess.run([binary, '--probe-command', raw, overlay, path],
                             stdin=subprocess.DEVNULL, capture_output=True,
                             env=dict(os.environ, EXECUTOR_AUX_TRACE='1'), timeout=5)
    except subprocess.TimeoutExpired:
        return {'timeout': True}
    if run.returncode:
        raise RuntimeError(f'probe failed for {path!r} (host status {run.returncode})')
    missing = re.findall(rb'^  unsupported (\d+)$', run.stderr, re.M)
    return {'status': int(run.stdout), 'unsupported': sorted(set(map(int, missing)))}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('binary', type=Path, help='native executor_aux_tests')
    ap.add_argument('raw', type=Path)
    args = ap.parse_args()
    with args.raw.open('rb') as image:
        dirs = 'bin usr/bin usr/ucb etc usr/etc usr/bin/X11 usr/games mac/bin usr/local/bin'.split()
        files = dict(read_files(image, ['FILES'], command_dirs=dirs))
        manifest = files.pop('FILES')
    catalogue = set()
    for line in manifest.splitlines():
        name, _, description = line.rpartition(b'\t')
        if description.startswith((b'binary executable', b'executable shell')):
            catalogue.add(name.strip())
    if not catalogue or any(not p.startswith(b'/') or b'\0' in p for p in catalogue):
        ap.error('unexpected /FILES catalogue')
    paths = catalogue | {b'/' + name.encode('latin1') for name in files}
    with tempfile.TemporaryDirectory() as tmp:
        for i, path in enumerate(sorted(paths)):
            result = probe(args.binary, args.raw, Path(tmp) / str(i), path)
            print(json.dumps({'path': path.decode('latin1'), 'catalogue': path in catalogue, **result}), flush=True)


if __name__ == '__main__':
    main()
