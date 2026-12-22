# Multi-block getdirentries on mounted ext2

Run Aux68k.Ext2DeveloperImage with the [private image](AUX311.md#private-ext2-developer-image).
Guest cc builds dirblocks in /tmp. With 80 files named entry000 through
entry079, the first call on bf890f4d7 returned 513 bytes at base zero
and left the position at 513, one byte into a 20-byte record.

For mounted getdirentries at a block boundary, Executor now rounds the
request down to a multiple of 512 after rejecting short requests. This
keeps the [Q800 sequences](AUX-Ext2-Directory-Times.md#q800-multi-block-comparison)
on record boundaries. Unaligned starting offsets retain their previous
behaviour pending a reference measurement. Ordinary read still returns
513 bytes for the same request on this listing.

Both 513/513/4096 and 513/512/4096 returned 512/512/1024 bytes.
Bases were 0/512/1024 and positions were 512/1024/2048. EOF returned
zero at base and position 2048. Each result matched the one-shot listing
byte for byte and every record fit its block.

Native Release passed all 37 executor_aux_tests including the existing
directory time, fault and removal checks. A private single-thread Release
Chromium replay used server storage and ran the same guest C probe
through aux-shell. Threaded WASM and local storage were not tested.

In that browser session, mv many moved exited 1 reporting rename as
unimplemented. A file check found many/entry000 and no moved/entry000.
The [directory move fix](AUX-Ext2-Directory-Rename.md) passed that case.

## Independent verification on e505e657e

The unchanged guest C probe from Q800 reproduced both sequences on
native Executor. All 82 records stayed within their blocks. Ordinary
read returned 513 bytes. Counts 0, 1 and 511 for getdirentries returned
EINVAL without changing the offset or atime. For a 513-byte request,
a bad data pointer left offset 0 and a bad base pointer left offset 512.

The selected native and WASM suites passed 38, 34 and 37 checks. Both
Chromium builds with server and local storage passed at initial mount,
reload and remount. The private probe allowed 2000 auxiliary shell polls.
The merged native image passed e2fsck. Unaligned starting offsets remain
unmeasured on Q800.
