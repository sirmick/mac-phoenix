# Directory rename on mounted ext2

[The 80-file test](AUX-Ext2-Directory-Blocks.md) now runs Apple's
`mv many moved` in /tmp. Before the change the native guest reproduced
exit 1 with rename unimplemented. It now exits zero. The guest opens
the moved tree after remount, renames it in place from inside it, then
forks inside its subdirectory. The child moves the tree to another
parent. Both processes can still use relative paths. A file created
using the parent's cwd survives another remount at dest/tree/sub/here.

## Reference

I compiled a libc probe in CommandShell on an isolated QEMU Q800 running
A/UX 3.1.1 with networking disabled and disposable disk and PRAM snapshots.
The VM has been stopped.

| Operation | Q800 result |
| --- | --- |
| Rename aa to aa/c/x | EINVAL (22) |
| Rename aa to bb with bb/c present | ENOTEMPTY (86) |
| Rename aa/. to zz | EINVAL (22) |
| From aa/c, rename /tmp/aa to /tmp/bb/k | Success |
| getdirentries on aa opened before that move | 512 bytes, .. inode 169004 matching bb |

## Implementation and limits

The pinned lwext4 directory move handles the entry, parent link counts
and on-disk .. for a missing destination. Executor updates cwd paths
in the moved subtree and the .. inode in open listings of that directory.
Other cached directory records retain their open-time snapshot. The
[regular-file path](AUX-Ext2-Rename.md) still handles replacement and
open targets. The private holding directory stays hidden. Root, /dev
and /tmp must stay in place for the mount. As before, there is no
journal or guarantee of rollback after a backing-store failure.

Run Aux68k.Ext2DeveloperImage with the [private image](AUX311.md#private-ext2-developer-image).
Native Release passed all 37 executor_aux_tests. The disposable merged
overlay passed all five e2fsck -fn checks and the base SHA-256 was
unchanged. Browser builds were not tested.

The next measured gap is rename onto an existing empty directory.
The guest probe gets ENOSYS (102) and can still remove the untouched
destination. Measure Q800 behaviour with the destination open before
adding replacement support. Final symlink moves remain unsupported.

## Independent checks on 864e60199

Native and four Chromium runs verified all 80 distinct file contents
after remount. Both processes followed the moved subtree. The open
directory kept its offset and reported its new parent after rewind.
Parent link counts went from 4 to 3 and 3 to 4. The normal merged
filesystem passed e2fsck.

Separate disposable overlays used synthetic parent counts. At 32767
links both mkdir and a move from another parent returned EMLINK.
Same-parent rename and regular file creation succeeded. Native and
both browser builds in server and local modes preserved the rejected
source and payload. These checks did not create 32767 subdirectories.

## Q800 reference for an open destination

One same-parent and one cross-parent guest libc probe on QEMU Q800
A/UX 3.1.1 returned ENOTEMPTY (86) for an occupied target. With the
target empty and open, rename succeeded from inside the source directory.
The displaced descriptor retained its original inode with zero links and
size. Both read and getdirentries returned EOF at offset zero and the
latter reported base zero. The cross-parent source count fell from four
to three and the destination parent stayed at three. The same-parent
drop from seven to six was inferred from a later listing.

The guest stat inode fields matched the post-move ls values modulo
65536. The shortened probe did not check full-width original IDs or
relative lookup after the move. Mounted Executor on 864e60199 returned
ENOSYS for both empty-target cases and left the target in place.
