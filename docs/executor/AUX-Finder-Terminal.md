# Packaged Terminal from Finder 7.0.1 (A/UX)

Use a fresh [Finder fixture](AUX-Finder.md#private-replay) and a copy of
the [packaged Terminal disk](AUX311.md#macintosh-terminal). Keep the
images and screenshots in a private directory outside every web root.
For each Chromium build (EXECUTOR_AUX_THREADS OFF and ON), with the
[Finder replay](AUX-Finder-Replay.md#executor-regression) environment, run

```sh
python3 -B tools/aux311/finder.py "$raw" "$stock" "$private/aux701.img"
cp "$HOME/storage/work/aux311-terminal/Terminal.img" "$private/Terminal.img"
for build in build-OFF build-ON; do
    node executor/tests/web/tab_terminal.mjs "$build/executor/frontends/wasm" \
        "$private/aux701.img" "$private/Terminal.img" "$private/$build.png" --aux-finder
done
```

1. At 640×480, double-click UNIX (fourth disk at 600,207), type `t`
   and press Command-O. Check that Terminal comes to the front with
   the A/UX Terminal window and a `# ` prompt.
2. In that window type the following lines. Check the output separately
   from the command echo. Quit with Command-Q, then use Command-W in
   Finder to close the still-open UNIX window.

```sh
uname -a
cd /tmp
pwd
echo amber >sample
cat /tmp/sample
cat sample | sed s/am/tim/
# Type echo edix, Backspace, t, Return. Then Up, Backspace, ted, Return.
expr 6 + 7
```

The tab checks foreground process, visible windows and exact QuickDraw
strings. Both steps use guest input throughout. The ordinary invocation
without `--aux-finder` retains its separate launch and restart tests.

## Results on devel, 2026-12-22

Both steps passed twice per Chromium build and once end to end in Qt
on 1296600a0. Finder's resource fork matched the hash in the fixture
guide. All three showed `A/UX executor 3.1.1 SVR2 mc68040`, `/tmp`,
`amber`, `timber`, `edit`, `edited` and `13`, then returned to a Finder
that closed UNIX. Wash runs used a private server harness copy pinned
to loopback port 12368.

For Qt under Xvfb, use XTest with Super as Command and inspect the screen.
UNIX was the second disk at guest (600,103) with this startup order.

```sh
build-native/executor-desktop --data "$(mktemp -d "$private/data.XXXXXX")" \
    --system "$private/aux701.img" --disk "$private/Terminal.img" --size 640x480 --scale 1
```

Apple's CommandShell was absent from the Finder Apple menu inspected
in Chromium. UNIX was an HFS disk containing only Terminal. The shell
uses its own temporary files. Opening CommandShell from Finder and
sharing a UNIX tree with it remain unverified until that UI exposes them.

## Independent verification

On c2a3b595e both journeys passed in five fresh sessions, two on each
Chromium build and one on Qt. Each run opened Terminal through Finder,
then used the keyboard in the same shell window. QA added a unique sed
result per session and checked that it was absent before the command.
The transformed output differed from the echoed input. The sample file
remained readable by relative path. After Command-Q, Finder closed the
UNIX disk window on Command-W. The Qt Finder fork matched the reference
and all five input and fixture image hashes stayed unchanged.

## Nested shell before the [terminal detection fix](AUX-Terminal-TTY.md)

On e505e657e both browser builds reproduced a blank line after `ls`
then `sh`. Typing `expr 419 + 73` still printed 492. Exit returned to
the same parent PID. On that build, `sh -i` restored the prompt.

In packaged Terminal, `test -t` returned 1 for descriptors 0, 1 and 2
in the parent, plain child and explicitly interactive child. In Apple's
CommandShell on the guest PTY the same checks returned 0 and plain sh
prompted. Both plain shells reported flag s, so that flag alone does
not establish whether the shell displays a prompt.

### Guest terminal detection

On e505e657e the original /bin/sh issued ioctl (trap 0, syscall 54)
with TCGETA (0x40125401) at 00009c20. In packaged Terminal the first
check on stderr returned ENOTTY. The shell proceeded to read without
checking stdin or writing a prompt. In CommandShell both stderr and
stdin succeeded and the shell wrote two prompt bytes on stderr.
With piped input stderr succeeded but stdin returned ENOTTY. That
child wrote its output without a prompt. No startup check used stdout.

The long PTY debugger run failed during teardown after the checks.
The ordinary PTY trace and shorter piped control completed.
