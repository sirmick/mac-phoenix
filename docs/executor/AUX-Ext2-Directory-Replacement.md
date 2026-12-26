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
on Executor only.
Final symlink moves remain unsupported.

## Working directory discrepancy

Four isolated Q800 tests ran as root with same-parent absolute paths.
The caller or a child used the empty destination as its working directory,
with and without an extra open directory descriptor. Apple allowed all
four replacements. The source tree appeared at the absolute destination
path. Relative stat of dot and of the incoming child returned ENOENT for
the process left in the displaced directory. An extra descriptor retained
the old inode with zero links.

Executor previously returned EBUSY (16). After a successful rename
or rmdir the runtime now clears the absolute working path of each
process left in the unlinked directory. Relative paths return ENOENT
even if another directory takes the name. Absolute paths still work,
including chdir to rejoin the tree. The source and its descendants
continue to follow a move.

The native Ext2DeveloperImage test builds displace with guest cc. The
caller replaces its own cwd without an open descriptor, then a child
replaces its parent's cwd with a descriptor open. Both check relative
stat and creat, absolute access and recovery by chdir. The descriptor
keeps the old inode with zero links. A separate rmdir test recreates
the old path before trying a relative write. Apple behavior for lookup
of .. and cross-parent replacement of a live cwd remains unmeasured.

On 2026-12-26 the Aux68k selection passed 33 native, 30 single-thread
WASM and 32 threaded WASM tests. A temporary copy of tab_aux_ufs.mjs
also compiled and ran the same displace source in Chromium with server
storage on both builds. Both invocations completed and the shell printed
the final marker. The permanent probe lives in executor/tests/aux68k.cpp.

## Independent verification

For open destinations outside the working-directory restriction, the
integrated build passed the selected Linux (39), single-thread WASM (35)
and threaded WASM (38) tests. Four Chromium runs checked both directory
layouts and regular-file replacement through reload and remount. Native
checks also covered directory iteration failures and artificial link
saturation. These tests do not establish rollback after late I/O errors.
