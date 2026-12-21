"""Open Commando definitions on Qt without executing the selected commands.

Read only a trusted local Q800 image. Keep extracted files and logs private.
The JSON output contains only command names and startup results.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from extract import read_files


def probe(binary, system, common, batch):
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        args = [binary, '--system', system, '--data', work / 'data', '--timeout', '30',
                '--screenshot', work / 'screen.png', '--screenshot-delay', '0.25', '--quit']

        def request(op):
            args.extend(['--request', op])

        # No disk-supplied name is used as a host path.
        for i, (name, data) in enumerate(common + batch):
            local = work / str(i)
            local.write_bytes(data)
            request(f'aux-load /{name} {local}')
        for path, _ in batch:
            request('aux-exec /mac/bin/cmdo\n' + path.split('/')[-1])
            for _ in range(32):
                request('aux-poll')
            request('app')
            request('drawn')
            request('aux-stop')
        try:
            p = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               env=dict(os.environ, QT_QPA_PLATFORM='offscreen', EXECUTOR_AUX_TRACE='1'),
                               timeout=45)
            log = p.stdout.decode(errors='replace')
        except subprocess.TimeoutExpired:
            return {}
        if p.returncode or '[Executor] fatal:' in log or 'syn68k: illegal instruction' in log:
            return {}
        if log.count('request aux-load ') != len(common) + len(batch) or not all(
                line.endswith(': true') for line in log.splitlines() if 'request aux-load ' in line):
            return {}
        results = {}
        for part in log.split('[desktop] request aux-exec /mac/bin/cmdo\n')[1:]:
            name = part.partition(':')[0]
            frames = re.findall(r'^\[desktop\] request drawn: (.+)$', part, re.M)
            if not frames:
                continue
            try:
                drawn = json.loads(frames[-1])
            except ValueError:
                continue
            trap = re.search(r'unsupported Toolbox trap ([0-9a-f]{4})', part)
            if trap:
                code = trap[1].upper()
                # Qt prints requests asynchronously. Associate a proc ID
                # only with a single-command replay, never by log proximity.
                if code == 'A954' and len(batch) == 1:
                    proc = re.search(r'NewControl unsupported proc=([0-9a-f]{4})', log)
                    if proc:
                        code += '/' + proc[1].upper()
                results[name] = code
            elif 'request app: "cmdo"' in part and name + ' Options' in drawn:
                results[name] = 'drawn'
            else:
                results[name] = 'unconfirmed'
        return results


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('binary', type=Path)
    ap.add_argument('system', type=Path)
    ap.add_argument('raw', type=Path)
    ap.add_argument('output', type=Path)
    ap.add_argument('--only', nargs='+', metavar='COMMAND', help='probe a subset by exact command name')
    a = ap.parse_args()
    if a.output.exists():
        ap.error('choose a new output file')
    with a.raw.open('rb') as image:
        common = list(read_files(image, 'mac/bin/cmdo mac/bin/%cmdo mac/bin/Commando shlib/libc1_s shlib/libmac1_s bin/sh'.split()))
        scripts = sorted(read_files(image, [], catalogue=True))
    if not scripts or len({p.split('/')[-1] for p, _ in scripts}) != len(scripts):
        ap.error('expected a non-empty catalogue with unique command names')
    if a.only:
        missing = set(a.only) - {p.split('/')[-1] for p, _ in scripts}
        if missing:
            ap.error('unknown definitions: ' + ', '.join(sorted(missing)))
        scripts = [(p, data) for p, data in scripts if p.split('/')[-1] in a.only]
    result = {}
    for i in range(0, len(scripts), 16):
        batch = scripts[i:i+16]
        rows = probe(a.binary, a.system, common, batch)
        for path, data in batch:
            name = path.split('/')[-1]
            if rows.get(name, 'unconfirmed') in ('unconfirmed', 'A954'):
                rows.update(probe(a.binary, a.system, common, [(path, data)]))
            result[name] = rows.get(name, 'unconfirmed')
        print(f'{len(result)}/{len(scripts)}', flush=True)
    with a.output.open('x') as output:
        json.dump(result, output, sort_keys=True, indent=2)
        output.write('\n')


if __name__ == '__main__':
    main()
