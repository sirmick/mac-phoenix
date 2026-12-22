# Guest mode and ownership on mounted ext2

On f58da7b88, Apple's chmod, chown and chgrp failed on a shell-created
file. Numeric ls still showed 0666 and IDs 0/0 despite the default 022
mask. The guest linker also called chmod on its output.

## A/UX 3.1.1 observations

The installed utilities used trap 0 selectors 15 and 16. chown passed
-1 for the group and chgrp passed -1 for the owner. Compiling probes
with the mounted cc confirmed trap 15 selectors 143 and 144 for fchmod
and fchown. Both header layouts use the same stat, fstat and lstat
selectors (125, 124, 111). The runtime fills both ID pairs.

| Guest structure | Bytes | UID and GID offsets |
| --- | ---: | --- |
| Default stat | 58 | 8 and 10, unsigned words |
| _POSIX_SOURCE stat | 58 | 50 and 54, longs |
| xstat, xfstat, xlstat (163, 162, 166) | 98 | Same pairs as stat |

On an isolated QEMU Q800 snapshot with no network, root ran chmod 6751
on a symbolic link. The target changed. chown changed the link itself
and chgrp worked on a dangling link. Changing the target owner preserved
both set-ID bits. Compiled calls with owner 65536 and -2 produced 0 and
65534. Group 65535 left the existing group untouched. The shell started
with mask 022. With 027 a new directory had mode 0750 and a redirected
file had 0640. The snapshot was discarded.

## Implementation and limits

The frontend reads and edits the ext2 inode through lwext4. Mode changes
preserve file type. Owner arguments narrow to 16 bits before the unchanged
ID check. Changes update inode change time and leave modification time
alone. New open, creat and mkdir calls apply the process mask only when
creating an entry. Existing overlays need no migration. Metadata uses
the same block sync as data. There is no new crash recovery guarantee.

Open regular files retain the same inode through hard links, rename and
last unlink. fstat hides the private hold link. Directory descriptors
hold a listing only. After rmdir they reject metadata writes with EINVAL
and fstat returns EIO so a reused inode cannot be targeted. These errors
are Executor policy. Guest device endpoints have no writable ext2 inode.
UFS and temporary sessions keep ENOSYS for all four mutations.

No host permission calls, account switching or access enforcement.
The provisioner omits source ownership. New inodes start at 0/0.
The Q800 created a directory under /tmp with group 2 and a regular file
with group 0. Group inheritance remains open. Change times for other
operations remain partial. An installed libc probe calling utimes on a
regular file reached selector 145 and returned errno 102. Compare that
call and its timestamp precision with Q800 next.

## Reproduction

Use the [private image and mounted browser instructions](AUX311.md#private-ext2-developer-image).
Run the Aux68k CTest selection with EXECUTOR_AUX_EXT2_IMAGE set.
Ext2DeveloperImage starts a fresh runtime per shell command. It checks
a metadata-only edit, both stat layouts, link traversal and failures,
open descriptors surviving replacement and unlink, and persistence.
UfsOverlay also exercises all four unsupported selectors on temporary
and UFS sessions. The Chromium tab_aux_ufs replay changes a hard link
with the Apple utilities, removes that name and checks numeric ls for
0640 and 123/45 on the original before and after reload.

After the inode correction, Release checks on devel passed 32 native,
29 single-thread WASM and 31 threaded WASM Aux68k tests. Both Chromium
builds passed the mounted ext2 replay with server and browser-local saves.

## Lookup failures and inode reuse

On 19a76b013 a failed final lookup in open could allocate a synthetic
descriptor number after the runtime had already found the real inode.
The Linux native Ext2DeveloperImage test advances the synthetic counter
with pipes until the next ID matches the guest /usr directory. A
one-shot EIO on the sixth lookup during regular-file open sent the
guest's fchown to /usr. Its owner change survived remount of the
disposable overlay. Directory open reproduced this at lookup five.
Path stat returned a wrong inode, rmdir left a stale descriptor usable,
and unlink and rename could miss the hold on an open inode.

Ext2 opens now take identity directly from the opened file or validated
directory. Stat uses its lookup result. Rmdir invalidates descriptors
using the same inode it checked before removal. Unlink checks the victim
before selecting the hold and rename passes its checked destination to
the driver. Virtual endpoints retain synthetic IDs without writable
metadata. UFS keeps its existing numbering.

The Linux test wraps ext4_raw_inode_fill only in executor_aux_tests.
The guest marks one syscall at a time. The test injects EIO at each
successive lookup of the selected name until the call runs without a
fault. With checked directory iteration the sweep covers 15 fault
positions across six operations plus six successful controls. The probe
checks the original descriptor after failures, creates replacements
after unlink, rename and rmdir, then remounts to check ownership and
modes. It also checks that /usr retains its owner and group.

## Directory enumeration and removal

On c18bf237e, failing iterator initialization or either advance before
the first child made rmdir succeed and delete an open d/file. The
deletion survived remount. Failing the advance after the child hid
the error and returned ENOTEMPTY. The old driver used ext4_dir_entry_next,
which reports errors as end of directory. For this reproduction only,
the native test linked the old ext4.c object without LTO so the linker
could intercept calls between lwext4 translation units.

The driver now checks inode acquisition, iterator initialization, every
advance and both releases. A failed walk returns EIO before the runtime
can invoke recursive ext4_dir_rm. A successful walk must still establish
that the directory is empty. The guest cannot run between these steps.
Directory open also rejects an incomplete walk.

The normal Linux Release test wraps iterator init and next in the test
executable. Each of the four faults must fire once and return EIO.
Retrying rmdir returns ENOTEMPTY. The original descriptor can still read
the five bytes and set mode 0610 and IDs 81/82. A fresh runtime checks
the file against its saved inode number, content, mode and IDs, checks
the unrelated file's owner and mode, then unlinks the child and removes
the empty directory. These tests do not simulate interrupted writes.

Exclusive creation now checks the resolved directory entry once in
openFile. O_CREAT | O_EXCL on an existing directory returns EEXIST,
or EIO if lookup fails. The dangling symlink test still expects EEXIST.

## Independent verification on 0aa2ba097

Aux68k passed 32 native, 29 single-thread WASM and 31 threaded WASM
checks. A native watchpoint confirmed 16 lookup faults, one iterator
initialization fault and three advance faults. The guest preserved
/usr ownership and open children. Three merged images passed e2fsck.
Changing mode and ownership preserved mtime. A newly created file had
zero ctime until the metadata change.

All four Chromium configurations preserved mode 0640 and IDs 123/45
through reload and remount. Five of six attempts completed. In the
first concurrent batch, threaded local mode passed the two metadata
checks then timed out waiting 20 seconds for CommandShell. Fresh stock
and instrumented reruns passed without a timeout change. Cause unknown.
