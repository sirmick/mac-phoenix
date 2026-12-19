"""Build the A/UX view of the Libraries report. Only aggregate metadata leaves the machine."""
import argparse
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

import libraries as L

CORE = L.REPO / 'executor/core'
sys.path.insert(0, str(L.REPO / 'tools/aux311'))
from extract import read_files

INPUTS = ['unix', 'usr/include/syscall.h', 'usr/include/sys/uinter.h',
          'usr/include/mac/aux.h', 'usr/include/mac/traps.h', 'usr/lib/libmac.a']
DISPATCH = {'ABF9': 'AUXDispatch', 'A88F': 'OSDispatch', 'A260': 'HFSDispatch', 'A660': 'HFS async'}
DEFAULT = L.STORAGE / 'macdecode/aux-coverage.html'


def symbols(data):
    """COFF externals, skipping auxiliary symbol records and resolving long names."""
    pos, count = struct.unpack_from('>II', data, 8)
    i = 0
    while i < count:
        name, value, section, _, storage, extra = struct.unpack_from('>8sIhHBB', data, pos + 18*i)
        i += extra + 1
        if storage != 2 or section <= 0:
            continue
        if not any(name[:4]):
            start = pos + 18*count + int.from_bytes(name[4:], 'big')
            name = data[start:data.index(b'\0', start)]
        yield name.rstrip(b'\0').decode('latin1'), value, section


def syscalls(kernel, header):
    syms = list(symbols(kernel))
    addresses = {name: value for name, value, _ in syms}
    functions = {value: name for name, value, section in syms if section == 2}
    va, size, offset = struct.unpack_from('>III', kernel, 48 + 2*40 + 12)
    table = addresses['sysent'] - va
    count = struct.unpack_from('>I', kernel, offset + addresses['nsysent'] - va)[0]
    if not (count == 256 and 0 <= table <= size - 8*count):
        raise ValueError('expected A/UX 3.1.1 sysent')
    names = {int(n): k for k, n in re.findall(r'^#define\s+SYS_(\w+)\s+(\d+)', header, re.M)}
    for i in range(count):
        nargs, _, ptr = struct.unpack_from('>HHI', kernel, offset + table + 8*i)
        handler = functions.get(ptr)
        if handler not in (None, 'nosys', 'errsys'):
            yield i, names.get(i, handler) if handler == 'netdown' else handler, handler, nargs


def wrappers(lib):
    """Disassemble each member's .text, keeping wrapper names only as search hints."""
    if not lib.startswith(b'!<arch>\n'):
        raise ValueError('expected libmac.a')
    pos = 8
    with tempfile.TemporaryDirectory() as work:
        obj = Path(work) / 'text'
        while pos < len(lib):
            member = lib[pos:pos+16].decode().strip().rstrip('/')
            size = int(lib[pos+48:pos+58])
            data = lib[pos+60:pos+60+size]
            pos += 60 + size + size % 2
            if data[:2] != b'\x01P' or data[20:25] != b'.text':
                continue
            length, offset = struct.unpack_from('>II', data, 36)
            if not length:
                continue
            obj.write_bytes(data[offset:offset+length])
            dis = subprocess.check_output(['m68k-linux-gnu-objdump', '-D', '-b', 'binary',
                                           '-m', 'm68k:68040', obj], text=True)
            ops = [(int(at, 16), op.upper()) for at, op in
                   re.findall(r'^\s*([0-9a-f]+):\s+(a[0-9a-f]{3})\s', dis, re.M)]
            functions = sorted((value, name) for name, value, section in symbols(data) if section == 1)
            for idx, (start, name) in enumerate(functions):
                end = functions[idx+1][0] if idx+1 < len(functions) else length
                yield member, name, sorted({op for pc, op in ops if start <= pc < end})


def key(op, selector=0):
    return f'{op}/{selector}' if op in DISPATCH else op


def syscall_key(n, arg):
    if n == 54:  # replace ioctl gateway by its device requests
        return f'UI/{arg & 255}' if (arg >> 8) & 255 == 81 else f'IO/{arg:08X}'
    return f'SYS/{n}'


def reference(text):
    """Outer A-lines, selected guest callbacks, COFF and library syscalls and final shell exit."""
    if not re.search(r"aline [0-9a-f]+ a9f4 .*?trap0 #59 .*?b'/bin/sh'.*?trap0 #1 00000000 ", text, re.S):
        raise ValueError('need the complete Q800 run through /bin/sh and exit 0')
    lines = text.splitlines()
    for i, line in enumerate(lines):
        a = re.match(r'aline ([0-9a-f]+) ([0-9a-f]{4}) D0=([0-9a-f]+)', line)
        if a:
            pc, op, d0 = a.groups()
            op = op.upper()
            selector = int(d0, 16)
            if op in ('ABF9', 'A88F'):
                stack = re.search(r' stack=([0-9a-f]+)', '\n'.join(lines[i+1:i+4]))[1]
                selector = int(stack[8:12] if op == 'ABF9' else stack[:4], 16)
            yield key(op, selector), pc
        # The pinned Q800 places Commando CODE and CDEF in the application
        # heap. Exclude the ROM and system heap's own nested Toolbox calls.
        nested = re.match(r'  nested (00e[123][0-9a-f]{4}) (a[0-9a-f]{3}) ', line)
        if nested:
            yield nested[2].upper(), nested[1]
        call = re.match(r'([0-9a-f]+) trap(?:15|0) #(\d+) \w+ (\w+)', line)
        if call:
            pc, n, arg = call.groups()
            if int(pc, 16) >= 0x10000000 or n == '1':
                yield syscall_key(int(n), int(arg, 16)), pc


def replay(text):
    if not re.search(r'bridge [a-f0-9]{4} \d+ (returned|stopped)', text):
        raise ValueError('need a desktop_hybrid.sh replay with bridge tracing')
    if 'illegal instruction' in text or '[Executor] fatal:' in text:
        raise ValueError('refusing a failed Finder run')
    # Request log messages are asynchronous. Split at the initial libc entry instead.
    # The Qt key replay runs CommandShell first so cmdo can finish
    # asynchronously. Older logs began with cmdo.
    first = re.search(r'^  path /mac/bin/%(cmdo|CommandShell)$', text, re.M)
    job = int(bool(first and first[1] == 'CommandShell'))
    for line in text.splitlines():
        call = re.match(r'1 ([0-9a-f]+) trap(?:0|15) #(\d+) \w+ (\w+)', line)
        if call:
            pc, n, arg = call.groups()
            if pc == '47f066e4' and n == '127':
                job += 1
            yield syscall_key(int(n), int(arg, 16)), job, False
        aline = re.match(r'  bridge (\w+) (\d+) (\w+)', line)
        if aline:
            op, selector, outcome = aline.groups()
            if op != 'afff':  # private callback return
                yield key(op.upper(), int(selector)), job, outcome == 'stopped'


def routes():
    """Only recognized cases. Do not infer coverage from constants in guest data."""
    root = CORE / 'aux68k'
    result = {}
    for file in ('machine.cpp', 'pascal.inc', 'graphics.cpp', 'bridge.cpp', 'resources.cpp', 'runtime.cpp'):
        dispatcher = None
        for num, line in enumerate((root / file).read_text().splitlines(), 1):
            line = line.partition('//')[0]
            loc = f'{file}:{num}'
            for op in re.findall(r'(?:case |op == )0x(a[0-9a-f]{3})\b', line):
                if op.upper() not in DISPATCH:
                    result.setdefault(op.upper(), loc)
            if file == 'runtime.cpp':
                if m := re.match(r'\s*case (\d+):', line):
                    if m[1] != '54':
                        result['SYS/' + m[1]] = loc
                if m := re.match(r'\s*case 0x\w{4}51(\w\w):', line):
                    result['UI/' + str(int(m[1], 16))] = loc
            if file == 'machine.cpp':
                if m := re.search(r'op == 0x(abf9|a88f|a971)\b', line):
                    dispatcher = m[1].upper() if m[1] != 'a971' else None
                if dispatcher:
                    for sel in re.findall(r'selector == (0x\w+|\d+)', line):
                        result[key(dispatcher, int(sel, 0))] = loc
                if 'op == 0xa260' in line:
                    for sel in re.findall(r'd0 == (\d+)', line):
                        result[key('A260', int(sel))] = loc
    return result


def workload(trace):
    # Only expose the pinned test labels, never arbitrary guest arguments.
    if "b'grep et /tmp/lines'" in trace:
        return 'grep et /tmp/lines'
    if "b'grep et'" in trace:
        return 'grep et'
    return 'ls -a' if "b'ls -a'" in trace else 'ls'


def inventory(files, system, pairs, exports):
    rows = {}
    links = routes()
    def add(code, name, origin):
        if code in DISPATCH or code in ('A89F', 'SYS/54'):
            return
        r = rows.setdefault(code, dict(code=code, names=[], sources=[], wrappers=[], ref=0,
                                       cmdo=0, shell=0, stop=False, first=0, pc=''))
        for field, value in (('names', name), ('sources', origin)):
            if value and value not in r[field]:
                r[field].append(value)
        return r

    def read(name):
        return files[name].decode('latin1')
    def src(name):
        return (system / name).read_text(encoding='macroman')
    for origin, data in [('A/UX traps.h', read('usr/include/mac/traps.h')), ('7.1 Traps.h', src('Traps.h'))]:
        for name, op in re.findall(r'^#define\s+_(\w+)\s+0x([aA][0-9A-Fa-f]{3})\b', data, re.M):
            add(op.upper(), name, origin)
    for origin, data in [('A/UX aux.h', read('usr/include/mac/aux.h')), ('7.1 Aux.h', src('Aux.h'))]:
        for name, n in re.findall(r'^#define\s+(AUX_\w+)\s+(\d+)\b', data, re.M):
            add(key('ABF9', int(n)), name, origin)
    table = src('Data.c').split('OSDispatchEntry OSDispatchTable[] = {')[1].split('#ifdef MODSQUAD')[0]
    for i, name in enumerate(re.findall(r'^\s*([A-Z_0-9]+),', table, re.M)):
        add(key('A88F', i), name.removeprefix('C_'), '7.1 OSDispatchTable')
    for name, selector, op in re.findall(r'(\w+)\([^;{}]*?\)\s*=\s*\{0x70(\w\w),0x(A[26]60)\}', src('Files.h')):
        add(key(op, int(selector, 16)), name, '7.1 Files.h')
    for name, n in re.findall(r"^#define\s+(UI_\w+)\s+_IO\w*\('Q',\s*(\d+)", read('usr/include/sys/uinter.h'), re.M):
        add('UI/' + n, name, 'A/UX uinter.h')
    for n, name, handler, nargs in syscalls(files['unix'], read('usr/include/syscall.h')):
        r = add(f'SYS/{n}', name, 'A/UX sysent')
        if r:
            r['note'] = f'{handler} · {nargs} arguments'
    names = dict((op, name) for name, op in re.findall(r'"([^"]+)", /\* 0x(A\w{3}) \*/',
                                                       (CORE / 'romlib/base/trapname.cpp').read_text()))
    def ensure(code, origin):
        return add(code, names.get(code) if code not in rows else None, origin)

    ordinal = 0
    for trace, native in pairs:
        label = workload(trace)
        for code, pc in reference(trace):
            ordinal += 1
            r = ensure(code, 'Q800 ' + label)
            r['ref'] += 1
            if not r['first']:
                r['first'], r['pc'] = ordinal, pc
        starts = [0, 0]
        for code, job, stop in replay(native):
            r = ensure(code, 'Qt ' + (label if job % 2 else 'CommandShell'))
            r['cmdo' if job % 2 else 'shell'] += 1
            r['stop'] |= stop
            if code == 'UI/0':
                starts[job % 2] += 1
        if starts != [1, 1]:
            raise ValueError('expected one cmdo and one CommandShell run in each Qt replay')
    if 'IO/40125401' in rows:
        add('IO/40125401', 'TCGETA', 'Q800')
    for code in links:
        ensure(code, 'Bridge')
    wrappers_seen = 0
    for member, name, ops in wrappers(files['usr/lib/libmac.a']):
        wrappers_seen += 1
        for op in ops:
            if op in DISPATCH or op == 'A89F':
                continue
            if op not in rows and op not in names:
                continue
            r = ensure(op, 'libmac.a')
            r['wrappers'].append(f'{name} ({member})')
    # The public headers use older names such as UpdtDialog. Resolve
    # aliases by trap word before comparing to the actual CFM-68K exports.
    declarations = {}
    for header in sorted((CORE / 'romlib/generated/api').glob('*.h')):
        for name, op in re.findall(r'(?:PASCAL_TRAP|REGISTER_TRAP2?)\((\w+), 0x(A[0-9A-F]{3})\b',
                                   header.read_text()):
            if op in rows:
                declarations[op] = (name, header.name)
    classic = {}
    for lib, symbols in exports['m68k'].items():
        for name in symbols:
            classic.setdefault(name.casefold(), []).append(f'{lib}.{name}')
    for code, r in rows.items():
        root = code.split('/')[0]
        r['family'] = {**DISPATCH, 'UI':'uinter0', 'SYS':'UNIX', 'IO':'Other ioctl'}.get(root, 'Toolbox')
        r['source'] = links.get(code, '')
        names = r['names'].copy() if root not in ('SYS', 'UI', 'IO') else []
        if code in declarations:
            alias, header = declarations[code]
            r['definition'] = f'{header} · {alias}'
            names.append(alias)
        r['classic'] = sorted({hit for n in names for hit in classic.get(n.casefold(), [])})
        r['routed'] = bool(r['source']) and not r['stop']
        r['name'] = next(iter(r['names']), code)
        if code == 'A08B':
            r['name'] = 'CommToolboxDispatch'
        r['note'] = NOTES.get(code, r.get('note', ''))
        r['status'] = ('Blocked' if r['stop'] else
                       'Reached' if r['source'] and (r['cmdo'] or r['shell']) else
                       'Source only' if r['source'] else 'Missing')
    return list(rows.values()), wrappers_seen


NOTES = {
    'ADEA': 'Pack3 auto-pop, selector 4. Only the measured Commando DITL 4000 and guest file list.',
    'A97D': 'Three hidden ROMlib dialogs with 28, 25 and 16 items. Restricted DITL types.',
    'A915': 'The first dialog comes forward and draws. Return executes ls.',
    'A860': 'Activation, update, keyboard and mouse events. No mouse region yet.',
    'A978': 'Live port visibility region, guest frame definitions and user-item callbacks.',
    'A980': 'Standard button, checkbox and radio tracking. Custom control tracking remains open.',
    'A954': 'Guest CDEFs 257 and 258 draw controls. Popup tracking is incomplete.',
    'A98E': 'Controls and guest user-item procedures. Only the UNIX CPU runs callbacks.',
    'A873': 'Dialog and window manager ports only.',
    'A931': 'Live private ROMlib menus. The guest sees a header snapshot.',
    'A024': 'Resize by copying. No compaction or lock state yet.',
    'A08B': 'CommandShell stops here. Selector still to be decoded.',
    'A937': 'Draws the active Mac bar in the foreground only.',
    'A93C': 'Restores only the unmodified empty bar saved at startup.',
    'A9F4': 'Enters a non-returning guest SIGTERM handler. No general signal return.',
    'AA08': 'Only private NewPixPat allocations.',
    'A93E': 'Guest replacement only. Chaining to the original is missing.',
    'A93B': 'Empty startup menu only.',
    'A86F': 'Private port snapshot with two rectangular region handles.',
    'A9D2': 'Live dialog text objects and an initial private port snapshot.',
    'A9DC': 'Single-byte keyboard edits mirror text, length, selection and activation into COFF.',
    'A879': 'Restores a saved ROMlib region. Arbitrary guest region changes are ignored.',
    'A9FD': 'Private empty scrap. Size probe only.',
    'A976': 'Live key map in the foreground only.',
    'A88F/17': 'Checks the task word. ShowWindow requests the actual foreground switch.',
    'A88F/19': 'Returns a private task ID.',
    'ABF9/47': 'Sampled ticks only. No timer interrupt delivery.',
    'ABF9/46': 'Starts the private application and queues one suspend event.',
    'A997': 'Read-only AppleSingle and AppleDouble v1.',
    'A9F0': 'Short, uncompressed CODE jump tables only.',
    'SYS/88': 'CommandShell reaches this unsupported call.',
    'SYS/100': 'Unsupported during startup. The program continues.',
    'SYS/136': 'Unsupported after installing MenuKey. The program continues.',
    'SYS/52': 'Only the tLOW shared-memory startup sequence.',
    'IO/40125401': 'Terminal settings request. Executor returns ENOTTY even for a terminal.',
}


def generate(args):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--raw', type=Path, required=True)
    p.add_argument('--system71', type=Path, required=True, help='directory with Aux.h, Data.c, Files.h, Traps.h')
    p.add_argument('--qemu', type=Path, action='append', required=True)
    p.add_argument('--qt', type=Path, action='append', required=True)
    p.add_argument('--exports', type=Path, default=L.EXPORTS)
    p.add_argument('--out', type=Path, default=DEFAULT)
    a = p.parse_args(args)
    with a.raw.open('rb') as f:
        files = dict(read_files(f, INPUTS))
    if len(a.qemu) != len(a.qt):
        p.error('pair each --qemu trace with one --qt replay in the same order')
    pairs = [(q.read_text(errors='replace'), t.read_text(errors='replace')) for q, t in zip(a.qemu, a.qt)]
    rows, wrappers_seen = inventory(files, a.system71, pairs, json.loads(a.exports.read_text()))
    ref = [r for r in rows if r['ref']]
    for label, items in [('Q800 cmdo', ref), ('Inventory', rows)]:
        n = sum(r['routed'] for r in items)
        seen = sum(r['routed'] and r['cmdo'] > 0 for r in items)
        print(f'{label}: {n}/{len(items)} routed ({100*n/len(items):.1f}%), {seen} reached by cmdo in Qt')
    template = Path(__file__).with_name('aux_coverage.html').read_text()
    command = ' + '.join(workload(trace) for trace, _ in pairs)
    payload = json.dumps(dict(rows=rows, wrappers=wrappers_seen, command=command), separators=(',', ':')).replace('<', r'\u003c')
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(template.replace('/*REPORT*/', payload))
    print(a.out)
