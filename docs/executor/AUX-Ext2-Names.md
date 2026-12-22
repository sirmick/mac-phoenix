# Full-length filenames on mounted ext2

The installed A/UX headers set MAXNAMLEN to 255 and MAXPATHLEN to
1024. NAME_MAX depends on the filesystem. This supersedes the 254-byte
workaround in [symbolic links](AUX-Ext2-Symlinks.md) and resolves the
[hard link finding](AUX-Ext2-Links.md).

Before the fix, guest creat and open worked at 254 bytes and
returned ENAMETOOLONG (83) at both 255 and 256. Removing only the
runtime cap exposed EIO on creat and ENOENT on open at 255.
The existing validPath check rejects components over 255 bytes,
including after symlink expansion. Link targets remain literal data.

At lwext4 b2d8fe0, ext4_path_check must inspect byte 255 for a slash
or NUL after 255 name bytes. [ext2.cmake](../../executor/core/aux68k/ext2.cmake)
changes the loop bound in a build copy of ext4.c shared by the
frontends, provisioner and probe. Changing the input triggers CMake.
Zero or multiple matches stop configuration. When upgrading lwext4,
inspect ext4_path_check. Once upstream handles the delimiter, remove
the generated copy, restore ext4 to the source list and rerun the
[developer image checks](AUX311.md#private-ext2-developer-image).

* Aux68k.Ext2DeveloperImage runs an A/UX C probe twice across remount.
  It checks 254, 255 and 256 bytes in intermediate and final positions,
  hard links, symlink traversal and literal readlink data, rename and
  failure without clobbering a shorter name. Guest ls checks exact
  names sharing a 254-byte prefix.
* On a merged native overlay, debugfs confirmed distinct contents and
  inodes for the 254-byte file and its 255-byte neighbour. The renamed
  hard link shared the latter inode. All five e2fsck -fn passes were clean.
* tab_aux_ufs.mjs writes distinct files with a shared 254-byte prefix
  and compares their contents after a Chromium reload. Single-threaded
  and threaded builds passed with both server and local storage.

Only mounted ext2 was exercised here. Existing restrictions on directory
rename and final symlinks still apply. Metadata changes are separate.

## Independent checks on f58da7b88

Native and all four Chromium runs (single and threaded, server and
local) preserved distinct shared-prefix names across remount. Native
rejected 256-byte components with errno 83 without altering either
shorter file. Both merged test images passed e2fsck. The tests used
ASCII names. The three generated sources differed from the original
only at the loop bound. All 348 files checked in the lwext4 checkout
retained their original hashes.
