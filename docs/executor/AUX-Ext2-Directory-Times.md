# Directory access times on mounted ext2

Following [regular file reads](AUX-Ext2-Atime.md), I compiled a libc
probe in CommandShell as root on A/UX 3.1.1. QEMU 10.0.13 ran a Q800
with 128 MiB, networking off and disposable snapshots for disk and PRAM.
The VM has been stopped.

For each case the probe set an empty directory's atime and mtime to
111 and 222 with utimes, recorded ctime with stat, slept two seconds,
opened the directory read-only and checked fstat after the call.
Nonzero requests used 4096 bytes unless specified. EOF used a seek to
4096. Bad pointers were 0x30000000. All cases preserved mtime and ctime.

| Call | Result | Atime |
| --- | --- | --- |
| Open alone | Success | 111 |
| read, zero bytes | 0 | 111 |
| getdirentries, zero bytes | EINVAL (22) | 111 |
| Either call, valid buffer | 512 | Current second |
| Either call, EOF | 0 | Current second |
| Either call, bad data buffer | EFAULT (14) | Current second |
| getdirentries, bad base pointer | EFAULT (14) | Current second |

A second pass checked offsets with lseek. Bad data left the offset
at zero. A bad base pointer consumed 512 bytes. A one-byte read returned
one byte and advanced atime. getdirentries rejected 1 and 511 bytes
with EINVAL and unchanged atime, and returned 512 for 512 and 513.

## Executor

The ext2 guest read path now uses the existing inode atime update for
live directory descriptors. Short getdirentries requests fail before
access. The base offset is copied out after consuming entries.
Opening a directory builds a listing without an atime write. Internal
enumeration and regular file reads retain their existing behaviour.
After rmdir, [detached metadata](AUX-Ext2-Removed-Directory.md) isolates
open descriptors from a replacement.

Run Aux68k.Ext2DeveloperImage with the [private developer image](AUX311.md#private-ext2-developer-image).
Before the change the new guest probe failed at the short request and
after remount. It now checks both calls, the two fault paths, persistence
and immediate reuse of the same inode. Native Release passed all 37
executor_aux_tests including the five scheduler tests.

Single-thread Release WASM passed tab_aux_ufs.mjs in Chromium with
server and OPFS storage. A separate server replay extended the guest
stamp probe in scratch to check that open preserved 111, getdirentries
advanced it and reload retained the change. The private harness used
assigned loopback ports. Threaded WASM was not run.

## Original removed-directory gap

After open, rmdir and mkdir of the same name, Q800 fstat on the old
descriptor succeeded with zero links and a 512-byte read returned EOF.
A temporary Executor probe got EIO (5) from fstat and read 512 bytes
from the cached listing. This affects programs holding a directory open
across removal. The regression only requires that a stale read leave the
replacement's atime alone. The [follow-up](AUX-Ext2-Removed-Directory.md) resolved this mismatch.

## Independent checks on 8a61908f7

Native and both Chromium builds with server and local storage preserved
the directory timestamps across remount. After forced inode reuse,
access via the old descriptor left the replacement's timestamps alone.
The native merged image passed e2fsck.

On Executor a 513-byte request on an empty directory returned 512.
With 80 entries in a 2048-byte listing, it returned 513 and split the
20-byte entry at offset 512. A 512-byte follow-up started at 513 and
finished at 1025. Concatenating the results through EOF reproduced the
full listing byte for byte. The empty-directory Q800 observation alone
does not establish which behavior is correct for a multi-block listing.

## Q800 multi-block comparison

Two fresh 80-entry directories on A/UX 3.1.1 gave identical results.
The 2048-byte listing had a 20-byte record beginning at offset 512.
Requests of 513, 513 and 4096 bytes returned 512, 512 and 1024 bytes,
with starting offsets 0, 512 and 1024. The next call returned zero at
2048. Using 512 for the second request gave the same result. Both
sequences reproduced the full listing and matched four aligned reads.

Executor on 8a61908f7 split that record. The [verified correction](AUX-Ext2-Directory-Blocks.md) handles mounted getdirentries
separately from ordinary read. These measurements began at offset zero
and do not establish behavior after an unaligned seek.
