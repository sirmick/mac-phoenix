# Open directories after rmdir on mounted ext2

The [Q800 probe](AUX-Ext2-Directory-Times.md#next-measured-gap) found
zero links on the old descriptor and EOF on a 512-byte read after
recreating the directory. On 281890732 the guest probe below reproduced
EIO from fstat and a read advancing the offset from zero to 512, with
the replacement using the same inode number.

Executor now takes a metadata snapshot only when the directory is open.
After successful removal all matching open descriptions share that copy
and discard their cached listings. Each keeps its inode number and offset.
A later removal skips already detached descriptions. Failed removal leaves
the descriptors live. The last close releases the copy. No holding link,
overlay change or access check is needed.

This supersedes the EINVAL and EIO behaviour in the
[metadata notes](AUX-Ext2-Metadata.md#implementation-and-limits).

## Q800 measurements

A/UX 3.1.1 ran offline on QEMU 10.0.13 q800 with 128 MiB and disposable
disk and PRAM snapshots. Root compiled the probe with cc in CommandShell.
It opened an empty directory, set atime and mtime to 111 and 222 with
utimes, and sampled fstat two seconds apart. Two fresh directories gave
the same results. Times below are seconds from the first sample except
for the literal values 111 and 222.

| Operation | Links | Size | Mode | UID/GID | atime | mtime | ctime |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Initial utimes | 2 | 512 | 0700 | 0/2 | 111 | 222 | +0 |
| rmdir | 0 | 0 | 0700 | 0/2 | +2 | +2 | +2 |
| Recreate and retime, inspect old fd | 0 | 0 | 0700 | 0/2 | +2 | +2 | +2 |
| read 512 | 0 | 0 | 0700 | 0/2 | +6 | +2 | +2 |
| getdirentries 512 | 0 | 0 | 0700 | 0/2 | +8 | +2 | +2 |
| fchmod 0711 | 0 | 0 | 0711 | 0/2 | +8 | +2 | +10 |
| fchown 23/34 | 0 | 0 | 0711 | 23/34 | +8 | +2 | +12 |
| Inspect replacement | 2 | 512 | 0755 | 0/2 | 111 | 222 | +4 |

All calls succeeded. Both reads returned zero with base and position
zero. The old inode stayed 24213 in the second run and its replacement
was 26132. Q800 allocated distinct inodes in both runs. Executor ext2
immediately reused the number, which makes isolation observable. New
ext2 directories start with IDs 0/0. Live listings remain snapshots
taken at open. Multi-block request sizing is unchanged.

A third run on a fresh snapshot made two independent opens before
removal. The probe issued read and fchmod on the first, getdirentries
and fchown on the second. The fstat structures matched byte for byte
after every operation, with the same timing changes as above. The old
inode remained 37932 and the replacement was 22292. Both VMs were stopped.

## Reproduction

Run Aux68k.Ext2DeveloperImage with the [developer image](AUX311.md#private-ext2-developer-image).
The guest cc builds dirtimes. It checks that ENOTEMPTY leaves the open
directory readable and writable via fchmod. A child then removes and
recreates the empty directory and verifies inode reuse. The parent
checks fstat, read, getdirentries, dup, a separate open, metadata edits
and replacement isolation before close. Another mount checks replacement
mode, IDs, link count, atime and mtime. The metadata probe repeats removal
while the first descriptor survives. The fault probe checks successful
and failed removals under injected lookup errors.

The removal atime check failed at step 8 on 5c78b0be2. Updating all
three timestamps at removal fixed it. Native Release passed all 37
executor_aux_tests with a disposable overlay.
Browser builds were not rerun.

## Independent verification on bf890f4d7

The selected Release tests passed on Linux (38), single-thread WASM (34)
and threaded WASM (37). The independent guest cc probe completed on the
native runtime and all four Chromium server and local configurations.
The Qt request list ran out of polls during the guest clock waits, so
native verification used a runner linked with the Release archives.
The private Chromium harness allowed more polls for the same waits.

ENOTEMPTY preserved all 58 fstat bytes and offset 37 across a clock
tick. On successful removal the three times advanced together. Subsequent
EOF reads advanced only atime and descriptor edits advanced only ctime.
The duplicate shared offset 123 while an independent open retained zero.
The replacement retained its metadata across remount. The merged native
image passed e2fsck. Nonzero offsets and immediate inode reuse were
checked on Executor only.
