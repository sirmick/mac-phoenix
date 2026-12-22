# Guest hard links on ext2

Before this change Apple’s ln failed with “Function not implemented”
on native and in Chromium. The native trace showed TRAP #0 selector 9.
The mounted ext2 driver uses lwext4’s counted link after the same parent walk as
[rename](AUX-Ext2-Rename.md). The installed headers set LINK_MAX to
32,767 and use a signed short for st_nlink.

Run Aux68k.Ext2DeveloperImage with the
[private developer image](AUX311.md#private-ext2-developer-image).
The test writes through an alias created by ln and reads the original.
After remount, a guest C probe compares device and inode numbers. Two
independent opens see the count change from two to one after unlink,
back to two after a cross-directory link, then one after rename replaces
one name. Final unlink leaves zero visible links. One descriptor writes
and closes, and the other reads its data. The test checks for leaked
private links before unmount. Another remount checks the surviving
aliases, removed names and files protected by failed calls.

The browser regression in executor/tests/web/tab_aux_ufs.mjs writes
through an alias, removes it and reads the original after reload.
For an independent check, the merged disposable native overlay passed
e2fsck -fn. Both surviving aliases had inode 9000 and two links.

Scope is mounted ext2 regular files. UFS and temporary trees still
return ENOSYS. The guest cannot link directories or use the private
hold directory. Final source symlinks remain unsupported. No new
storage format, permission checks or recovery guarantees. Next exercise
ln -s and readlink separately before metadata mutation.

## Independent verification

On 74fe3debd the native guest test passed and both Chromium builds
preserved changes across reload in server and local modes. A merged
snapshot passed e2fsck. The two surviving names shared inode 9000,
with a link count of two.

In a fresh guest directory, link an existing seed file to a name made
of repeated ASCII a bytes. A 254-byte name succeeded and reopened.
A 255-byte name failed with EIO even on its own and remained absent
after remount. A 256-byte name returned errno 83. The merged image
remained consistent. The [filename fix](AUX-Ext2-Names.md)
allows the 255-byte alias to be created and reopened after remount.
