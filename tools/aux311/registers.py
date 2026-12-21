"""A/UX register calls. The 68040 and ROMlib have separate registers and heaps."""
import re


def registration(f):
    """Cross-check the reviewed register layout against the ROMlib header."""
    args = []
    for a in f.get('args', []):
        reg = a['register']
        if '<' in reg:
            reg = reg.replace('<', '<' + a['type'].removesuffix('*') + ', ')
        args.append(reg)
    extras = ', ' + f['executor_extras'] if f.get('executor_extras') else ''
    return (f"{f['_register']}({f['name']}, 0x{f['trap']:04X}, "
            f"{f.get('returnreg', 'void')}({', '.join(args)}){extras})")


def adapter(f):
    name, mode = f['name'], f['aux']
    guest = mode == 'guest'
    ret, dest = f.get('return'), f.get('returnreg')
    extras = set(f.get('executor_extras', '').split(', ')) - {''}
    if (mode not in ('direct', 'custom', 'guest') or f.get('raw') or f.get('dispatcher')
            or any(k.startswith('aux-') and k != 'aux-retry' for k in f)
            or ('aux-retry' in f and (mode != 'custom' or f['aux-retry'] is not True))):
        raise ValueError(f'{name} invalid register policy')
    if bool(ret) != bool(dest) or (ret and dest != 'D0') or (
            not guest and ret and ret not in ('OSErr', 'uint32_t')):
        raise ValueError(f'{name} needs register result mapping')
    # Untouched guest registers survive the host call automatically.
    allowed = {'SaveA1D1D2'}
    if guest:
        if ret == 'OSErr' and 'CCFromD0' in extras:
            allowed.update(('CCFromD0', 'MoveA1ToA0'))
        elif ret == 'Size' and 'ReturnMemErrConditional<D0>' in extras:
            allowed.add('ReturnMemErrConditional<D0>')
        elif not ret and 'ReturnMemErr<D0>' in extras:
            allowed.add('ReturnMemErr<D0>')
        else:
            raise ValueError(f'{name} needs guest error policy')
    if extras - allowed:
        raise ValueError(f'{name} unsupported effects {sorted(extras - allowed)}')

    core = 'core' if guest else 'm.core'
    args, before, after = [], [], []
    outputs = {dest} if dest else set()
    for i, a in enumerate(f.get('args', [])):
        t, loc = a['type'], a.get('register', '')
        spec = re.fullmatch(r'(?:(Out|InOut)<(A[0-6]|D[0-7])>|(A[0-6]|D[0-7]))', loc)
        if not spec or any(k.startswith('aux-') for k in a):
            raise ValueError(f'{name} unsupported register {loc}')
        effect, reg, plain = spec.groups()
        reg = reg or plain
        source = f'{core}->reg(cpu::m68k::{reg})'
        var = f'arg{i}'
        if effect:
            if (reg in outputs or ('SaveA1D1D2' in extras and reg in ('A1', 'D1', 'D2'))
                    or ('MoveA1ToA0' in extras and reg == 'A0') or 'direction' in a):
                raise ValueError(f'{name} conflicting output {loc}')
            outputs.add(reg)
            layout = {'Handle*': 'uint32_t'} if guest else {
                'ULONGINT*': 'GUEST<ULONGINT>', 'LONGINT*': 'GUEST<LONGINT>', 'Byte*': 'Byte'}
            if t not in layout:
                raise ValueError(f'{name} needs register layout for {t}')
            before.append(f'{layout[t]} {var}{{}};')
            if effect == 'InOut':
                before.append(f'{var} = {source};')
            args.append(var if guest else '&' + var)
            after.append(f'{core}->set_reg(cpu::m68k::{reg}, uint32_t({var}));')
        elif not guest and t in ('DateTimeRec*', 'ULONGINT*'):
            direction = a.get('direction')
            if direction not in ('in', 'out', 'inout'):
                raise ValueError(f'{name} needs direction for {t}')
            layout = 'DateTimeRec' if t == 'DateTimeRec*' else 'GUEST<ULONGINT>'
            before.extend([f'auto addr{i} = {source};', f'{layout} {var}{{}};'])
            if direction == 'out':
                before.append(f'if (!m.valid(addr{i}, sizeof {var})) return false;')
            else:
                before.append(f'if (!read(addr{i}, {var})) return false;')
            if direction != 'in':
                after.append(f'write(addr{i}, {var});')
            args.append('&' + var)
        elif 'direction' not in a and (t in ('LONGINT', 'ULONGINT', 'uint32_t')
                                       or (guest and t in ('const void*', 'Handle', 'Size', 'THz', 'Ptr'))):
            args.append(f'int32_t({source})' if t == 'LONGINT' else source)
        else:
            raise ValueError(f'{name} needs register policy for {t}')

    params = ', '.join(args)
    if guest:
        if ret == 'Size':
            before.append(f'sizeResult(guest{name}({params}));')
        else:
            before.extend([f'auto err = guest{name}({params});',
                           'if (!err) return false;', 'result(*err);'])
        if 'MoveA1ToA0' in extras:
            after.append('core->set_reg(A0, core->reg(A1));')
        after.append('break;')
    else:
        if mode == 'custom':
            if ret:
                raise ValueError(f'{name} needs custom result policy')
            before.append(f'if (!do{name}({params})) return false;')
            if f.get('aux-retry'):
                before.append('if (retry) return true;')
        else:
            prefix = 'C_' if f['executor'] == 'C_' else ''
            before.append(('auto result = ' if ret else '') + f'{prefix}{name}({params});')
            if ret:
                after.append('m.core->set_reg(cpu::m68k::D0, result);')
                if ret == 'OSErr':
                    after.append('setErrorFlags(result);')
        after.append('return finish(0);')
    return '\n'.join([f"case 0x{f['trap']:04x}: // {name}", '{',
                      *('    ' + line for line in before + after), '}'])
