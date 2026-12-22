# Plain sh in packaged Terminal

Use the [Finder keyboard replay](AUX-Finder-Terminal.md) with
`--aux-finder`. The test records the parent PID, types `ls` then `sh`
and waits for a new prompt after the echoed `# sh` before sending more
input. It checks a different PID, `expr 419 + 73` producing `492` and
another prompt, then `exit` and the original PID. Finally
`echo expr 27 + 5 | sh` must print just `32` before the parent prompt.

On 2c36081af the single-threaded browser stopped at the missing child
prompt. The [guest trace](AUX-Finder-Terminal.md#guest-terminal-detection)
showed sh checking stderr first. Packaged Terminal now exposes TCGETA
on its input and output descriptions. Stderr shares the output description.
The query reads the session console termio. Editing and echo stay in
Terminal. No other terminal ioctls were added.

On devel on 2026-12-22 the replay passed in Chromium with UNIX threads
off and on. Qt under Xvfb showed the same sequence with PIDs 1, 3, 1.
A separate single-threaded browser check returned status 0 for `test -t`
on 0, 1, 2 and 3 with `3>&2`, and 1 for stdout and stderr redirected
to files. The native Aux68k test also checks ENOTTY on duplicated
automation output without private media.

## Independent checks on b6bcdf8be

Qt and both Chromium builds opened Terminal from Finder. After ls and
plain sh, the child drew a prompt before receiving another key. The
observed PIDs went from 1 to 3 and back to 1. The child returned 492
for the arithmetic check. The piped shell printed only 32 before the
parent prompt. Editing, history and quit back to Finder passed.

All three frontends reported terminal status on descriptors 0, 1, 2
and a duplicate of 2. Redirecting to a file removed terminal status
for that descriptor. Chromium also checked both orders of duplication
and redirection. Native automation streams remained nonterminals.
The selected Linux, single-thread WASM and threaded WASM suites passed
39, 35 and 38 checks respectively. This covers terminal identification,
not full PTY behavior.
