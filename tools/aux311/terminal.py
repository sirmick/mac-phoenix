"""Build a private Terminal disk from the local A/UX extraction."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from extract import PROGRAMS


def build(root, output, retro):
    if not (root / 'bin/sh').is_file():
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
            for index, name in enumerate(PROGRAMS, 128):
                path = root / name
                if not path.is_file():
                    continue
                data = path.read_bytes()
                print(f"""data 'UXbn' ({index}, "/{name}") {{""", file=rez)
                for i in range(0, len(data), 128):
                    print(f'$"{data[i:i+128].hex()}"', file=rez)
                print('};', file=rez)
        run('Rez', '--copy', 'Terminal.bin', 'tools.r', '-t', 'APPL', '-c', 'AxTm', '-o', 'Packed.bin')
        disk = work / 'Terminal.img'
        with disk.open('wb') as f:
            f.truncate(2 * 1024 * 1024)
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
    args = parser.parse_args()
    build(args.root.resolve(), args.output.resolve(), args.retro.resolve())
