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
    yield from trace_calls(text)


def trace_calls(text, outer_only=False):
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
        if outer_only:
            continue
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


# Identified by the local CommandShell COFF symbols at each trap stub.
CTB = {
    '0401': 'InitCTBUtilities', '0501': 'InitCRM', '0301': 'InitTM',
    '030B': 'TMMenu', '031F': 'TMGetProcID', '0302': 'TMNew', '0303': 'TMDispose', '031C': 'TMSetConfig',
    '0314': 'TMValidate', '031B': 'TMGetConfig', '032B': 'TMGetTermEnvirons',
    '030E': 'TMResize', '030A': 'TMStream', '0304': 'TMKey',
    '0305': 'TMUpdate', '0307': 'TMActivate', '0313': 'TMIdle',
}


def shell_startup(text, pairs, rows, probe=None):
    """Keep the Q800 startup sample separate from the successful cmdo runs."""
    calls = list(trace_calls(text, outer_only=True))
    if not re.search(r'^CommandShell URP=[0-9a-f]+$', text, re.M) or ('A08B', '1002825a') not in calls:
        raise ValueError('expected CommandShell startup through InitCTBUtilities')
    selectors = [x.upper() for x in re.findall(r'^  CTB block=([0-9a-f]{4})', text, re.M)]
    if len(selectors) != sum(code == 'A08B' for code, _ in calls):
        raise ValueError('missing CommandShell selector data')
    by_code = {r['code']: r for r in rows}
    for i, (code, pc) in enumerate(calls, 1):
        if code not in by_code:
            raise ValueError(f'CommandShell startup call {code} is absent from the inventory')
        r = by_code[code]
        r.setdefault('startupFirst', i)
        r.setdefault('startupPC', pc)
        r['startupHits'] = r.get('startupHits', 0) + 1
    returned = {f'{int(v):04X}' for _, qt in pairs
                for v in re.findall(r'^  bridge a08b (\d+) returned$', qt, re.M)}
    tested = set()
    if probe is not None:
        if ('[Executor] fatal:' in probe or 'illegal instruction' in probe
                or not re.search(r'request aux-poll: \{"status":0,', probe)
                or '"COFF terminal","Ready"' not in probe):
            raise ValueError('expected a successful synthetic terminal probe with both lines drawn')
        tested = {f'{int(v):04X}' for v in re.findall(r'^  bridge a08b (\d+) returned$', probe, re.M)}
        if '030A' not in tested:
            raise ValueError('terminal probe needs TMStream trace evidence')
    return [dict(code=k, name=CTB.get(k, 'Unknown'), hits=selectors.count(k),
                 returned=k in returned, tested=k in tested)
            for k in dict.fromkeys(selectors)]


# Names written into the public report must come from this allowlist.
IMAGES = {p: p.rsplit('/', 1)[1] for p in (
    '/bin/sh', '/bin/ls', '/bin/grep', '/bin/cat', '/bin/kill', '/bin/cc', '/lib/cpp',
    '/lib/ccom', '/lib/optim', '/bin/as', '/bin/ld', '/bin/make', '/usr/bin/vi',
)}


def replay(text, programs=None):
    if not re.search(r'bridge [a-f0-9]{4} \d+ (returned|stopped)', text):
        raise ValueError('need a desktop_hybrid.sh replay with bridge tracing')
    if 'illegal instruction' in text or '[Executor] fatal:' in text:
        raise ValueError('refusing a failed Finder run')
    # Request log messages are asynchronous. Split at the initial libc entry instead.
    # The Qt key replay runs CommandShell first so cmdo can finish
    # asynchronously. Older logs began with cmdo.
    first = re.search(r'^  path /mac/bin/%(cmdo|CommandShell)$', text, re.M)
    job = int(bool(first and first[1] == 'CommandShell'))
    # The legacy cmdo/CommandShell columns follow PID 1 through exec.
    # Count each program separately as well, including the shell's child.
    # Only recognize the executable paths in these measured replays.
    images = {}
    fork_image = None
    def observe(pid, code):
        image = images.get(pid)
        if programs is not None and image:
            counts = programs.setdefault(code, {})
            counts[image] = counts.get(image, 0) + 1

    lines = text.splitlines()
    # Older replays have no explicit fork/exec records. Retain their
    # single-child convention only for those logs.
    explicit = bool(re.search(r'^\d+ (?:forked|exec) ', text, re.M))
    for i, line in enumerate(lines):
        if fork := re.fullmatch(r'(\d+) forked (\d+)', line):
            images[fork[2]] = images.get(fork[1])
            continue
        if launch := re.fullmatch(r'(\d+) exec (.*)', line):
            images[launch[1]] = IMAGES.get(launch[2])
            continue
        call = re.match(r'(\d+) ([0-9a-f]+) trap(?:0|15) #(\d+) \w+ (\w+)', line)
        if call:
            pid, pc, n, arg = call.groups()
            if pid == '1' and pc == '47f066e4' and n == '127':
                job += 1
                images = {'1': 'cmdo' if job % 2 else 'CommandShell'}
                fork_image = None
            # Each reference job forks a single child. Its setup code
            # still belongs to the parent's image until the child execs.
            if not explicit and pid == '1' and n == '2':
                fork_image = images.get(pid)
            if pid == '2' and pid not in images and fork_image:
                images[pid] = fork_image
            code = syscall_key(int(n), int(arg, 16))
            observe(pid, code)
            if pid == '1':
                yield code, job, False
            if not explicit and n == '59':
                target = re.fullmatch(r'  path /bin/(sh|ls|grep)', lines[i+1] if i+1 < len(lines) else '')
                images[pid] = target[1] if target else None
            continue
        aline = re.match(r'  bridge (\w+) (\d+) (\w+)', line)
        if aline:
            op, selector, outcome = aline.groups()
            if op != 'afff':  # private callback return
                code = key(op.upper(), int(selector))
                observe('1', code)
                yield code, job, outcome == 'stopped'


def routes():
    """Only recognized cases. Do not infer coverage from constants in guest data."""
    root = CORE / 'aux68k'
    result = {}
    for file in ('pascal.inc', 'machine.cpp', 'register.inc', 'guest_register.inc', 'graphics.cpp', 'bridge.cpp', 'resources.cpp', 'runtime.cpp'):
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
                for request in re.findall(r'case 0x([0-9a-f]{8}):', line):
                    result[syscall_key(54, int(request, 16))] = loc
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
    if "b'ls >/h4ot 2>/h4err'" in trace:
        return 'ls with redirection'
    if "b'grep et /tmp/lines'" in trace:
        return 'grep et /tmp/lines'
    if "b'grep et'" in trace:
        return 'grep et'
    return 'ls -a' if "b'ls -a'" in trace else 'ls'


def inventory(files, system, pairs, exports, sessions=()):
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

    programs = {}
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
        for code, job, stop in replay(native, programs):
            r = ensure(code, 'Qt ' + (label if job % 2 else 'CommandShell'))
            r['cmdo' if job % 2 else 'shell'] += 1
            r['stop'] |= stop
            if code == 'UI/0':
                starts[job % 2] += 1
        if starts != [1, 1]:
            raise ValueError('expected one cmdo and one CommandShell run in each Qt replay')
    # Additional Qt sessions contribute program hits only. Preserve the
    # paired Q800 corpus and its PID 1 columns for direct comparison.
    for log in sessions:
        if '  path /mac/bin/%CommandShell' not in log or '1 forked ' not in log:
            raise ValueError('expected a traced CommandShell session with fork records')
        for code, job, stop in replay(log, programs):
            if stop:
                raise ValueError('incomplete CommandShell session at ' + code)
    for code in links:
        ensure(code, 'Bridge')
    for code in programs:
        if code not in rows:
            ensure(code, 'Qt child')
    for request, name in {
        '40125401': 'TCGETA', '80125402': 'TCSETA', '80125403': 'TCSETAW',
        '80125404': 'TCSETAF', '40067474': 'TIOCGLTC', '80067475': 'TIOCSLTC',
        '40087468': 'TIOCGWINSZ', '80087467': 'TIOCSWINSZ', '80047469': 'TIOCSETCONS',
        '2000746A': 'TIOCSETRDSIG'
    }.items():
        if 'IO/' + request in rows:
            add('IO/' + request, name, 'A/UX tty headers')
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
        r['programs'] = programs.get(code, {})
        names = r['names'].copy() if root not in ('SYS', 'UI', 'IO') else []
        if code in declarations:
            alias, header = declarations[code]
            r['definition'] = f'{header} · {alias}'
            names.append(alias)
        r['classic'] = sorted({hit for n in names for hit in classic.get(n.casefold(), [])})
        r['routed'] = bool(r['source']) and not r['stop']
        r['name'] = next(iter(r['names']), code)
        if code == 'A9BF':
            r['name'] = 'GetMenu'
        if code == 'A08B':
            r['name'] = 'CommToolboxDispatch'
        r['note'] = NOTES.get(code, r.get('note', ''))
        r['status'] = ('Blocked' if r['stop'] else
                       'Reached' if r['source'] and (r['cmdo'] or r['shell'] or r['programs']) else
                       'Source only' if r['source'] else 'Missing')
    return list(rows.values()), wrappers_seen


NOTES = {
    'A039': 'Reads the Mac clock into a checked four-byte guest destination.',
    'A03A': 'ROMlib returns clkWrErr. The call never changes the host clock.',
    'A03B': 'Delay yields to the scheduler and updates D0 on completion.',
    'A9C7': 'Checks the input month before looking up the month table.',
    'A9E4': 'Supports self-append. Resizing pinned handles is refused.',
    'A88C': 'Measures a checked Pascal string of up to 255 bytes with the guest font and size.',
    'A886': 'Copies a checked text slice and passes offset zero to ROMlib.',
    'A887': 'Changes the private guest port. Measuring text uses a temporary Mac port.',
    'A88A': 'Changes the private guest port. Measuring text uses a temporary Mac port.',
    'A850': 'Resets the private cursor. Finder owns the displayed cursor.',
    'A851': 'Copies the cursor to guest low memory. Finder owns the displayed cursor.',
    'A9B9': 'Copies the cursor resource into a guest handle.',
    'A8FE': 'Requires private InitGraf state and the COFF manager initialization path.',
    'A912': 'Creates a private Window Manager port and enables Toolbox dispatch.',
    'A930': 'Verifies the menu list initialized by InitWindows.',
    'A9CC': 'Runs during startup and checks that TextEdit allocated its scrap handle.',
    'A994': 'Reads the guest resource file reference from private low memory.',
    'A998': 'Selects a file from the guest resource map.',
    'A99A': 'Closes a resource file in the guest map.',
    'A8F8': 'ScalePt divides by source width and height. Check zero extents before enabling the adapter.',
    'ADEA': 'Pack3 auto-pop, selector 4. Commando DITL 4000 (multi-file) and 4003 (single file).',
    'A9EA': 'SFPPutFile selector 3, Commando DITL 4006 only.',
    'A80B': 'One flat popup. Menu selection resumes across host turns.',
    'ABF9/25': 'Private root volume reference.',
    'ABF9/28': 'A directory ID in the session tree and a C leaf name.',
    'A915': 'The first dialog comes forward and draws. Return executes ls.',
    'A860': 'Activation, update, keyboard and mouse events. No mouse region yet.',
    'A978': 'Live port visibility region, guest frame definitions and user-item callbacks.',
    'A980': 'Standard button, checkbox and radio tracking. CDEF 257 handles its own hit test and tracking.',
    'A954': 'ROMlib creates standard controls including $0010 scrollbars. Guest CDEF 258 draws frames including $1021. Guest CDEF 257 handles popup tracking.',
    'A9A0': 'Named and numbered lookups share a live guest handle for each resource map entry.',
    'A9E1': 'Copies empty handles as well as populated ones. Commando copies text when opening subdialogs.',
    'A97D': 'See executor/core/aux68k/bridge.cpp, openDialog. The bridge checks DITL item types, guest allocations and the live dialog count.',
    'A98E': 'Controls and guest user-item procedures. Only the UNIX CPU runs callbacks.',
    'A873': 'Dialog ports, the Window Manager and the private OpenPort screen port.',
    'A931': 'Live private ROMlib menus. The guest sees a header snapshot.',
    'A024': 'Resize by copying. No compaction or lock state yet.',
    'A08B': 'TMKey runs the guest send callback. TMStream supports the cursor and erase sequences seen editing a short file with vi, without general VT102 emulation.',
    'A988': 'CommandShell ALRT 130 with the original keyboard filter. General alerts are unverified.',
    'ABF9/6': 'Checks for live children of the requested UNIX process in this session.',
    'SYS/37': 'Session-local PID and process group probes, HUP, INT, KILL and TERM. No broadcast or permission model.',
    'A98B': 'ParamText copies up to four Pascal strings for the close confirmation.',
    'A992': 'Detach preserves the guest master and its contents. A subsequent lookup loads fresh resource bytes.',
    'A913': 'Hidden proc 8 windows, with caller storage or a private guest allocation. ROMlib owns a separate window record.',
    'A015': 'Only the already open private root working directory with no name.',
    'A021': 'Sizes for guest pointers in the private application allocation map.',
    'A9BF': 'Standard MENU resources only. The private fork supplies the title, flags and items. ROMlib supplies the text menu definition.',
    'A94D': 'AppendResMenu for DRVR only. Apple menu items come from the active Mac system.',
    'A951': 'InsertResMenu for FONT at the start of the menu. Available fonts depend on the active Mac system.',
    'A935': 'Private menu bar insertion and one hierarchical popup. CommandShell installs MENU 128 through 134 in order.',
    'A9BA': 'STR 1003 supplies the Pascal tool name CommandShell VT102. DetachResource follows.',
    'A937': 'Draws the active Mac bar in the foreground only.',
    'A93C': 'Restores only the unmodified empty bar saved at startup.',
    'A9F4': 'ExitToShell enters the measured non-returning guest SIGTERM handler.',
    'AA08': 'Only private NewPixPat allocations.',
    'A93E': 'CommandShell uses ROMlib for Command-N and Command-W. Chaining a guest patch remains unverified.',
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
    'SYS/146': 'Starts a new process group for the first PTY slave open. No general session management.',
    'SYS/150': 'Ordinary signal stack with integer context. No alternate stack or FP state restoration.',
    'SYS/88': 'CommandShell reaches this unsupported call.',
    'SYS/100': 'Domain from mounted /etc/HOSTNAME, otherwise none.',
    'SYS/136': 'One required timeval, with microsecond resolution. No timezone output.',
    'SYS/52': 'Only the tLOW shared-memory startup sequence.',
    'SYS/82': 'Up to 32 read descriptors. Supports polling and indefinite waits, without a finite nonzero timeout.',
    'UI/40': 'UI_SELECT lets a ready descriptor wake WaitNextEvent.',
    'IO/2000746A': 'Accepts console registration only. Readiness is polled, without asynchronous signals.',
    'IO/80047469': 'Routes guest console output within this session only.',
    'IO/40067474': 'Reads the local special characters from guest terminal state.',
    'IO/40125401': 'Reads guest console, PTY and packaged Terminal settings. Files, pipes and automation streams return ENOTTY.',
}


def generate(args):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--raw', type=Path, required=True)
    p.add_argument('--system71', type=Path, required=True, help='directory with Aux.h, Data.c, Files.h, Traps.h')
    p.add_argument('--qemu', type=Path, action='append', required=True)
    p.add_argument('--terminal-probe', type=Path, help='optional synthetic terminal guest log, separate from application coverage')
    p.add_argument('--commandshell', type=Path, help='optional separate Q800 CommandShell startup trace')
    p.add_argument('--qt-session', type=Path, action='append', default=[],
                   help='additional mounted CommandShell trace for per-program counts')
    p.add_argument('--qt', type=Path, action='append', required=True)
    p.add_argument('--metadata', type=Path, help='optional bridge signature review from tools/aux311/mine.py')
    p.add_argument('--catalogue', type=Path, help='optional Qt startup results from tools/aux311/sweep.py')
    p.add_argument('--exports', type=Path, default=L.EXPORTS)
    p.add_argument('--out', type=Path, default=DEFAULT)
    a = p.parse_args(args)
    with a.raw.open('rb') as f:
        files = dict(read_files(f, INPUTS))
    if len(a.qemu) != len(a.qt):
        p.error('pair each --qemu trace with one --qt replay in the same order')
    pairs = [(q.read_text(errors='replace'), t.read_text(errors='replace')) for q, t in zip(a.qemu, a.qt)]
    sessions = [path.read_text(errors='replace') for path in a.qt_session]
    rows, wrappers_seen = inventory(files, a.system71, pairs, json.loads(a.exports.read_text()), sessions)
    if a.terminal_probe and not a.commandshell:
        p.error('--terminal-probe requires --commandshell')
    probe = a.terminal_probe.read_text(errors='replace') if a.terminal_probe else None
    ctb = shell_startup(a.commandshell.read_text(errors='replace'), pairs, rows, probe) if a.commandshell else []
    if a.metadata:
        metadata = json.loads(a.metadata.read_text())
        for row in rows:
            entry = metadata.get(row['code'])
            if entry and row['family'] == 'Toolbox':
                row['abi'] = entry.get('abi', 'Pascal')
                row['signature'] = f"{entry['file']} · {entry['prototype']}"
                row['romlib'] = entry['source']
                row['policy'] = entry['action']
                if row['routed'] and '.inc:' not in row['source']:
                    row['policy'] = 'Handwritten'
                row['hints'] = entry['hints']
    ref = [r for r in rows if r['ref']]
    for label, items in [('Q800 cmdo', ref), ('Inventory', rows)]:
        n = sum(r['routed'] for r in items)
        seen = sum(r['routed'] and r['cmdo'] > 0 for r in items)
        print(f'{label}: {n}/{len(items)} routed ({100*n/len(items):.1f}%), {seen} reached by cmdo in Qt')
    template = Path(__file__).with_name('aux_coverage.html').read_text()
    command = ' + '.join(workload(trace) for trace, _ in pairs)
    catalogue = json.loads(a.catalogue.read_text()) if a.catalogue else {}
    if not isinstance(catalogue, dict) or any(not re.fullmatch(r'[A-Za-z0-9_.+-]+', name) or
            not isinstance(status, str) or not re.fullmatch(r'drawn|unconfirmed|A[0-9A-F]{3}|A954/[0-9A-F]{4}', status)
            for name, status in catalogue.items()):
        p.error('expected only Commando command names and startup outcomes')
    prompt = any('"# echo pty","pty","# "' in qt for _, qt in pairs)
    payload = json.dumps(dict(prompt=prompt, rows=rows, ctb=ctb, wrappers=wrappers_seen, command=command, catalogue=catalogue), separators=(',', ':')).replace('<', r'\u003c')
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(template.replace('/*REPORT*/', payload))
    print(a.out)
