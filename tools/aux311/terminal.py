"""Build a private Terminal disk from the local A/UX extraction."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from extract import PROGRAMS, read_files


def commando_files(raw):
    # Keep the normal disk small. Only include trusted, named guest files.
    tools = PROGRAMS + 'bin/cmp bin/cp bin/du bin/find bin/mv bin/touch usr/bin/diff usr/bin/whoami'.split()
    # Keep these five executables available to the shell. Their definitions hit
    # unsupported NewControl variants in the 562-command sweep.
    blocked = {'awk', 'sed', 'sort', 'tail', 'tr'}
    commands = [Path(tool).name for tool in tools
                if not tool.startswith('shlib/') and Path(tool).name not in blocked]
    files = tools + ['mac/bin/cmdo', 'mac/bin/%cmdo', 'mac/bin/Commando', 'shlib/libmac1_s']
    files += [f'mac/lib/cmdo/{name[0]}/{name}' for name in commands]
    with raw.open('rb') as image:
        yield from read_files(image, files)
    # The same guest-only identities as the ls -l integration test.
    yield 'etc/passwd', b'root:*:0:0:root:/:/bin/sh\n'
    yield 'etc/group', b'root:*:0:root\n'
    yield 'commands', ('Type cmdo followed by a command, for example cmdo ls.\n' +
                       ' '.join(sorted(commands)) + '\n').encode()


def build(root, output, retro, raw=None):
    if not raw and not (root / 'bin/sh').is_file():
        raise SystemExit(f'No bin/sh under {root}. See extract.py.')
    source = Path(__file__).resolve().parent / 'terminal'
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        env = dict(os.environ, HOME=tmp, PATH=str(retro / 'bin') + os.pathsep + os.environ['PATH'])

        def run(*args):
            subprocess.run(args, cwd=work, env=env, check=True)

        tc = retro / 'm68k-apple-macos/cmake/retro68.toolchain.cmake'
        run('cmake', '-S', source, '-B', work, f'-DCMAKE_TOOLCHAIN_FILE={tc}')
        run('cmake', '--build', work)
        # Only files in the extraction list. The guest reads its own resource
        # fork, so no runtime host directory or separate server is needed.
        with (work / 'tools.r').open('w') as rez:
            files = commando_files(raw) if raw else ((name, (root / name).read_bytes())
                                                       for name in PROGRAMS if (root / name).is_file())
            for index, (name, data) in enumerate(files, 128):
                print(f"""data 'UXbn' ({index}, "/{name}") {{""", file=rez)
                for i in range(0, len(data), 128):
                    print(f'$"{data[i:i+128].hex()}"', file=rez)
                print('};', file=rez)
        run('Rez', '--copy', 'Terminal.bin', 'tools.r', '-t', 'APPL', '-c', 'AxTm', '-o', 'Packed.bin')
        disk = work / 'Terminal.img'
        with disk.open('wb') as f:
            f.truncate((4 if raw else 2) * 1024 * 1024)
        run('hformat', '-l', 'UNIX', disk)
        try:
            run('hcopy', '-m', 'Packed.bin', ':Terminal')
        finally:
            run('humount')
        with output.open('xb') as f:
            f.write(disk.read_bytes())
    print(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='new private HFS image')
    parser.add_argument('--root', type=Path, default=Path.home() / 'storage/work/aux311-lemu/userland')
    parser.add_argument('--retro', type=Path, default=Path(os.environ.get('RETRO68', Path.home() / 'opt/retro68/build/toolchain')))
    parser.add_argument('--commando', type=Path, metavar='RAW', help='build the Commando demo from the private Q800 raw disk')
    args = parser.parse_args()
    build(args.root.resolve(), args.output.resolve(), args.retro.resolve(), args.commando)
