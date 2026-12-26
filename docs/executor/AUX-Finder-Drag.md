# Finder 7.0.1 (A/UX) drag on classic volumes

## First stop

The [private Finder](AUX-Finder.md#private-replay) on 7.6.1 aborted in
Qt during mouse tracking. The return address was $07d82034 for both
again → box and again → Trash. In a Release build under GDB,
breaking on Executor::traps::unknown_selector_68k for selector 4 showed
OSDispatch. The trap at $07d82032 is **CODE 28 +$812**, measured from
the start of the expanded resource at $07d81820, including its four-byte
header. Only CODE 28 has expanded size $1264 in this fixture. Its jump
table offset $1288 and count 21 matched the loaded block. The 20 bytes
around the trap matched the Q800 caller at $f60672.

In two fresh data directories I created replay with Command-N and made
box and again by duplicating and naming them. For the folder test I
placed an 11-byte seed in each before dragging. For Trash I put it in
replay before duplication. The latter showed one item and 11 bytes in
again Info and accepted Command-W before the drag. Both aborted runs
left exactly the three original seed paths with identical content
(`finder test`) on the host volume. Filesystem access alone says nothing
about a live Finder after the abort.

## Reference contract

On an isolated Q800 running Apple's A/UX 3.1.1, the OSDispatch entry
at $304bf2 received SP $f9d868, return PC $f60674, selector word 4,
then a reserved four-byte result. **No arguments.** At return SP was
$f9d86e, pointing at $f0ffb4. Finder compared the popped long against
the previous layer at A4+12. The caller's SP thus returns to its value
before reserving the result. D0 is scratch.

The handler at $348c76 carries the debug name C_GETLAYER. It reads the
Process Manager globals through $b7c, follows the pointer at offset
−828 and returns the pointer at offset +112 ($fa7c50 held $f0ffb4).
It restores A5 and saved registers. I saw no write to the process,
layer, windows or file system in this handler. On crossing onto bare
desktop Finder also used the return PCs $f607ce (fallback when
OSDispatch $0f returned nil) and $f6059e (another layer comparison).

## Executor result, 2026-12-26

OSDispatch $4 now returns the calling process's layer record. GetCurLayer
can instead identify a root, foreign or floating layer. The native test
`Windows.GetLayerFollowsCallerWhileRootIsCurrent` selects the root and
checks that GetLayer still returns the same process layer.

Qt opened box after moving again into it and opened Trash after a
separate move of again to Trash. Each fresh volume had all three
11-byte seeds at the expected paths. The [Chromium replay](AUX-Finder-Replay.md#executor-regression)
moves again into box and then moves box with its contents to Trash.
A filesystem read alone can succeed after Finder aborts, so the replay
also opens each destination with a new double-click.

## Repeat the two HFS drops

Use the [replay setup](AUX-Finder-Replay.md#q800-procedure-and-cross-checks)
with QEMU 10.0.13, snapshot mode on **both** raw disk and PRAM, no
network and private Unix monitor and GDB sockets. Boot to the desktop
before attaching. Close /, type m and Command-O to open Macintosh HD.
Use Command-N twice to make empty folders box then seed at its root.
For each row below, start this command in the private VM directory,
then perform the drag. Set REPO to the checkout.

```sh
timeout 120 gdb-multiarch -nx -q -batch -ex 'set architecture m68k' \
  -ex 'set endian big' -ex 'target remote gdb' \
  -x "$REPO/tools/aux311/finder_drag.gdb"
```

| Drag seed | HFSDispatch 5, PBCatMove on vRefNum −2 | Fresh Finder input after release |
| --- | --- | --- |
| Macintosh HD → box | ioDirID 2 → ioNewDirID 109 | Double-click box. It opened with seed as its only item. |
| box → Trash icon | ioDirID 109 → ioNewDirID 101 | Double-click Trash. It opened with seed present and box showed zero items. |

Both observer runs hit the same return PC and stack values above.
Check the printed return PC against $f60674 for this fixture. The first
breakpoint filters by Finder A5 and selector, so another GetLayer caller
can match. A different return PC does not establish the CODE 28 site.
The [observer](../../tools/aux311/finder_drag.gdb) checks the result,
stack cleanup, Finder A5 and move name. It records the parameter block
at entry. Verify the actual move and responsiveness with the follow-up
input. Directory IDs are observations on a fresh snapshot. A timeout
on a different layout is inconclusive. Leave Trash unemptied and
discard the overlay. These checks cover same-volume HFS folders only.
The UNIX tree, cross-volume copies and permanent deletion are separate.
