"""GDB Python, QEMU q800 only. See docs/cpu/AUX311.md for the exact /unix."""
from collections import Counter

import gdb

# Virtual addresses from this kernel's COFF symbols, plus the instruction
# after scsireq calls the controller. All breakpoints are observational.
points = {
    "c94_init": 0x100514DE, "c94_initchip": 0x100516D0,
    "c94_char0": 0x10050A0C, "c94_cancel0": 0x10050B50,
    "c94_watchdog": 0x100518A4, "ss_scan": 0x10008144,
    "hdstrategy": 0x10005F1A, "gdstrategy": 0x10003FE4,
    "gdcalcblock": 0x10004766, "sdread": 0x1000B054,
    "sdwrite": 0x1000BC7C, "sdcmd": 0x1000A6D0,
    "scsireq": 0x1000A1FC, "c94_req0": 0x100506BC,
    "returned": 0x1000A2AA, "ss_ret": 0x100083BE,
    "sdret": 0x1000B0F6, "gdrw_ret": 0x1000381C, "biodone": 0x10034B24,
}
counts = Counter()
pending = {}
disk = open("run.raw", "rb", buffering=0)


def read(addr, size):
    return bytes(gdb.selected_inferior().read_memory(addr, size))


def number(buf, offset, size=4):
    return int.from_bytes(buf[offset:offset + size], "big")


def vectors(ptr, req):
    # sys/vio.h: 8-byte header followed by 10-byte m68k iov records.
    if not ptr:
        return [(number(req, 4), number(req, 8))]
    count = number(read(ptr, 2), 0, 2)
    if count > 34:
        raise ValueError("unexpected vio count")
    data = read(ptr + 8, 10 * count)
    return [(number(data, i), number(data, i + 4)) for i in range(0, len(data), 10)]


def event(name):
    counts[name] += 1
    if name == "returned":
        return "d0=%x" % int(gdb.parse_and_eval("$d0"))
    stack = read(int(gdb.parse_and_eval("$sp")) & 0xffffffff, 16)
    a, b, c = (number(stack, i) for i in (4, 8, 12))
    if name == "c94_initchip":
        return "scsitab[1]=" + read(0x1200F2CC, 12).hex()
    if name in ("hdstrategy", "biodone"):
        buf = read(a, 40)
        return "buf=%x dev=%x rel=%d bytes=%d" % (
            a, number(buf, 30, 2), number(buf, 36), number(buf, 20))
    if name in ("sdread", "sdwrite", "gdrw_ret"):
        task = read(a, 520)
        return "task=%x cb=%x count=%d done=%d lba=%d" % (
            a, number(task, 0), number(task, 500), number(task, 504), number(task, 512))
    if name in ("scsireq", "c94_req0"):
        req = read(b, 40)
        cmd = read(number(req, 0), req[34])
        if name == "c94_req0":
            pending[b] = cmd, vectors(c, req)
        return "id=%x req=%x vio=%x cb=%x cmd=%s" % (a, b, c, number(req, 20), cmd.hex())
    if name in ("ss_ret", "sdret"):
        req = read(a, 536)
        cmd, spans = pending.pop(a)
        msg = "req=%x sent=%d niov=%d stat=%d ret=%d" % (
            a, number(req, 12), number(req, 532), req[38], req[39])
        if cmd[0] in (8, 10, 0x28, 0x2a) and not req[39]:
            lba = number(cmd, 1, 3) & 0x1fffff if len(cmd) == 6 else number(cmd, 2)
            payload = b"".join(read(addr, size) for addr, size in spans)
            disk.seek(lba * 512)
            if len(payload) != number(req, 12) or disk.read(len(payload)) != payload:
                raise ValueError("transfer mismatch at LBA %d" % lba)
            counts["writes" if cmd[0] in (10, 0x2a) else "reads"] += 1
            counts["bytes"] += len(payload)
            msg += " lba=%d match" % lba
        return msg
    return "args=%x,%x,%x" % (a, b, c)


class Trace(gdb.Breakpoint):
    def __init__(self, name, addr):
        super().__init__("*0x%x" % addr, type=gdb.BP_HARDWARE_BREAKPOINT, internal=True)
        self.name = name

    def stop(self):
        try:
            print(self.name, event(self.name))
        except Exception as exc:
            print("TRACE ERROR", self.name, exc)
            counts["errors"] += 1
            return True
        return self.name == "biodone" and counts["writes"] >= 3


hooks = [Trace(name, addr) for name, addr in points.items()]
try:
    gdb.execute("continue")
    print(dict(counts))
    if (counts["errors"] or counts["writes"] < 3 or not counts["reads"]
            or counts["scsireq"] != counts["c94_req0"] or pending):
        raise gdb.GdbError("Incomplete disk trace")
finally:
    for hook in hooks:
        hook.delete()
    disk.close()
