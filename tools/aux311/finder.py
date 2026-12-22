"""Make a private test disk with the Q800 A/UX Finder on a copy of a stock System."""

import argparse
import binascii
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from extract import read_files

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'macdecode'))
from rsrc import macbinary_forks, parse_resource_fork

SOURCE = 'mac/lib/SystemFiles/shared/Finder'
TARGET = ':System Folder:Finder'
SHA256 = 'f9c7a277c41d4a11d42f2470172ebb68f6612a2a220ec4c0363bce58e5f795f7'


def finder(image):
    _, blob = next(read_files(image, [SOURCE]))
    if blob[:4] != b'\x00\x05\x16\x00':
        raise ValueError('expected AppleSingle')
    count, = struct.unpack_from('>H', blob, 24)
    entries = {key: blob[start:start + size] for key, start, size in
               struct.iter_unpack('>III', blob[26:26 + 12 * count])}
    fork = entries[2]
    if entries[9][:8] != b'FNDRMACS' or entries.get(1) or hashlib.sha256(fork).hexdigest() != SHA256:
        raise ValueError('expected Q800 Finder 7.0.1 (A/UX)')
    resources = parse_resource_fork(fork)
    version = resources['vers', 1][1]
    print(version[7:7 + version[6]].decode('mac_roman'),
          sum(kind == 'CODE' for kind, _ in resources), 'CODE resources', SHA256)

    # hcopy -m expects MacBinary II. This Finder has only a resource fork.
    header = bytearray(128)
    header[1:8] = b'\x06Finder'
    header[65:74] = entries[9][:9]
    struct.pack_into('>I', header, 87, len(fork))
    header[122:124] = bytes([129, 129])
    struct.pack_into('>H', header, 124, binascii.crc_hqx(header[:124], 0))
    return header + fork + bytes(-len(fork) % 128)


def make_disk(raw, stock, output):
    with raw.open('rb') as image:
        binary = finder(image)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        def run(*args):
            subprocess.run(args, env=dict(os.environ, HOME=work), check=True)

        disk = Path(work) / 'boot.img'
        source = Path(work) / 'Finder.bin'
        check = Path(work) / 'check.bin'
        source.write_bytes(binary)
        shutil.copyfile(stock, disk)
        disk.chmod(0o600)
        run('hmount', disk)
        try:
            # Finder 7.0.1 rejects both 7.6.1 Finder extensions as too new.
            for name in ('Clipping Extension', 'Finder Scripting Extension'):
                run('hdel', ':System Folder:Extensions:' + name)
            run('hdel', TARGET)
            run('hcopy', '-m', source, TARGET)
            run('hcopy', '-m', TARGET, check)
            saved = check.read_bytes()
            if saved[65:73] != b'FNDRMACS' or macbinary_forks(saved) != macbinary_forks(binary):
                raise ValueError('Finder changed on HFS round trip')
        finally:
            run('humount')
        os.link(disk, output)  # refuse to overwrite an existing image


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('raw', type=Path)
    parser.add_argument('stock', type=Path)
    parser.add_argument('output', type=Path, help='new private image outside the source tree')
    args = parser.parse_args()
    make_disk(args.raw, args.stock, args.output)
