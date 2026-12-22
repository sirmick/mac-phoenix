# Attach at the idle desktop before a seed folder drag. See AUX-Finder-Drag.md.
# Absolute addresses for the 128 MiB A/UX 3.1.1 Q800 fixture only.
set pagination off
set confirm off
thbreak *0x304bf2 if $a5 == 0xfa3464 && *(unsigned short*)($sp+4) == 4
continue
set $entry = $sp
set $caller = *(unsigned int*)$sp
set $finder = $a5
set $pm = *(unsigned int*)0xb7c
set $process = *(unsigned int*)($pm-828)
set $layer = *(unsigned int*)($process+112)
printf "OSDispatch 4 return PC=%x SP=%x process=%x layer=%x\n", $caller, $entry, $process, $layer
if *(unsigned short*)($caller-2) != 0xa88f || !$layer
  python raise gdb.GdbError("Unexpected Finder call or process layer")
end
thbreak *$caller
continue
if $a5 != $finder || $sp != $entry+6 || *(unsigned int*)$sp != $layer || *(unsigned int*)($process+112) != $layer
  python raise gdb.GdbError("Unexpected GetLayer cleanup or result")
end
printf "GetLayer returned %x at SP=%x\n", *(unsigned int*)$sp, $sp
# HFSDispatch PB CatMove. Check the Pascal name before reporting the move.
thbreak *0x30501a if $a5 == $finder && ($d0 & 65535) == 5
continue
set $name = *(unsigned int*)($a0+18)
if !$name || *(unsigned char*)$name != 4 || *(unsigned int*)($name+1) != 0x73656564
  python raise gdb.GdbError("Expected CatMove of seed")
end
printf "CatMove seed vRefNum=%d ioDirID=%d ioNewDirID=%d\n", *(short*)($a0+22), *(int*)($a0+48), *(int*)($a0+36)
detach
