# Guest read times on mounted ext2

Following [explicit file times](AUX-Ext2-Times.md), the same byte read
left atime at 111 in Executor and advanced it on A/UX.

## Q800 measurement

In CommandShell on an isolated QEMU Q800 snapshot of A/UX 3.1.1,
I compiled a C probe as root. Each case called utimes on a two-byte
file with seconds 111 and 222, recorded ctime with fstat, slept two
seconds, cleared errno, called read and checked fstat again. The gap
makes a ctime change visible even at whole-second resolution.

| Request | Result | Atime |
| --- | --- | --- |
| Zero bytes | 0 | 111 |
| One byte into 0x30000000 | -1, EFAULT (14) | Current second |
| One byte into a valid buffer | 1 | Current second |
| Seek to end, request one byte | 0 | Current second |
| One byte on a write-only descriptor | -1, EBADF (9) | 111 |

All five left mtime at 222 and ctime at its pre-read value. Networking
was off and the VM was stopped with the snapshot discarded.

## Executor

Guest read updates the mounted regular file by inode after the descriptor
and zero-count checks, before EOF and buffer validation. A failure to
acquire or release the inode returns EIO before copying data. Internal
loader and Toolbox reads, directories, temporary files and UFS stay on
their existing paths.

After initial mount sync, a single changed atime through the ordinary
dirty path appended 8,228 bytes to the native XOVL overlay. Atime alone
cannot change free counts, so its sync skips the superblock write. The
measured increment fell to 4,120 bytes (one 4 KiB inode-table block and
24 bytes of record headers). A second access with the same second after
sync added zero bytes. The comparison uses the inode itself, so an
intervening utimes takes effect immediately. Each qualifying syscall
still costs an inode lookup. No additional disk state or sync points.

## Regression

Run executor_aux_tests with the [private ext2 image](AUX311.md#private-ext2-developer-image)
in EXECUTOR_AUX_EXT2_IMAGE. Aux68k.Ext2DeveloperImage measures the
isolated sync using fixed seconds, then checks the shell executable's
atime across launches. The guest libc probe checks the table, live
fstat, hard and symbolic links, the offset on EFAULT, metadata and
content across remounts. Before wiring in read, it failed at the live
read and remount checks. Native Release passed all 37 tests including
the five scheduler cases. Browser saves were not measured here.

The next comparison is directory reads. The guest also calls
getdirentries, which shares part of the read handler. Its timestamp
behaviour has not been measured.

## Independent verification on a0de99bc6

All 92 Aux68k tests passed across Linux and the two WASM builds.
All four browser configurations retained the explicit times before cat,
advanced only atime on the read and preserved the resulting timestamps
after remount. One threaded local attempt timed out waiting for the
CommandShell prompt after the timestamp checks. The unchanged retry
passed. The same intermittent timeout appeared during metadata QA.

In the native probe, allocation and deletion each worked before and
after an access in the same save interval. The free counts fell by one
block and one inode and returned to their original values on deletion.
All seven merged snapshots passed e2fsck. The access-only increment
was 4,120 bytes and a repeat in the same second added zero.

## Write failure reproduced before the [checkpoint fix](AUX-Ext2-Write-Status.md)

In a disposable native probe, an injected device write error on block 11
made ext4_block_flush_buf return EIO. The immediate write-through path in
lwext4 b2d8fe0 ext4_bcache_free ignored that result. Both accessed and
sync reported success. A snapshot taken at sync before unmount still
had atime 0 instead of 333. This test demonstrates a false success on
a device error. The mixed-write tests above exercised successful I/O.

## Threaded local prompt timeout

A separate replay on a0de99bc6 reproduced the timeout in one of four
concurrent profiles. Finder was foreground but its first window list
was empty. The test skipped dismissal. The first prompt poll saw only
System 7's improper-shutdown alert. Both workers still answered queries.
After the original 20-second deadline, pressing Return brought up the
CommandShell prompt within half a second without relaunching the app.
The timestamp assertions had already passed.

The corrected local reload check on 3dbbb91f5 waits for a visible
Desktop with no visible dialog. It sends Return once only for the sole
visible dialog titled "Please Don't Get this Often". Independent QA
passed 17 scripted cases including an initially empty window list.
In the live threaded Chromium replay the alert was already present
at the first sample. One Return revealed Desktop. The check took
588 ms and the prompt appeared 166 ms after launch. The replay
completed through remount and rebuild with the original 20-second
prompt timeout. No product behavior changed.
