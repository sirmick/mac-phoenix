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
detach
