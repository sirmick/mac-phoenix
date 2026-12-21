"""GDB observer for /mac/bin/cmdo ls on the A/UX 3.1.1 Q800 snapshot.

Source after attaching with gdb-multiarch. See docs/executor/AUX-Hybrid.md.
Keep the trace private. Observe the first few A-lines and selected syscalls.
AUX_NESTED=1 also records nested calls under UpdateDialog, DialogSelect and TrackControl.
AUX_COMMANDSHELL=1 observes a fresh CommandShell launch for 620 outer
A-lines, including the Communications Toolbox selector pointed to by A0.
Tracing the live event loop slows the UI down.
"""

import os
import re

import gdb


def run(command):
    return gdb.execute(command, to_string=True)


def reg(name):
    return int(gdb.parse_and_eval('$' + name)) & 0xffffffff


def watch(address):
    point = gdb.Breakpoint('*0x%x' % address, type=gdb.BP_HARDWARE_BREAKPOINT,
                          internal=True)
    point.silent = True
    return point


def physical(address, size):
    dump = run('monitor xp /%dbx 0x%x' % (size, address))
    data = bytes.fromhex(''.join(re.findall(r'0x([0-9a-f]{2})\b', dump)))
    if len(data) != size:
        raise ValueError('short QEMU physical read')
    return data


def word(address):
    return int.from_bytes(physical(address, 4), 'big')


def user(address, size):
    # The stub reads supervisor space. Walk the 68040 URP for resident
    # 4K direct pages only. Don't fault absent pages into the guest.
    data = b''
    while size and address < 2**32:
        r = word(root + 4 * (address >> 25))
        if not r & 2:
            break
        p = word((r & ~511) + 4 * ((address >> 18) & 127))
        if not p & 2:
            break
        d = word((p & ~255) + 4 * ((address >> 12) & 63))
        if not d & 1:
            break
        count = min(size, 4096 - (address & 4095))
        data += physical((d & ~4095) + (address & 4095), count)
        address += count
        size -= count
    return data


def saved_pc():
    frame = gdb.selected_inferior().read_memory(reg('sp') + 2, 4)
    return int.from_bytes(frame, 'big')


def report(message):
    print(message, flush=True)


def quickdraw(stage, a5, slot):
    # Commando supplies a different offset from the outer COFF caller.
    data = user(slot - 202, 206) if slot >= 202 else b''
    report(f'  InitGraf {stage} a5={a5:08x} slot={slot:08x} link={user(a5, 4).hex()} qd={data.hex()}')
    if stage == 'after' and len(data) == 206:
        port = int.from_bytes(data[202:206], 'big')
        if port:
            report(f'  port={port:08x} bytes={user(port, 108).hex()}')


def observe():
    # Break at kernel entry. Stepping over a TRAP #15 in user code
    # under QEMU/GDB can skip the call entirely.
    aline = 0x10012456
    sites = {0x54a26: 0, 0x549ca: 15}
    lines = watch(aline)
    # For the API census follow all outer calls until exit. Include
    # syscalls from the COFF program and its libraries after UI startup.
    census = bool(os.environ.get('AUX_CENSUS'))
    nested = bool(os.environ.get('AUX_NESTED'))
    remaining = 620 if command_shell else 500
    for site in sites:
        watch(site)
    pending = {}
    returns = {}
    after_line = False
    resume = None
    popup = None
    while True:
        run('continue')
        pc = reg('pc')
        registers = run('monitor info registers')
        if int(registers.split('URP ')[1][:8], 16) != root:
            continue
        usp = int(registers.split('A7(USP) = ')[1][:8], 16) if pc in sites or pc == aline else reg("sp")
        if popup and pc == popup[0]:
            report(f'  PopUpMenuSelect result={user(usp, 4).hex()}')
            popup[1].delete()
            popup = None
            lines.enabled = True
            continue
        if pc == aline:
            addr = saved_pc()
            if resume is not None:
                inner = user(addr, 2).hex()
                report(f'  nested {addr:08x} {inner} stack={user(usp, 12).hex()}')
                if inner == 'a80b':
                    # Let the ROM track the mouse at normal speed. Resume
                    # at the CDEF to observe DeleteMenu and the item marks.
                    lines.enabled = False
                    popup = (addr + 2, watch(addr + 2))
                continue
            op = user(addr, 2)
            report(f'aline {addr:08x} {op.hex()} D0={reg("d0"):08x} A5={reg("a5"):08x} USP={usp:08x}')
            if op.hex() == 'a954':
                frame = user(usp, 26)
                if len(frame) == 26:
                    bounds = int.from_bytes(frame[18:22], 'big')
                    report(f'  NewControl proc={frame[4:6].hex()} frame={frame.hex()} bounds={user(bounds, 8).hex()}')
            arg0 = reg('a0')
            if op.hex() == 'a08b':
                report(f'  CTB block={user(arg0, 2).hex()}')
            if op in (b'\xa2\x14', b'\xa2\x07'):
                report(f'  volume before={user(arg0, 122).hex()}')
            if op == b'\xa9\xd2':
                view = int.from_bytes(user(usp, 4), 'big')
                dest = int.from_bytes(user(usp + 4, 4), 'big')
                report(f'  TENew dest={user(dest, 8).hex()} view={user(view, 8).hex()}')
            if op == b'\xa9\x7d':
                args = user(usp, 34)
                h = int.from_bytes(args[:4], 'big')
                items = int.from_bytes(user(h, 4), 'big')
                report(f'  NewDialog args={args.hex()} items={user(items, 32).hex()}')
            if op == b'\xa0\x2e':
                report(f'  BlockMove A1={reg("a1"):08x} count={reg("d0")}')
            if op == b'\xa8\x6e':
                slot = int.from_bytes(user(usp, 4), 'big')
                quickdraw('before', reg('a5'), slot)
            if op == b'\xa8\x6f':
                port = int.from_bytes(user(usp, 4), 'big')
                report(f'  OpenPort before={user(port, 108).hex()}')
            if op in (b'\xa9\x97', b'\xa9\xa1'):
                filename = int.from_bytes(user(usp, 4), 'big')
                size = int.from_bytes(user(filename, 1), 'big')
                report(f'  resource name={user(filename + 1, size)!r}')
            if op == b'\xa0\x19':
                report(f'  InitZone args={user(reg("a0"), 14).hex()}')
            event = int.from_bytes(user(usp, 4), 'big') if op == b'\xa9\x71' else 0
            if op.hex() == 'a860':
                event = int.from_bytes(user(usp + 8, 4), 'big')
            if op == b'\xab\xf9':
                report(f'  before ticks={user(0x16a, 4).hex()} app={user(0x910, 16).hex()}')
            pb = reg("a0") if op == b'\xa2\x60' and reg("d0") in (1, 7) else 0
            report(f'  flags={user(0xb22, 2).hex()} CurApRefNum={user(0x900, 2).hex()} A0={reg("a0"):08x} stack={user(usp, 12).hex()}')
            if pb:
                data = user(pb, 52)
                name = int.from_bytes(data[18:22], "big")
                report(f'  PB {pb:08x} in={data.hex()}')
                if name:
                    length = int.from_bytes(user(name, 1), "big")
                    report(f'  name={user(name + 1, length)!r}')
            if command_shell or not census:
                remaining -= 1
            lines.enabled = nested and op.hex() in ('a978', 'a968', 'a980')
            after_line = True
            # LoadSeg retries the jump-table entry after patching it.
            resume = addr - 4 if op == b'\xa9\xf0' else addr + 2
            if op.hex() == 'a9ea':
                pack_frame = user(usp, 28)
                reply = int.from_bytes(pack_frame[8:12], 'big')
                report(f'  Pack3 frame={pack_frame.hex()}')
            if op.hex() == 'adea':  # Pack3 auto-pops the glue's return address
                pack_frame = user(usp, 38)
                resume = int.from_bytes(pack_frame[:4], 'big')
                reply = int.from_bytes(pack_frame[12:16], 'big')
                report(f'  Pack3 frame={pack_frame.hex()}')
            line_return = watch(resume)
            continue
        elif pc == resume:
            if op.hex() == 'a954':
                h = int.from_bytes(user(usp, 4), 'big')
                ctrl = int.from_bytes(user(h, 4), 'big') if h else 0
                if ctrl >= 12:
                    report(f'  NewControl result={h:08x} header={user(ctrl - 12, 12).hex()} record={user(ctrl, 41).hex()}')
            if op.hex() == 'a9ea' and pack_frame[:2].hex() == '0003':
                report(f'  SFReply={user(reply, 74).hex()}')
            if op.hex() == 'adea' and pack_frame[4:6] == bytes.fromhex('0004'):
                report(f'  SFReply={user(reply, 74).hex()}')
                if pack_frame[10:12] == bytes.fromhex('0fa0'):
                    head = int.from_bytes(user(reply - 240, 4), 'big')
                    if head:
                        report(f'  first FileRec={user(head, 22).hex()}')
            report(f'aline return {pc:08x} D0={reg("d0"):08x} A0={reg("a0"):08x} USP={usp:08x}')
            report(f'  SR={reg("ps"):04x} stack={user(usp, 12).hex()}')
            if op == b'\xab\xf9':
                report(f'  after ticks={user(0x16a, 4).hex()} app={user(0x910, 16).hex()}')
            if op == b'\xa8\x6e':
                quickdraw('after', reg('a5'), slot)
            if op == b'\xa8\x6f':
                record = user(port, 108)
                report(f'  OpenPort after={record.hex()} thePort={user(slot, 4).hex()}')
                for offset, label in [(24, 'visRgn'), (28, 'clipRgn')]:
                    h = int.from_bytes(record[offset:offset+4], 'big')
                    ptr = int.from_bytes(user(h, 4), 'big')
                    report(f'  {label} handle={h:08x} ptr={ptr:08x} region={user(ptr, 10).hex()}')
            if op == b'\xa9\xd2':
                h = int.from_bytes(user(usp, 4), 'big')
                te = int.from_bytes(user(h, 4), 'big')
                report(f'  TENew handle={h:08x} record={user(te, 104).hex()}')
            if op == b'\xa0\x90':
                report(f'  SysEnvirons={user(arg0, 16).hex()}')
            if op in (b'\xa2\x14', b'\xa2\x07'):
                report(f'  volume after={user(arg0, 122).hex()}')
            if op in (b'\xa9\xa0', b'\xa9\xfd'):
                report(f'  result={user(usp, 4).hex()} ResErr={user(0xa60, 2).hex()}')
            if op in (b'\xa8\xfe', b'\xa9\x12', b'\xa9\x30', b'\xa9\xcc', b'\xa9\x7b', b'\xa8\x50'):
                report(f'  post {op.hex()} thePort={user(reg("a5")-4, 4).hex()} windows={user(0x9d6, 4).hex()} menus={user(0xa1c, 4).hex()} wm={user(0x9de, 4).hex()} cwm={user(0xd2c, 4).hex()}')
            if op == b'\xa9\x3b':
                menu = int.from_bytes(user(usp, 4), 'big')
                ptr = int.from_bytes(user(menu, 4), 'big')
                report(f'  MenuBar handle={menu:08x} ptr={ptr:08x} data={user(ptr, 20).hex()}')
            if op == b'\xa9\x97':
                report(f'  OpenResFile result={user(usp, 2).hex()} ResErr={user(0xa60, 2).hex()} CurMap={user(0xa5a, 2).hex()}')
            if op in (b'\xa0\x19', b'\xa0\x1b'):
                zone = int.from_bytes(user(0x118, 4), 'big')
                report(f'  TheZone={zone:08x} header={user(zone, 56).hex()}')
            if event:
                report(f'  EventRecord={user(event, 16).hex()} ticks={user(0x16a, 4).hex()}')
            if pb:
                report(f'  PB out={user(pb, 52).hex()}')
                if name:
                    length = int.from_bytes(user(name, 1), 'big')
                    report(f'  outName={user(name + 1, length)!r}')
            if command_shell and not remaining:
                return
            if census or remaining:
                lines.enabled = True
            line_return.delete()
            resume = None
            continue
        elif pc in sites:
            nr = reg('d0')
            if after_line and nr not in (1, 5, 59, 136) and not (census and saved_pc() >= 0x10000000):
                continue
            target = saved_pc()
            if sites[pc]:
                args = [reg(r) for r in ('a0', 'd1', 'a1')]
            else:
                count = 16 if nr == 52 else 12
                buf = user(usp + 4, count)
                if len(buf) != count:
                    report(f'unreadable args at {usp:08x} #{nr}')
                    continue
                args = [int.from_bytes(buf[i:i+4], 'big') for i in range(0, count, 4)]
            a, b, c = args[:3]
            detail = ' '.join(f'{v:08x}' for v in args)
            out, length = 0, 0
            if nr in (5, 33, 59, 125):
                detail += ' ' + repr(user(a, 128).split(b'\0')[0])
            if nr == 59 and census:
                for index in range(4):
                    ptr = int.from_bytes(user(b + index * 4, 4), 'big')
                    if not ptr:
                        break
                    detail += ' ' + repr(user(ptr, 128).split(b'\0')[0])
            if nr == 54:
                size = min(64, (b >> 16) & 127)
                if b & 0x80000000:
                    detail += ' in=' + user(c, size).hex()
                if b & 0x40000000:
                    out, length = c, size
            report(f'{target:08x} trap{sites[pc]} #{nr} {detail}')
            if nr == 1:
                return
        elif (pc, usp) in pending:
            nr, out, length = pending.pop((pc, usp))
            if not any(addr == pc for addr, sp in pending):
                returns.pop(pc).delete()
            detail = f'out={user(out, length).hex()}' if length else ''
            if nr == 52 or (nr == 54 and not after_line):
                detail += ' CurApRefNum=' + user(0x900, 2).hex() + ' CurrentA5=' + user(0x904, 4).hex()
            report(f' -> D0={reg("d0"):08x} D1={reg("d1"):08x} C={reg("ps") & 1} A0={reg("a0"):08x} {detail}')
            continue
        else:
            continue
        pending[target, usp] = nr, out, length
        if target not in returns:
            returns[target] = watch(target)


command_shell = bool(os.environ.get('AUX_COMMANDSHELL'))
entry = watch(0x100001ee)
run('continue')
entry.delete()
root = int(run('monitor info registers').split('URP ')[1][:8], 16)
report(('CommandShell' if command_shell else 'cmdo') + f' URP={root:08x}')
observe()
