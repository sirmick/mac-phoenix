"""Replay CommandShell on a private Q800 or ext2 disk. Arguments: desktop, System image, disk."""
import json
import os
import subprocess
import sys
import tempfile


def request(text, polls=0):
    args.extend(['--request', text])
    args.extend(['--request', 'aux-poll'] * polls)


def line(text, polls=12):
    # ADB positions and translated characters for aux-key.
    codes = dict(zip('asdfhgzxcv bqweryt123465=97-80', range(30)))
    codes.update({' ': 49, '|': 42, '/': 44, 'm': 46, 'k': 40, 'l': 37,
                  '$': 21, 'n': 45, 'p': 35, 'i': 34, 'o': 31, 'u': 32})
    codes.update({'(': 25, ')': 29, '{': 33, '}': 30, ';': 41, ':': 41, '"': 39,
                  "'": 39, '.': 47, '>': 47, '?': 44, '#': 20, '<': 43})
    codes.update({'&': 26, '!': 18, '`': 50})
    for ch in text:
        request(f'aux-key {codes[ch.lower()]:02x}{ord(ch):02x}', 4)
    if polls:
        request('aux-key return', polls)


desktop, system, disk = sys.argv[1:]
with tempfile.TemporaryDirectory() as work:
    args = [desktop, '--system', system, '--data', work + '/data', '--timeout', '35',
            '--screenshot', work + '/shell.png', '--screenshot-delay', '1', '--quit']
    request(f'aux-mount {disk}\n{work}/changes')
    request('aux-exec /mac/bin/CommandShell', 32)
    for cmd in ('cd /tmp', 'marker=kept', 'echo $$ $marker', 'pwd', 'cat | cat', 'line'):
        line(cmd)
    request('aux-key 0803', 12)
    for cmd in ('echo $$ $marker', 'pwd', 'echo again | cat', 'exit'):
        line(cmd)
    request('app')
    request('aux-key command-n', 40)
    line('echo reopened')
    request('app')
    request('drawn')

    # Check the compiler in the reopened shell. Capture each result before
    # another screenful of keyboard echoes displaces it from drawn history.
    line('cd /tmp')
    line("echo 'int main() { return 42; }' > hello.c")
    line('cc hello.c -o hello', 160)
    line('./hello')
    line('echo cc=$?')
    request('drawn')
    for word in ('first', 'second'):
        line("echo '#include <stdio.h>' > hello.c")
        line(f"""echo 'int main(){{puts("{word}");return 0;}}' >> hello.c""")
        line('cc hello.c -o hello', 160)
        line('./hello')
        request('drawn')
    line("echo 'int main(){return value();}' > main.c")
    line("echo 'int value(){return 42;}' > value.c")
    line("echo 'sum: main.o value.o; cc main.o value.o -o sum' > makefile")
    line('make', 300)
    line('./sum')
    line('echo sum=$?')
    line('make', 32)
    request('drawn')
    # vi edits the guest file through the same PTY, then sh reads it.
    line('echo alpha > note')
    line('vi note', 48)
    request('drawn')
    line('A beta', 0)
    request('aux-key 351b', 8)  # Escape
    line(':wq', 48)
    line('echo saved=`cat note`')
    request('drawn')

    line('while :; do :; done &')
    line('b=$!')
    request('aux-key command-w', 32)
    request('drawn')
    request('aux-key command-period', 48)
    line('kill -0 $b')
    line('echo live=$?')
    request('drawn')
    request('aux-key command-w', 32)
    request('aux-key return', 64)
    request('aux-key command-n', 64)
    line('echo fresh')
    request('drawn')
    if disk.endswith('.ext2'):
        request('aux-stop')
        request('aux-sync')
        request('app')
    result = subprocess.run(args, env=dict(os.environ, QT_QPA_PLATFORM='offscreen', EXECUTOR_AUX_TRACE='1'),
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=45)
    log = result.stdout
    try:
        result.check_returncode()
        assert log.count('request app: "CommandShell"') == 2
        assert '2 reaped 3 status=2' in log and 'reaped orphan 4 status=2' in log
        assert '1 reaped 2 status=0' in log and 'bridge a92d 0 returned' in log
        screens = [json.loads(s.splitlines()[0]) for s in log.split('request drawn: ')[1:]]
        drawn = screens[0]
        expected = ['2 kept', '# pwd', '/tmp', '# cat | cat', 'line', 'line',
                    '# echo $$ $marker', '2 kept', '# pwd', '/tmp', '# echo again | cat', 'again']
        assert any(drawn[i:i + len(expected)] == expected for i in range(len(drawn))), drawn[-24:]
        assert 'reopened' in drawn
        for screen, output in zip(screens[1:5], ('cc=42', 'first', 'second', 'sum=42'), strict=True):
            assert output in screen, screen[-16:]
        assert "Make: `sum' is up to date." in screens[4], screens[4][-16:]
        assert '  path /usr/include/stdio.h\n' in log
        assert 'alpha' in screens[5] and '~' in screens[5]
        assert 'saved=alpha beta' in screens[6], screens[6][-10:]
        assert 'running?' in screens[7] and 'Cancel' in screens[7]
        assert 'live=0' in screens[8] and 'fresh' in screens[9]
        assert log.count('AUXDispatch selector=6 result=1') == 2
        assert log.count(' signal 1 handler=') == 2
        assert 'reaped orphan' in log.split(' signal 1 handler=', 1)[1]
        if disk.endswith('.ext2'):
            assert 'request aux-sync: true' in log and 'request app: "Finder"' in log
            again = subprocess.run([desktop, '--system', system, '--data', work + '/again',
                                    '--screenshot', work + '/again.png', '--screenshot-delay', '1', '--quit',
                                    '--request', f'aux-mount {disk}\n{work}/changes',
                                    '--request', 'aux-shell cat /tmp/note'],
                                   env=dict(os.environ, QT_QPA_PLATFORM='offscreen'), check=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=45)
            assert r'"output":"alpha beta\u000a"' in again.stdout, again.stdout[-1500:]
        # Keep raw input, arguments and file contents out of the coverage trace.
        for record in log.splitlines():
            if record.startswith(('  bridge ', '  path /mac/bin/%CommandShell')) or (
                    record[:1].isdigit() and any(k in record for k in (' trap0 ', ' trap15 ', ' forked ', ' exec '))):
                print(record)
    except Exception:
        print(log, file=sys.stderr)
        raise
