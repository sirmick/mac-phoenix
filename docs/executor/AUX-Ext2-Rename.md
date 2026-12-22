# Guest rename on ext2

Run Aux68k.Ext2DeveloperImage with the [private developer image](AUX311.md#private-ext2-developer-image).
The installed cc builds a libc probe that issued TRAP #15 selector 123.
An open descriptor read the displaced contents. Reopening after sync and
remount found the replacement, a cross-directory move and the file inside
the directory protected by the failed replacements. Both ed aliases
survived. A merged disposable copy passed e2fsck -fn.

The probe also checks both operands with trailing slashes, dot components,
missing parents, regular files followed by .. and looping links. Both files
must retain their contents after remount. Relative and absolute symlink
fixtures exercise valid parent traversal. The native test inspects
`/.aux-open` before remount so startup cleanup cannot mask a leaked link.

The runtime serializes guest calls. For regular file replacement it pins
the target entry and protects a last link in /.aux-open before changing
either visible name. A missing destination gets a counted link before the
source is unlinked. A failed unlink rolls back the new link. Cleanup and
release errors are logged. Leftover private links are reaped on mount.
There is no crash or backing-store failure guarantee.
[Directory moves](AUX-Ext2-Directory-Rename.md) support unused destinations
on ext2. Moving to a different parent at the A/UX limit of 32,767 links
fails with EMLINK. Renaming within that parent still works. [Empty directory replacement](AUX-Ext2-Directory-Replacement.md)
adds no net link to the new parent. Moving a final symlink remains unsupported. UFS is unchanged.

A separate guest shell trace saw mv use 123 and exit zero. ln and ln -s
failed on 9 and 112. chmod and chown failed on 15 and 16 respectively.
Start with ln, check shared writes and final unlink across remount, then
symlinks and metadata. ls tolerated missing getdomainname (100).
