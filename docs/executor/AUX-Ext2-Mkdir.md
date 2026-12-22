# mkdir leaf lookup on mounted ext2

Before the fix, a single injected I/O error on the first lookup of
/tmp/selected made guest mkdir return EEXIST for an existing directory.
For a missing name it returned success and the increased parent link
count persisted across remount. The directory predicate discarded the
error and the second lookup succeeded.

Syscall 108 now checks one mounted leaf lookup. An error returns EIO,
an existing entry returns EEXIST and only a missing entry reaches create.
The parent link limit still applies inside the ext2 driver.

Run Aux68k.Ext2DeveloperImage on native Linux with the
[private image](AUX311.md#private-ext2-developer-image). The guest libc
probe checks EIO, then checks the parent link count and either ENOENT
or the original directory inode, mode and two links immediately and
after remount. The separate limit overlay checks creation at 32766
parent links, EEXIST before EMLINK at 32767, and parent lookup EIO.
All 37 native Release executor_aux_tests passed. The base image SHA-256
was unchanged.

This covers lookup before mutation. Failures during directory creation
or subsequent mode and time writes still use the existing driver cleanup.
A failed cleanup can leave an incomplete entry. Testing those later write
failures is a separate gap. Browser builds and Q800 were not exercised.
