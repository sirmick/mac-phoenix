"""Run a short command through the Qt Executor session and Apple's /bin/sh."""

import argparse
import json
import os
import re
from pathlib import Path
import subprocess
import tempfile

from extract import PROGRAMS


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', help='command for A/UX sh -c')
    parser.add_argument('--root', type=Path, default=Path.home() / 'storage/work/aux311-lemu/userland')
    parser.add_argument('--executor', type=Path,
                        default=Path(__file__).resolve().parents[2] / 'build/executor-desktop')
    parser.add_argument('--system', type=Path, help='optional Apple System disk')
    args = parser.parse_args()
    if not args.executor.is_file():
        parser.error(f'build executor-desktop first ({args.executor})')
    if not (args.root / 'bin/sh').is_file():
        parser.error(f'no bin/sh under {args.root}, see extract.py')
    if not args.command or '\n' in args.command or '\r' in args.command:
        parser.error('expected a single nonempty command line')
    with tempfile.TemporaryDirectory() as work:
        cmd = [args.executor, '--data', work + '/data', '--timeout', '35',
               '--screenshot', work + '/screen.png', '--screenshot-delay', '1', '--quit']
        if args.system:
            cmd += ['--system', args.system]
        for name in PROGRAMS:
            source = args.root / name
            if source.is_file():
                cmd += ['--request', f'aux-load /{name} {source}']
        cmd += ['--request', 'aux-shell ' + args.command, '--request', 'aux-eof']
        cmd += ['--request', 'aux-poll'] * 12
        run = subprocess.run(cmd, env=dict(os.environ, QT_QPA_PLATFORM='offscreen'),
                             capture_output=True, timeout=45)
    log = run.stderr.decode(errors='replace')
    if run.returncode:
        raise SystemExit(log[-2000:])
    for line in log.splitlines():
        if not line.startswith('[desktop] request aux-'):
            continue
        if line.endswith(': true'):
            continue
        match = re.search(r': (\{"(?:status|error)":.*\})$', line)
        if not match:
            raise SystemExit(line)
        reply = json.loads(match[1])
        if reply.get('error'):
            raise SystemExit(reply['error'])
        print(reply['output'], end='')
        if reply['status'] >= 0:
            return reply['status']
    raise SystemExit('command still running after the request budget')


if __name__ == '__main__':
    raise SystemExit(main())
