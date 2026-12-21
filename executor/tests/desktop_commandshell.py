"""Replay Apple's CommandShell on a private Q800 mount. Arguments: desktop, System image, raw disk."""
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
    for ch in text:
        request(f'aux-key {codes[ch]:02x}{ord(ch):02x}', 4)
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
        for screen, output in zip(screens[1:], ('cc=42', 'first', 'second', 'sum=42'), strict=True):
            assert output in screen, screen[-16:]
        assert "Make: `sum' is up to date." in screens[-1], screens[-1][-16:]
        assert '  path /usr/include/stdio.h\n' in log
    except Exception:
        print(log, file=sys.stderr)
        raise
