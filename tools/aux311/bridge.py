"""Generate COFF Pascal and register adapters from Multiversal. Run with --check in tests."""
import argparse
import re
from pathlib import Path

import yaml

import registers

CORE = Path(__file__).resolve().parents[2] / 'executor/core'
OUTPUT = CORE / 'aux68k/pascal.inc'

# Custom adapters see guest addresses. Direct calls only get checked copies
# and objects previously registered by the current Machine.
# Byte arguments occupy the high byte of a word. Pointer width never
# depends on the build host. Unknown types require an explicit decision.
WIDTH = {'Boolean': 1, 'INTEGER': 2, 'CharParameter': 2, 'LONGINT': 4, 'Fixed': 4, 'ResType': 4, 'Point': 4}
OBJECT = {'MenuHandle': 'menus', 'ControlHandle': 'controls', 'TEHandle': 'texts', 'RgnHandle': 'regions'}
COPY = {'ConstStringPtr': 'Str255', 'const Rect*': 'Rect', 'Point': 'GUEST<Point>', 'const Pattern*': 'Pattern'}
POINTEE = {'FontInfo*': 'FontInfo', 'Rect*': 'Rect', 'PenState*': 'PenState', 'Point*': 'GUEST<Point>', 'INTEGER*': 'GUEST<INTEGER>', 'StringPtr': 'Str255'}
ADDRESS = set(OBJECT) | set(COPY) | set(POINTEE) | {
    'Handle', 'StringHandle', 'DialogPtr', 'WindowPtr', 'void*', 'Handle*', 'GrafPtr', 'GrafPtr*',
    'Cursor*', 'CursHandle', 'WindowPtr*', 'Ptr', 'EventRecord*', 'uint8_t*', 'DialogPtr*', 'RgnHandle', 'ModalFilterUPP'}


def width(t):
    if t in WIDTH:
        return WIDTH[t]
    if t in ADDRESS:
        return 4
    raise ValueError(f'unknown layout {t}')


def adapter(fun):
    if '_register' in fun:
        return registers.adapter(fun)
    name, op = fun['name'], fun['trap']
    custom = fun.get('aux') == 'custom'
    allowed = {'aux-retry'} if custom else {'aux-port', 'aux-front', 'aux-result'}
    if any(k.startswith('aux-') and k not in allowed for k in fun):
        raise ValueError(f'unknown A/UX policy for {name}')
    if fun.get('aux') not in ('custom', 'direct') or ('aux-retry' in fun and
            (not custom or fun['aux-retry'] is not True)):
        raise ValueError(f'invalid A/UX policy for {name}')
    args = fun.get('args', [])
    if (fun.get('raw') or fun.get('dispatcher') or fun.get('returnreg') or fun.get('executor_extras') or any('register' in a for a in args)
            or fun.get('callconv', 'Pascal').lower() != 'pascal' or fun.get('executor') != 'C_'):
        raise ValueError(f'expected a direct Pascal trap for {name}')
    types = [a['type'] for a in args]
    ret = fun.get('return')
    result = width(ret) if ret else 0
    pop = sum(max(2, width(t)) for t in types)
    lines = [f'case 0x{op:04x}: // {name}', '{', f'    if (!m.valid(usp, {pop + (max(2, result) if ret else 0)})) return false;']
    offset = pop
    buffer = None
    params, checks, post = [], [], []
    for i, t in enumerate(types):
        w = width(t)
        offset -= max(w, 2)
        expr = f'm.mem.read{8*w}(usp + {offset})'
        if t in ('INTEGER', 'CharParameter', 'LONGINT', 'Fixed'):
            expr = f'int{8*w}_t({expr})'
        var = f'a{i}'
        arg = args[i]
        policy = {k for k in arg if k.startswith('aux-') or k == 'direction'}
        if custom or (t in WIDTH and t != 'Point'):
            if not custom and 'aux-range' in arg:
                policy.remove('aux-range')
                lo, hi = arg['aux-range']
                if type(lo) != int or type(hi) != int or lo > hi:
                    raise ValueError(f'invalid range for {name}')
                if lo == hi:
                    checks.append(f'{expr} != {hex(lo)}')
                else:
                    checks.append(f'{expr} < {lo} || {expr} > {hi}')
            params.append(expr)
        elif t in ('DialogPtr', 'WindowPtr'):
            policy.discard('aux-sync')
            sync = arg.get('aux-sync')
            if sync not in ('none', 'window', 'idle-window'):
                raise ValueError(f'{name} needs window sync for {t}')
            lines.append(f'    auto id{i} = {expr};')
            if sync == 'idle-window':
                checks.append('updating')
            if t == 'WindowPtr':
                checks.append(f'!window(id{i})')
                params.append(f'window(id{i})')
            else:
                checks.append(f'!dialogs.count(id{i})')
                params.append(f'dialogs.at(id{i}).ptr')
            if sync != 'none':
                post.append(f'syncWindow(id{i});')
        elif t == 'EventRecord*' and arg.get('direction') == 'in':
            policy.remove('direction')
            lines.append(f'    EventRecord {var}{{}};')
            checks.append(f'!readEvent({expr}, {var})')
            params.append('&' + var)
        elif t == 'uint8_t*' and arg.get('direction') == 'out' and 'aux-bytes' in arg:
            policy -= {'direction', 'aux-bytes'}
            size = arg['aux-bytes']
            if type(size) != int or size != 16:  # KeyMap
                raise ValueError(f'{name} invalid output size')
            lines.extend([f'    uint8_t {var}[{size}]{{}};', f'    auto out{i} = {expr};'])
            checks.append(f'!m.valid(out{i}, sizeof {var})')
            params.append(var)
            post.append(f'write(out{i}, {var});')
        elif t == 'Ptr' and 'aux-buffer' in arg:
            policy.remove('aux-buffer')
            lines.append(f'    std::vector<char> {var};')
            if buffer:
                raise ValueError(f'{name} has multiple text buffers')
            buffer = var, expr, arg['aux-buffer']
            params.append(var + '.data()')
        elif t in OBJECT:
            policy.discard('aux-sync')
            sync = arg.get('aux-sync')
            lines.append(f'    auto {var} = lookup({OBJECT[t]}, {expr});')
            checks.append('!' + var)
            params.append(var)
            if (t, sync) == ('MenuHandle', 'menu'):
                post.append(f'if (!syncMenu({expr}, {var})) return false;')
            elif (t, sync) == ('RgnHandle', 'region'):
                post.append(f'if (!syncRegion({expr}, {var})) return false;')
            elif (t, sync) == ('TEHandle', 'replace-text'):
                if not buffer:
                    raise ValueError(f'{name} needs a preceding text buffer')
                post.append(f'if (!syncText({expr}, {var}, length)) return false;')
            elif (t, sync) == ('TEHandle', 'text'):
                post.append(f'if (!syncText({expr}, {var})) return false;')
            elif (t, sync) == ('TEHandle', 'selection'):
                post.append(f'write(m.handles.at({expr}) + offsetof(TERec, selStart), &(*{var})->selStart, 6);')
            elif (t, sync) == ('ControlHandle', 'control'):
                post.append(f'if (!syncControl({expr}, {var})) return false;')
            elif sync != 'none':
                raise ValueError(f'{name} needs aux-sync for {t}')
        elif t in COPY:
            lines.append(f'    {COPY[t]} {var}{{}};')
            checks.append(f'!read({("usp + " + str(offset)) if t == "Point" else expr}, {var})')
            params.append(('&' if t in ('const Rect*', 'const Pattern*') else '') + var)
        elif t in POINTEE:
            policy.discard('direction')
            direction = arg.get('direction')
            if t == 'StringPtr' and direction != 'out':
                raise ValueError(f'{name} needs a string buffer policy')
            if direction not in ('in', 'out', 'inout'):
                raise ValueError(f'{name} needs direction for {t}')
            addr = ('out' if direction == 'out' else 'addr') + str(i)
            lines.extend([f'    {POINTEE[t]} {var}{{}};', f'    auto {addr} = {expr};'])
            if direction == 'out':
                checks.append(f'!m.valid({addr}, sizeof {var})')
            else:
                checks.append(f'!read({addr}, {var})')
            params.append(('' if t == 'StringPtr' else '&') + var)
            if direction != 'in':
                post.append(f'write({addr}, {var});')
        else:
            raise ValueError(f'{name} needs a policy for {t}')
        if policy:
            raise ValueError(f'{name} unexpected {policy} on {t}')
    # Copy only the referenced slice. ROMlib sees offset zero in that copy.
    if buffer:
        var, src, fields = buffer
        if not isinstance(fields, list) or len(fields) not in (1, 2):
            raise ValueError(f'{name} needs [length] or [offset, length]')
        names = [a.get('name') for a in args]
        if (any(not isinstance(f, str) or names.count(f) != 1 for f in fields)
                or len(set(fields)) != len(fields)):
            raise ValueError(f'{name} invalid buffer fields')
        indices = [names.index(f) for f in fields]
        if any(types[i] not in ('INTEGER', 'LONGINT') for i in indices):
            raise ValueError(f'{name} invalid buffer types')
        lines.append(f'    auto length = {params[indices[-1]]};')
        params[indices[-1]] = 'length'
        start = params[indices[0]] if len(indices) == 2 else '0'
        checks.append(f'!readText({src}, {start}, length, {var})')
        if len(indices) == 2:
            params[indices[0]] = '0'
    if checks:
        lines.append('    if (' + ' || '.join(checks) + ') return false;')
    if custom:
        if ret:
            lines.append('    uint32_t result = 0;')
            params.append('result')
        sep = ',\n            ' if len(params) > 4 else ', '
        lines.append(f'    if (!do{name}({sep.join(params)})) return false;')
    else:
        if 'aux-port' in fun:
            lines.extend(['    auto port = m.currentPort();', '    if (!port) return false;'])
            if fun['aux-port'] == 'metrics':
                lines.extend(['    GrafPort metrics = *LMGetWMgrPort();',
                              '    loadFont(port, &metrics);', '    ThePortGuard guard(&metrics);'])
            elif fun['aux-port'] == 'drawing':
                lines.append('    if (!drawingFont(port)) return false;')
            else:
                raise ValueError(f'{name} invalid port policy')
        call = f'C_{name}({", ".join(params)})'
        if 'aux-front' in fun:
            if fun['aux-front'] is not True or ret:
                raise ValueError(f'{name} invalid foreground policy')
            lines.append(f'    if (ROMlib_process_is_front()) {call};')
        elif 'aux-result' in fun:
            if fun['aux-result'] != 'window' or ret != 'WindowPtr':
                raise ValueError(f'{name} invalid result mapping')
            lines.extend([f'    auto window = {call};', '    auto result = guestWindow(window);',
                          '    if (window && !result) return false;'])
        else:
            if ret and (ret not in WIDTH or ret == 'Point'):
                raise ValueError(f'{name} needs result mapping')
            lines.append('    ' + ('auto result = ' if ret else '') + call + ';')
    lines.extend('    ' + s for s in post)
    if fun.get('aux-retry'):
        lines.append('    if (retry) return true;')
    if ret:
        lines.append(f'    m.mem.write{result*8}(usp + {pop}, result);')
    lines += [f'    return finish({pop});', '}']
    return '\n'.join(lines)


def signatures():
    for path in sorted((CORE / 'multiversal/defs').glob('*.yaml')):
        header = CORE / 'romlib/generated/api' / (path.stem + '.h')
        api = header.read_text() if header.exists() else ''
        loader = getattr(yaml, 'CSafeLoader', yaml.SafeLoader)
        for entry in yaml.load(path.read_text(), Loader=loader) or []:
            f = entry.get('function', {})
            if not f:
                continue
            name, trap = f.get('name'), f.get('trap')
            if (entry.get('api') != 'carbon' and isinstance(trap, int) and
                    re.search(rf'PASCAL_TRAP(?:_UNEXPORTED)?\({name}, 0x{trap:04X}\)', api)):
                yield path, f
            elif (entry.get('api') != 'carbon' and entry.get('not-for') != 'executor'
                  and isinstance(trap, int) and f.get('executor') in (True, 'C_')
                  and (match := re.search(rf'(REGISTER_TRAP2?(?:_UNEXPORTED)?)\({name}, 0x{trap:04X},', api))):
                f = dict(f, _register=match[1])
                if 'aux' in f and registers.registration(f) not in api:
                    raise ValueError(f'check register signature for {name}')
                yield path, f
            elif 'aux' in f:
                raise ValueError(f'check Multiversal registration for {name}')


def outputs():
    groups = {file: [] for file in ('pascal.inc', 'register.inc', 'guest_register.inc')}
    found = set()
    traps = set()
    for path, f in signatures():
        if 'aux' not in f:
            continue
        name = f['name']
        if name in found or f['trap'] in traps:
            raise ValueError(f'duplicate trap for {name} in {path}')
        file = 'pascal.inc'
        if '_register' in f:
            file = 'guest_register.inc' if f['aux'] == 'guest' else 'register.inc'
        groups[file].append(adapter(f))
        found.add(name)
        traps.add(f['trap'])
    header = '// Generated by tools/aux311/bridge.py from Multiversal.\n'
    return {OUTPUT.with_name(file): header + '\n'.join(sorted(cases)) + '\n'
            for file, cases in groups.items()}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    check = parser.parse_args().check
    for path, content in outputs().items():
        if not check:
            path.write_text(content)
        elif not path.exists() or path.read_text() != content:
            raise SystemExit(f'{path.name} is stale. Regenerate with python3 tools/aux311/bridge.py')
