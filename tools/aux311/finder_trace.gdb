# Q800 128 MiB, private 3.1.1 fixture only. Attach before Finder starts.
# Observe Finder's version helper return and the three stack results
# immediately after Finder pops each into D0. Never step on the traps.
set pagination off
set confirm off
thbreak *0xf950b4
thbreak *0xf950c8
thbreak *0xf950e4
thbreak *0xf95102
continue
if $pc != 0xf950b4 || $d0 != 0x311
  python raise gdb.GdbError("Unexpected Finder version call")
end
set $finder = $a5
printf "Finder a/ux = 0x%x (A5 0x%x)\n", $d0, $a5
continue
if $pc != 0xf950c8 || $a5 != $finder
  python raise gdb.GdbError("Unexpected Finder selector 39 return")
end
printf "AUXDispatch 39 = %d\n", $d0
continue
if $pc != 0xf950e4 || $a5 != $finder
  python raise gdb.GdbError("Unexpected Finder selector 25 return")
end
printf "AUXDispatch 25 = %d\n", $d0
continue
if $pc != 0xf95102 || $a5 != $finder
  python raise gdb.GdbError("Unexpected Finder selector 38 return")
end
printf "AUXDispatch 38 = %d\n", $d0

# Follow Finder itself through the first disk space display. Read the
# handler from the guest Toolbox table, since the address varies at boot.
set $dispatch = *(unsigned int *)(0xe00 + (0xabf9 & 0x3ff) * 4)
hbreak *$dispatch
condition $bpnum $a5 == $finder
python
def number(address, size=4):
    return int.from_bytes(gdb.selected_inferior().read_memory(address, size), 'big')

def stack():
    return int(gdb.parse_and_eval('$sp'))

seen = set()
for _ in range(32):
    gdb.execute('continue')
    entry = stack()
    ret, param, selector = number(entry), number(entry + 4), number(entry + 8, 2)
    if selector not in (41, 45, 29, 31):
        raise gdb.GdbError('Unexpected Finder selector %d' % selector)
    directory = number(param + 2 if selector == 45 else param)
    gdb.execute('thbreak *%#x' % ret)
    gdb.execute('continue')
    if stack() != entry + 10 or int(gdb.parse_and_eval('$pc')) != ret:
        raise gdb.GdbError('Unexpected AUXDispatch return')
    result = number(stack())
    print('Finder selector %d dir %d at %#x returned %#x' % (selector, directory, ret, result))
    seen.add(selector)
    if selector == 31:
        break
if seen != {41, 45, 29, 31}:
    raise gdb.GdbError('Incomplete Finder startup trace')
end
detach
