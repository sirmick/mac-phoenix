# ext2 sync after a failed device write

If `aux-sync` reports a save error, keep the session open, correct the
storage problem and retry `aux-sync`. Wait for `true` before closing.
The dirty block exists in memory. Closing the session can lose it.

## Reproduction

The [original atime failure](AUX-Ext2-Atime.md#open-write-failure)
reproduced with the native overlay opened read-only for the failing
writes. A private trace saw the real `ext4_block_flush_buf` return EIO
for inode-table block 11. Updating the in-memory atime from 111 to 333
succeeded. No reads of that inode intervened before sync.

| Check | lwext4 b2d8fe0 before fix | With fix |
| --- | --- | --- |
| Two syncs while writes fail | Both true | Both false |
| Snapshot atime | 111 | 111 |
| Two syncs after restoring writes | Both true | Both true |
| Snapshot atime | 111 | 333 |

lwext4 keeps the dirty bit on write-through failure. Its buffer release
path omitted the block from the list used by cache flush. The frontend
build now puts that buffer on the existing dirty list when the immediate
flush fails. A transient failure can clear on the first sync if the write
then succeeds. Repeated failures reach the existing volume sync error
path. Browser upload errors still follow the separate transport sync path.

This covers cached writes released through `ext4_bcache_free`. It adds
no rollback, crash recovery or guarantee that an interrupted multi-block
operation can be replayed. The guest operation can still succeed before
the checkpoint. Unmount also tries to flush buffers, so inspecting only
the final overlay could hide a false success.

## Regression

Run [the native ext2 test](AUX311.md#private-ext2-developer-image) on
Linux with EXECUTOR_AUX_EXT2_IMAGE set. Aux68k.Ext2DeveloperImage wraps
device registration to reach the transport. It counts device attempts,
copies both overlays before unmount, remounts each copy and checks that
a clean repeated sync adds no bytes. The test failed against the original
cache implementation. The shared dependency checkout stays untouched.

On devel, both pre-unmount snapshots merged into disposable image copies
passed `e2fsck -fn`. Independent `debugfs` reads confirmed 111 and 333.
The retry appended 4,120 bytes. All 37 native Release tests passed, as
did Qt CommandShell with remount and single-thread Chromium with both
local and server storage. The server
replay forced HTTP 503 on upload and reset, retried with `aux-sync` and
compared all 3 MiB plus 137 bytes in the guest. That tests upload retry.
The device failure injection ran only on Linux.

## Independent verification on 281890732

The transient block 11 failure recovered by the first sync. Sustained
failures with one and four inode blocks returned false three times
each. Snapshots taken before teardown retained the old values. Restoring
writes and retrying on the same mount committed the new values, adding
4,120 and 16,444 bytes respectively. Repeating sync added zero. The
probe also exercised cache pressure, reacquisition and a partial flush.
Five merged images passed e2fsck.

The native and two WASM test selections passed 38, 34 and 37 checks.
In both Chromium builds, server upload errors and browser-local flush
exceptions surfaced to the caller. After restoring the transport and
retrying, the guest compared all 3 MiB plus 137 bytes successfully.
All four replays completed through reload and remount. Only Linux
injected device faults. Keep the volume open until aux-sync succeeds.
