# A/UX file times on mounted ext2

On 0aa2ba097 the installed libc returned ENOSYS (102) for utimes.
utime set only mtime on regular files. A stat of the same file always
reported zero atime.

## Reference measurements

I compiled a small C probe in CommandShell on a disposable QEMU Q800
snapshot of A/UX 3.1.1, running as root with networking off. Each call
printed its result and errno, then stat fields at offsets 18, 22, 26,
30, 34 and 38. Tracing the installed libc on Executor with
EXECUTOR_AUX_TRACE=1 identified the two entry points.

| Call | Trap and selector | Arguments | Seconds in the buffer |
| --- | --- | --- | --- |
| utimes | 15, 145 | A0 path, D1 buffer | atime +0, mtime +8 |
| utime | 0, 30 | stack +4 path, +8 buffer | atime +0, mtime +4 |

* With four longs 111, 999999, 222, 666666, utimes returned success.
  Stat showed 111 at +18 and 222 at +26. Offset 22 held the inode
  number and offsets 30 and 38 were zero. Setting the microseconds to
  -1 and 1000000 also succeeded with the same seconds. utime with the
  original buffer yielded 111 and 999999.
* Both calls with a null buffer set both times to the current second.
  Repeating the same explicit utimes two seconds later advanced ctime
  at +34 by two seconds.
* Both calls followed a final symlink and worked on directories. After
  utimes through a link, lstat still showed the link's original times.
  A dangling link, missing file or empty name gave errno 2. A regular
  file as a parent or with a trailing slash gave 20. A self-link gave
  82 for utime, utimes and stat. Executor keeps the existing 16-hop
  limit and uses 82 for the two time calls only. Other operations
  retain their existing error 90, as does the hidden /.aux-open path.
* An unmapped buffer at 0x30000000 gave EFAULT (14), including with
  missing names. For utimes this took precedence over empty names,
  non-directory parents and loops too. An unmapped pathname gave 14.
  In a probe with the first inaccessible page at 0x403000, utimes
  succeeded with 16 readable bytes and failed with 12. utime failed
  with four. The Q800 could read across address wrap from -1, so that
  address makes a poor invalid-pointer test. Executor rejects wrapping
  ranges. The VM was stopped and its snapshot discarded.

## Implementation and checks

The frontend updates the resolved inode's atime, mtime and ctime using
one lwext4 inode reference. Stat and fstat read times from the same
metadata lookup as mode and ownership. This covers existing open files,
hard links and directory descriptors without another timestamp cache.
Truncation keeps its existing mtime-only update. No host timestamp
calls, new disk format or changes to block sync. Temporary and UFS
sessions retain their existing utime behavior and ENOSYS for utimes.

Use the [private image instructions](AUX311.md#private-ext2-developer-image)
with EXECUTOR_AUX_EXT2_IMAGE set. Aux68k.Ext2DeveloperImage compiles
the guest probe, checks links, directories, null times, invalid buffers,
errors and metadata preservation, then starts a new runtime to check
both seconds and content. The Linux lookup fault sweep also injects
EIO into utimes and checks that the original inode and times survive.
Aux68k.UfsOverlay checks unsupported sessions. The ext2 branch of
tab_aux_ufs.mjs compiles a guest program to stamp a symlink target and
checks both seconds again after browser reload, before reading data.

Independent QA on 960fa7a5a passed 32 native, 29 single-thread WASM
and 31 threaded WASM Aux68k checks. All four Chromium configurations
verified the stamped times after reload before reading the file. The
merged native image passed e2fsck. Both hard links and the directory
showed the expected access and modification seconds in debugfs.

## Browser automation limit

Keep the filename setup and probe build as separate shell commands.
The 1024-byte browser request buffer holds the nine bytes of `aux-shell`,
two NULs and 1013 argument bytes. In all four browser configurations an
ASCII command padded to 1013 bytes returned the full ENDMARK. At 1014
bytes it returned ENDMAR and still exited successfully.

Joining the 762-byte setup and 291-byte build with ` && ` produced 1057
bytes. Truncation dropped the closing quote, redirect and compiler command.
Neither stamp.c nor stamp existed before explicit sync. Both existed
after splitting the commands and survived reload. This affects automation
requests. Keyboard input uses a separate path.

## Next observed gap

On Q800, reading one byte after setting atime to 111 advanced it to
the current second and left mtime at 222. Executor reads still leave
atime alone. Measure which reads dirty the reference inode before
adding writes to a read path. Access enforcement and general ctime
maintenance remain outside this change.
