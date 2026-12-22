# Guest symbolic links on ext2

Run `Aux68k.Ext2DeveloperImage` and the Chromium replays in
[Private ext2 developer image](AUX311.md#private-ext2-developer-image).
Apple's ln -s used TRAP #15 selector 112. Before implementation the
installed libc probe's readlink (113) returned -1 with errno 102.

The guest now creates the links used by the [rename](AUX-Ext2-Rename.md)
and [hard link](AUX-Ext2-Links.md) probes. The mounted ext2 path walk
expands a link before consuming the next component, including `..`.
Relative targets start in the link's parent. Absolute ones restart at
the guest root. The 16-link limit and reserved `/.aux-open` apply
throughout the walk. UFS and temporary sessions still return ENOSYS
for both calls. Hard link and rename still exclude final symlinks.

The native probe compares stat with lstat and checks literal, dangling,
looping and intermediate links. readlink copies at most the requested
bytes with no terminator. A zero count returns zero and a negative count
returns EINVAL. These edge policies were tested in Executor only.
The browser writes through a hard link and creates a relative symbolic
link. After reload it reads through the symlink, removes it and reads
the original again. The merged native test overlay passed e2fsck -fn.

## lwext4 boundaries

* At b2d8fe0, ext4_path_check needs the delimiter within 255 bytes.
  Mounted ext2 rejects components longer than 254 bytes with A/UX errno
  83. A target is literal data up to 1024 bytes. A 255-byte component
  round-trips through readlink even though following it fails.
* ext4_fsymlink can overwrite an existing link or create missing parents.
  The runtime walks parents first and the driver checks the destination.
  A failed block allocation can leave an empty link, so the driver tries
  to remove it. In a separate driver check on a full 8 MiB disposable
  volume, a 60-byte target returned ENOSPC and left the name free.
  A 59-byte inline target then survived remount under that name.
  The merged copy passed e2fsck -fn with 2048 of 2048 blocks used.
  No crash or backing-store failure guarantee.

## Removed working directories and COFF resources

On a523acc2d the guest removed its current directory by absolute path.
A subsequent `symlink("target", "s")` recreated the directory and the
change persisted across remount. A bare name has no intermediate
component to check, so the runtime now verifies the resolved destination
parent before symlink and hard link creation. The guest probe expects
ENOENT for both, creat, mkdir and rename, then checks the directory is
still absent after remount.

The same test runs a synthetic hybrid through `/tmp/via/../app` with
`via` pointing to `sub/nest`. Two COFF executables exit with different
codes and two AppleDouble companions carry different TEST resources.
Originally the program exited with 42 from `/tmp/sub/app` while
Get1Resource returned `root` from `/tmp/%app`. UI_SETCOFFNAME now walks
the mounted path before choosing the companion. The program exits with
42 and reads `good` from `/tmp/sub/%app`.

Next test guest metadata changes independently of link creation.

## Independent checks on 852e064a1

On native, 15 and 16 links resolved before and after remount. A chain
of 17 returned errno 90. Literal targets of 59, 60, 255, 1023 and 1024
bytes round-tripped through readlink without overwriting the following
byte. A 1025-byte target returned errno 83 and left no link. Both merged
test images passed e2fsck. These are Executor measurements. The guest
filename limit is separate from the length of the stored target.

Both Chromium builds passed server and browser-local replays. An absolute
link followed by a relative link and then a parent component resolved
to the expected subdirectory after remount. Removing the link preserved
the target and freed the name for reuse.
