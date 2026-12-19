"""Generate COFF Pascal adapters from Multiversal. Run with --check in tests."""
import argparse
import re
from pathlib import Path

import yaml

CORE = Path(__file__).resolve().parents[2] / 'executor/core'
OUTPUT = CORE / 'aux68k/pascal.inc'

# Custom adapters see guest addresses. Direct calls only get checked copies
# and objects previously registered by the current Machine.
CUSTOM = set('''NewDialog GetDialogItem SetDialogItem DisposeDialog NewControl
SetPort GetPort NewMenu TENew ShowWindow HideWindow FrontWindow
BeginUpdate EndUpdate UpdateDialog WaitNextEvent IsDialogEvent DialogSelect GetMenuBar SetMenuBar DrawMenuBar GetKeys
FindWindow FindDialogItem HiliteControl TESetText TETextBox NewRgn DisposeRgn DrawText'''.split())
DIRECT = set('''SetControlReference GetControlReference SetControlValue
GetControlValue GetControlMinimum GetControlMaximum SetControlMinimum SetControlMaximum
HideControl ShowControl GetControlTitle SetControlTitle GetControlVariant
TEAutoView TESetSelect TEIdle TEActivate TEDeactivate TEUpdate
InsertMenuItem SetMenuItemText GetMenuItemText GetItemMark SetItemMark SetItemStyle
DisableItem EnableItem CountMItems PtInRect InvalRect GetMouse SystemTask SysBeep
GlobalToLocal LocalToGlobal GetPenState SetPenState PenPat PenSize FrameRect FrameRoundRect EraseRect
GetClip SetClip ClipRect MoveTo LineTo TextFace PenNormal PenMode PaintRect TEKey TEDelete'''.split())

# Byte arguments occupy the high byte of a word. Pointer width never
# depends on the build host. Unknown types require an explicit decision.
WIDTH = {'Boolean': 1, 'INTEGER': 2, 'CharParameter': 2, 'LONGINT': 4, 'Point': 4}
OBJECT = {'MenuHandle': 'menus', 'ControlHandle': 'controls', 'TEHandle': 'texts', 'RgnHandle': 'regions'}
COPY = {'ConstStringPtr': 'Str255', 'const Rect*': 'Rect', 'Point': 'GUEST<Point>', 'const Pattern*': 'Pattern'}
OUT = {'PenState*': 'PenState', 'Point*': 'GUEST<Point>', 'INTEGER*': 'GUEST<INTEGER>', 'StringPtr': 'Str255'}
ADDRESS = set(OBJECT) | set(COPY) | set(OUT) | {
    'Handle', 'DialogPtr', 'WindowPtr', 'void*', 'Rect*', 'Handle*', 'GrafPtr', 'GrafPtr*',
    'WindowPtr*', 'Ptr', 'EventRecord*', 'uint8_t*', 'DialogPtr*', 'RgnHandle'}


def width(t):
    if t in WIDTH:
        return WIDTH[t]
    if t in ADDRESS:
        return 4
    raise ValueError(f'unknown layout {t}')


def adapter(fun):
    name, op = fun['name'], fun['trap']
    args = fun.get('args', [])
    if (fun.get('returnreg') or fun.get('executor_extras') or any('register' in a for a in args)
            or fun.get('callconv', 'Pascal').lower() != 'pascal' or fun.get('executor') != 'C_'):
        raise ValueError(f'expected a direct Pascal trap for {name}')
    types = [a['type'] for a in args]
    ret = fun.get('return')
    result = width(ret) if ret else 0
    pop = sum(max(2, width(t)) for t in types)
    lines = [f'case 0x{op:04x}: // {name}', '{', f'    if (!m.valid(usp, {pop + (max(2, result) if ret else 0)})) return false;']
    offset = pop
    params, checks, post = [], [], []
    for i, t in enumerate(types):
        w = width(t)
        offset -= max(w, 2)
        expr = f'm.mem.read{8*w}(usp + {offset})'
        if t in ('INTEGER', 'CharParameter', 'LONGINT'):
            expr = f'int{8*w}_t({expr})'
        var = f'a{i}'
        if name in {'LocalToGlobal', 'GlobalToLocal', 'SetPenState', 'ClipRect'}:
            local = 'Rect' if t == 'Rect*' else OUT[t]
            lines.append(f'    {local} {var}{{}};')
            lines.append(f'    auto addr{i} = {expr};')
            checks.append(f'!read(addr{i}, {var})')
            params.append('&' + var)
            if name in ('GlobalToLocal', 'LocalToGlobal'):
                post.append(f'write(addr{i}, {var});')
        elif name in CUSTOM or (t in WIDTH and t != 'Point'):
            if name in ('DisableItem', 'EnableItem') and i == 1:
                checks.append(f'{expr} < 0 || {expr} > 31')
            params.append(expr)
        elif t in OBJECT:
            lines.append(f'    auto {var} = lookup({OBJECT[t]}, {expr});')
            checks.append('!' + var)
            params.append(var)
            if name == 'GetClip':
                post.append(f'if (!syncRegion({expr}, {var})) return false;')
            if name in ('TEKey', 'TEDelete'):
                post.append(f'if (!syncText({expr}, {var})) return false;')
            elif t == 'TEHandle':
                post.append(f'write(m.handles.at({expr}) + offsetof(TERec, selStart), &(*{var})->selStart, 6);')
            if t == 'ControlHandle' and not name.startswith('Get'):
                post.append(f'syncControl(m.mem.read32(usp + {offset}), {var});')
        elif t in COPY:
            lines.append(f'    {COPY[t]} {var}{{}};')
            checks.append(f'!read({("usp + " + str(offset)) if t == "Point" else expr}, {var})')
            params.append(('&' if t in ('const Rect*', 'const Pattern*') else '') + var)
        elif t in OUT:
            lines.extend([f'    {OUT[t]} {var}{{}};', f'    auto out{i} = {expr};'])
            checks.append(f'!m.valid(out{i}, sizeof {var})')
            params.append(('' if t == 'StringPtr' else '&') + var)
            post.append(f'write(out{i}, {var});')
        else:
            raise ValueError(f'{name} needs a policy for {t}')
    if checks:
        lines.append('    if (' + ' || '.join(checks) + ') return false;')
    if name in CUSTOM:
        if ret:
            lines.append('    uint32_t result = 0;')
            params.append('result')
        sep = ',\n            ' if len(params) > 4 else ', '
        lines.append(f'    if (!do{name}({sep.join(params)})) return false;')
    else:
        if ret and ret not in WIDTH:
            raise ValueError(f'{name} needs result mapping')
        lines.append('    ' + ('auto result = ' if ret else '') + f'C_{name}({", ".join(params)});')
    lines.extend('    ' + s for s in post)
    if name in ('WaitNextEvent', 'DialogSelect'):
        lines.append('    if (retry) return true;')
    if ret:
        lines.append(f'    m.mem.write{result*8}(usp + {pop}, result);')
    lines += [f'    return finish({pop});', '}']
    return '\n'.join(lines)


def generate():
    found = {}
    headers = CORE / 'romlib/generated/api'
    for stem in ('DialogMgr', 'ControlMgr', 'MenuMgr', 'QuickDraw', 'TextEdit', 'WindowMgr', 'ToolboxEvent', 'DeskMgr', 'OSUtil'):
        api = (headers / (stem + '.h')).read_text()
        for entry in yaml.safe_load((CORE / 'multiversal/defs' / (stem + '.yaml')).read_text()):
            f = entry.get('function', {})
            name = f.get('name')
            if name not in CUSTOM | DIRECT or entry.get('api') == 'carbon':
                continue
            if name in found or not re.search(rf'PASCAL_TRAP(?:_UNEXPORTED)?\({name}, 0x{f["trap"]:04X}\)', api):
                raise ValueError(f'check Multiversal registration for {name}')
            found[name] = adapter(f)
    missing = (CUSTOM | DIRECT) - found.keys()
    if missing:
        raise ValueError(missing)
    return '// Generated by tools/aux311/bridge.py from Multiversal.\n' + '\n'.join(sorted(found.values())) + '\n'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    content = generate()
    if parser.parse_args().check:
        if OUTPUT.read_text() != content:
            raise SystemExit('Regenerate with python3 tools/aux311/bridge.py')
    else:
        OUTPUT.write_text(content)
