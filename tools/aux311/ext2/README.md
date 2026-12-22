# ext2 storage probe

This is an opt-in experiment against [lwext4 b2d8fe0](https://github.com/gkostka/lwext4/tree/b2d8fe025940cf4091fc40334aedd64d56034cdc).
The default build does not fetch or link it. The [opt-in runtime](../../../docs/executor/AUX311.md#private-ext2-developer-image) links the same restricted source list. Use synthetic images only.
The [upstream licence notes](https://github.com/gkostka/lwext4/blob/b2d8fe025940cf4091fc40334aedd64d56034cdc/README.md)
identify two GPLv2 source files. The build lists sources explicitly and
omits both ext4_extent.c and ext4_xattr.c. Journaling, extents and xattrs
are disabled. Check notices again before distributing a library.

## High-level API results

Keep the 4 KiB block storage. Defer adoption of lwext4's high-level file
API. On native Linux and both Emscripten builds in Chromium the same
three UNIX operations failed.

* Unlink an open file and recreate its name. Both files got inode 20.
  The old descriptor read the replacement's bytes. The last unlink frees
  the inode immediately. The guest needs it until the last close.
* Rename onto an existing file. The library returned EEXIST. Removing
  the target first would risk losing it if the rename fails.
* Seek 1 MiB past EOF. The library returned EINVAL. Executor already
  tests sparse extension in Aux68k.LargeUfsFiles.

The runtime uses the lower-level inode and block operations. A checkpoint
with a zero-link open inode failed e2fsck. Keeping one temporary link in
the reserved directory until final close passed. The probe deliberately
continues to measure upstream behavior without the adapter.

## Measurements

* A 6 MiB binary, source, hard link, symlink, case-distinct name, mode,
  explicit mtime, inode number and synthetic binary companion survived
  filesystem unmount and remount. Rename to an unused name succeeded.
  The companion tests byte preservation only.
* Native uses image_io with executor_host::Overlay, reopened from disk.
  The first sync produced 6,367,467 bytes. A one-byte edit and explicit
  mtime update added 8,228 bytes. The original image SHA-256 was unchanged.
  e2fsck passed all five checks on the merged copy.
* Chromium workers use image_io through Emscripten and Executor's
  OVERLAYFS. Both logged 1,550 dirty blocks then two, followed by one
  on unmount and nine for the remaining operations. They remount the
  same in-memory overlay. This measures the blocks handed to the storage
  layer. It does not test server or OPFS persistence across a page reload.
* llvm-size -t on the -Os library archives reported 52,118 bytes of text
  on x86-64 and 48,709 on each WASM build. These are object totals before
  link-time removal of unused code. They exclude cache allocations and
  do not measure the final application download size.

## Repeat

From the repository root, with CMake, Ninja, e2fsprogs, Emscripten and
the usual Executor Playwright environment available, run the following.
Use a new scratch directory per run. The probe exits 2 for unmet UNIX
semantics and 1 for an unexpected setup or test error. A fully compatible
implementation should exit 0.

```bash
src=tools/aux311/ext2
work=$(mktemp -d)
git clone https://github.com/gkostka/lwext4.git "$work/lwext4"
git -C "$work/lwext4" checkout --detach b2d8fe025940cf4091fc40334aedd64d56034cdc
mke2fs -q -t ext2 -b 4096 -I 256 -O none,filetype,sparse_super,large_file -F "$work/base.img" 32M
sha256sum "$work/base.img" > "$work/base.sha"
args=(-S "$src" -GNinja -DLWEXT4="$work/lwext4" -DCMAKE_BUILD_TYPE=Release)
cmake "${args[@]}" -B "$work/native"
emcmake cmake "${args[@]}" -B "$work/wasm"
emcmake cmake "${args[@]}" -B "$work/threaded" -DCMAKE_C_FLAGS=-pthread -DCMAKE_CXX_FLAGS=-pthread
for b in native wasm threaded; do
    cmake --build "$work/$b"
    llvm-size -t "$work/$b/libext2.a" | tail -1
done
"$work/native/probe" "$work/base.img" "$work/work.ov" "$work/merged.img"
sha256sum -c "$work/base.sha"
e2fsck -fn "$work/merged.img"
node "$src/browser.mjs" "$work/wasm" "$work/base.img"
node "$src/browser.mjs" "$work/threaded" "$work/base.img"
```
