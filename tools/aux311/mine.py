"""Suggest Pascal and register bridge metadata from native ROMlib LLVM IR. Never edits YAML."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import shlex
import subprocess

import bridge


def direction(param, body):
    # Clang's parameter attributes alone cannot prove complete initialization.
    # An out suggestion still needs review for partial and conditional writes.
    if not param.startswith('ptr ') or not re.search(r'nocapture|captures\(none\)', param):
        return None
    if 'readonly' in param:
        return 'in'
    if 'writeonly' in param:
        return 'out'
    aliases = {param.split()[-1]}
    ops = set()
    for line in body.splitlines():
        address = re.search(r', ptr (%[-.\w]+)(?:,|$)', line)
        if not address or address[1] not in aliases:
            continue
        if ' = getelementptr ' in line:
            aliases.add(line.split()[0])
        elif ' = load ' in line:
            ops.add('load')
        elif line.lstrip().startswith('store '):
            ops.add('store')
    return 'inout' if len(ops) == 2 else None


def inspect(unit):
    path = Path(unit['file'])
    flags = [arg for arg in shlex.split(unit['command'])
             if arg.startswith(('-I', '-D', '-U', '-std='))]
    ir = subprocess.check_output(['clang++', *flags, '-O1', '-Wno-c++11-narrowing', '-w', '-S', '-emit-llvm',
                                  '-fno-discard-value-names', str(path), '-o', '-'],
                                 cwd=unit['directory'], text=True)
    results = {}
    # Itanium C++ name length includes any C_ prefix. Reject hidden parameters
    # and mismatched counts instead of shifting the guest argument positions.
    for match in re.finditer(r'^define .*?@_ZN8Executor(\d+)(\w+)\((.*)\) .*\{$', ir, re.M):
        name = match[2][:int(match[1])]
        params = match[3].split(', ')
        if any('sret' in p or 'byval' in p for p in params):
            continue
        body = ir[match.end():ir.index('\n}', match.end())]
        results[name] = [direction(p, body) for p in params]
    return results


def mine(database, names, jobs):
    units = {}
    locations = {}
    for unit in json.loads(database.read_text()):
        path = Path(unit['file'])
        if path.suffix != '.cpp' or bridge.CORE / 'romlib' not in path.parents:
            continue
        for number, line in enumerate(path.read_text().splitlines(), 1):
            if match := re.search(r'\bExecutor::(\w+)\s*\(', line):
                locations[match[1]] = f'{path.relative_to(bridge.CORE)}:{number}'
                if match[1] in names:
                    units[path] = unit
    with ThreadPoolExecutor(jobs) as pool:
        evidence = {name: params for result in pool.map(inspect, units.values())
                    for name, params in result.items()}
    return evidence, locations


def describe(f, inferred, stats):
    args = f.get('args', [])
    hints = [f'{key[4:]} {value}' for key, value in f.items() if key.startswith('aux-')]
    if '_register' in f:
        hints += [a.get('name', a['type']) + ' → ' + a['register'] for a in args]
        if 'returnreg' in f:
            hints.append('result → ' + f['returnreg'])
        if 'executor_extras' in f:
            hints.append(f['executor_extras'])
    proposal = []
    for i, arg in enumerate(args):
        t = arg['type']
        label = arg.get('name', str(i)) + ' (' + t + ')'
        hint = inferred[i] if len(inferred) == len(args) else None
        if '<' in arg.get('register', ''):
            proposal.append(arg)
            continue
        if 'aux-bytes' in arg:
            hints.append(f"{label} {arg['aux-bytes']} bytes")
        if 'aux-buffer' in arg:
            hints.append(label + ' buffer [' + ', '.join(arg['aux-buffer']) + ']')
        elif 'aux-sync' in arg or (t in bridge.OBJECT and 'aux' not in f):
            hints.append(label + ' sync ' + arg.get('aux-sync', '?'))
        elif t in bridge.POINTEE or ('*' in t and not t.startswith('const ')):
            policy = arg.get('direction')
            if policy:
                stats['unknown' if not hint else 'match' if hint == policy else 'conflict'] += 1
            hints.append(label + (' ' + policy if policy else '') + ' · LLVM ' + (hint or '?'))
            if hint and not policy and 'aux' not in f:
                arg = dict(arg, direction=hint)
        proposal.append(arg)
    try:
        bridge.adapter(dict(f, args=proposal, aux=f.get('aux', 'direct')))
        action = f.get('aux', 'Review signature')
    except ValueError as error:
        action = str(error)
    return dict(name=f['name'], action=action, hints=hints)


def symbol(f):
    return ('C_' if f['executor'] == 'C_' else '') + f['name']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--database', type=Path, default=Path('build/compile_commands.json'))
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('-j', type=int, default=4)
    opts = parser.parse_args()
    signatures = [(p, f) for p, f in bridge.signatures() if f.get('executor') == 'C_' or '_register' in f]
    names = {symbol(f) for _, f in signatures if any(
        a['type'] in bridge.POINTEE or '*' in a['type'] for a in f.get('args', []))}
    evidence, locations = mine(opts.database, names, opts.j)
    stats = Counter()
    report = {}
    for path, f in signatures:
        entry = describe(f, evidence.get(symbol(f), []), stats)
        entry['file'] = path.name
        entry['abi'] = 'Register' if '_register' in f else 'Pascal'
        entry['source'] = locations.get(symbol(f), '')
        args = ', '.join((a['type'] + ' ' + a.get('name', '')).strip() for a in f.get('args', []))
        entry['prototype'] = f"{f.get('return', 'void')} {f['name']}({args})"
        report[f"{f['trap']:04X}"] = entry
    opts.out.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    print(Counter(e['abi'] for e in report.values()), 'Reviewed pointer arguments', dict(stats))


if __name__ == '__main__':
    main()
