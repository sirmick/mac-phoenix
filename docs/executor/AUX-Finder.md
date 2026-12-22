# Finder 7.0.1 (A/UX) on Executor

The Q800's original Finder runs interactively on Apple's 7.6.1 System in
native Qt and single-thread Chromium WASM. This exercises the classic
Macintosh desktop. Executor still reports no Gestalt `a/ux` version.
Finder checks that value before calling AUXDispatch selectors 39, 25
and 38. No Mac-side AUXDispatch implementation was needed for this
replay. The disk windows show HFS, with no UNIX volume attached.

## Private replay

Use the Q800 raw disk, the stock boot-7.6.1.img and a new image path in a
private directory outside the source tree and web roots. The fixture
builder uses hfsutils with an isolated HOME. It reads the AppleSingle
file at `/mac/lib/SystemFiles/shared/Finder`, copies the stock disk,
replaces Finder and verifies both forks on HFS readback. On the copy it
removes Clipping Extension and Finder Scripting Extension. This Finder
reported each extension as too new in successive modal alerts.

```sh
python3 tools/aux311/finder.py "$raw" "$stock" "$private/aux701.img"
build/executor-desktop --data "$(mktemp -d "$private/data.XXXXXX")" \
  --system "$private/aux701.img" --size 640x480 --scale 1
node executor/tests/web/tab_finder.mjs build-wasm/executor/frontends/wasm \
  "$private/aux701.img" --aux-finder
```

Use fresh data so a saved System Folder cannot supply a different Finder.
The tab test needs Go, Chromium and Playwright. The flag checks this
fixture's layout and skips the usual screenshot in the served directory.
For the measured run a private copy of the server harness bound loopback
port 12000. The disk was selected through the tab's file picker.

* Finder identity was FNDR/MACS, vers 1 short string 7.0.1 (A/UX),
  196 CODE resources and no data fork. The 379,366-byte resource fork
  read from the native session's System Folder after launch matched the
  original SHA-256 `f9c7a277c41d4a11d42f2470172ebb68f6612a2a220ec4c0363bce58e5f795f7`.
* On Qt under Xvfb, XTest double-clicks opened Macintosh HD (four items)
  then System Folder (15 items). Clicking the close box returned to the
  disk with System Folder selected. Chromium passed twice, checking the
  guest window list for the disk, the folder and the folder's dismissal.
  The private base image checksum stayed unchanged.
* The next gap is Finder access to the UNIX tree. Before advertising
  A/UX, compare the Q800's Gestalt response and those three selector
  results with the mounted tree's actual volume identity.

## First failure

Qt exited with status zero before Finder reached its event loop.
Finder's own segment loader raised SysError 15 when Get1Resource for
CODE 39 failed with memFullErr (-108). Its 399,360-byte private code
zone still had 383,840 bytes free. With no block offset on an empty
handle, HandleZone returned the enclosing application heap. ROMlib
already handled a nested code zone inside the Process Manager heap.
The same current-zone check now precedes the enclosing heap choices.
A nonempty handle still uses its block offset.

`HeapZone.ReloadEmptyHandleInNestedZone` failed on the old code for
both zone identity and the reallocated block's bounds. It passed after
the change. All 97 selected native checks passed, including stock Apple
7.6.1 and Executor's default boot.

```sh
ctest --test-dir build -j4 --output-on-failure \
  -R '^executor\.(HeapZone|FullHeap|ResourceTest|QuickDraw|Dialogs|desktop\.(finder|apple761))'
```

## Independent interaction checks

On c6de696fa, both Chromium builds passed all 22 normal
[Finder replay checks](AUX-Finder-Replay.md). In Qt, open the test folder
and wait until Finder shows the host-written seed before duplicating it.
An immediate duplicate during setup produced empty copies.

The separate Trash run failed on all three frontends. Qt aborted at
OSDispatch selector 4 from 07d82034. Both browser builds stopped drawing
and timed out on app and window queries after Command-W, even though
the worker still answered filesystem requests. All three original files
survived restart, with no copy at the Trash destination. Verify a successful
drag with both a file lookup and a subsequent Finder interaction.
