# Replacing an empty directory on mounted ext2

The [Q800 reference](AUX-Ext2-Directory-Rename.md#q800-reference-for-an-open-destination)
measured successful same-parent and cross-parent rename from inside the
source. An occupied destination gave ENOTEMPTY (86). Once empty, its
open descriptor kept its inode with zero links and size. Both read and
getdirentries returned EOF at position zero with base zero. The old
Executor result for the empty case was ENOSYS (102).

## What changes on disk

The driver checks emptiness with the existing error-reporting iterator.
It pins the destination entry and, when changing parents, the source's
.. entry before removing the source name. With guest execution paused
inside the syscall it redirects those entries to the source and new
parent respectively. Only the old parent loses a link. This also handles
a shared parent and a destination parent already at LINK_MAX.

The driver truncates and frees only the displaced inode. It never walks
a subtree to delete it. Open descriptors use the same detached metadata
as rmdir after success. The existing directory move code updates cwd
paths and open source listings. No holding name or new disk state is
needed. As for file replacement, errors releasing resources after the
switch are logged. A backing-store failure can leave an inconsistent
image. There is no journal or rollback guarantee.

## Native verification

Run executor_aux_tests with EXECUTOR_AUX_EXT2_IMAGE pointing to the
[private developer image](AUX311.md#private-ext2-developer-image).
Aux68k.Ext2DeveloperImage compiles replace with guest cc. Both layouts
check rejection while occupied, source and child identity, parent counts,
relative lookup, open source offset and .. after rewind, and EOF on
independent displaced opens. The next mkdir reused the old inode.
Changing the old descriptor's mode affected only its detached peer.
A fresh mount checked both trees and absence of the old names.

Injected errors at iterator initialization and three advances returned
EIO and preserved the incoming directory and occupied target across
remount. A separate synthetic 32767-link parent accepted replacement
while rejecting a new directory link. All 38 native Release tests passed.
The normal merged copy passed all five e2fsck -fn checks (9135 files,
49315 blocks). The base SHA-256 was unchanged. Browser builds were not run.

## Reference limits

The Q800 probe used short stat inode fields and inferred the same-parent
link count from a later listing. Relative lookup after rename, inode
reuse, nonzero offsets, metadata isolation and remount were tested here
on Executor only. Executor returns EBUSY for an empty target used as a
live cwd so relative paths cannot silently enter a different tree.
Measure that case on Q800 next. Final symlink moves remain unsupported.
