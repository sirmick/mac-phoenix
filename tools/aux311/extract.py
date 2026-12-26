"""Extract a small test set from the Q800 A/UX 3.1.1 raw image, read only.

This is a fixture reader for the known big-endian UFS1 layout. It never
mounts an image, follows links or uses a disk-supplied name on the host.
"""

import argparse
from pathlib import Path
import struct


PROGRAMS = ('bin/sh bin/echo bin/ls bin/cat bin/grep bin/expr bin/wc bin/sed '
            'bin/awk bin/head bin/tail bin/sort bin/tee bin/mkdir bin/rmdir '
            'bin/pwd bin/uname bin/date bin/rm bin/true bin/false usr/bin/tr '
            'usr/bin/uniq shlib/libc1_s shlib/libc_s').split()


HYBRID = ('mac/bin/cmdo mac/bin/%cmdo mac/bin/Commando mac/lib/cmdo/l/ls mac/lib/cmdo/g/grep '
          'mac/bin/CommandShell mac/bin/%CommandShell shlib/libmac1_s').split()


def read_files(image, names, *, catalogue=False, command_dirs=()):
    # Locate the root partition by Apple Partition Map name and type.
    for index in range(1, 65):
        image.seek(index * 512)
        entry = image.read(512)
        if (entry[:2] == b'PM' and entry[48:80].rstrip(b'\0') == b'Apple_UNIX_SVR2'
                and entry[16:48].startswith(b'UNIX Root&Usr')):
            start, sectors = struct.unpack_from('>II', entry, 8)
            break
    else:
        raise ValueError('no A/UX root partition in raw disk image')

    def read(fragment, size):
        if fragment * 1024 + size > sectors * 512:
            raise ValueError('read beyond root partition')
        image.seek(start * 512 + fragment * 1024)
        data = image.read(size)
        if len(data) != size:
            raise ValueError('truncated image')
        return data

    sb = read(8, 8192)
    if (struct.unpack_from('>I', sb, 1372)[0] != 0x11954
            or struct.unpack_from('>II', sb, 48) != (8192, 1024)
            or struct.unpack_from('>II', sb, 184) != (1920, 4096)
            or struct.unpack_from('>IIII', sb, 16) != (24, 264, 16, 0xfffffff0)):
        raise ValueError('expected the Q800 reference disk UFS1 geometry')

    def inode_record(number):
        group, index = divmod(number, 1920)
        block = read(group * 4096 + 16 * (group & 15) + 24 + index // 8, 1024)
        return block[index % 8 * 128:][:128]

    def contents(number, kind):
        inode = inode_record(number)
        size = struct.unpack_from('>I', inode, 12)[0]
        if inode[0] >> 4 != kind or size > 1024 * 1024:
            raise ValueError(f'unexpected type or size for inode {number}')
        pointers = struct.unpack_from('>13I', inode, 40)
        blocks = pointers[:12]
        if size > 12 * 8192:
            blocks += struct.unpack('>2048I', read(pointers[12], 8192))
        return b''.join(read(i, 8192) if i else bytes(8192)
                        for i in blocks[:(size + 8191) // 8192])[:size]

    def entries(directory):
        data = contents(directory, 4)
        pos = 0
        while pos < len(data):
            number, length, chars = struct.unpack_from('>IHH', data, pos)
            if length < 8 + chars or pos + length > len(data):
                raise ValueError('bad directory record')
            if number:
                yield data[pos + 8:pos + 8 + chars], number
            pos += length

    def lookup(directory, leaf):
        for name, number in entries(directory):
            if name == leaf.encode('ascii'):
                return number
        raise ValueError(f'missing {leaf} in directory {directory}')

    if catalogue:
        parent = lookup(lookup(lookup(2, 'mac'), 'lib'), 'cmdo')
        for group, directory in entries(parent):
            if group in (b'.', b'..'):
                continue
            for leaf, ino in entries(directory):
                if leaf in (b'.', b'..'):
                    continue
                if len(group) != 1 or not group.isalnum() or not leaf or not all(
                        chr(c).isalnum() or c in b'+-_.' for c in leaf):
                    raise ValueError('unexpected Commando name')
                yield 'mac/lib/cmdo/' + (group + b'/' + leaf).decode('ascii'), contents(ino, 8)

    def find(name):
        number = 2
        for leaf in name.split('/'):
            number = lookup(number, leaf)
        return number

    # Installed extras (including X11) can be absent from /FILES. Only
    # enumerate names here, leaving link resolution to the guest shell.
    for directory in command_dirs:
        for leaf, ino in entries(find(directory)):
            if leaf.startswith(b'%'):  # AppleDouble metadata
                continue
            mode = struct.unpack_from('>H', inode_record(ino))[0]
            if mode >> 12 in (8, 10) and mode & 0o111:
                yield directory + '/' + leaf.decode('latin1'), None

    for name in names:
        yield name, contents(find(name), 8)


def extract(image, out, hybrid=False):
    names = PROGRAMS + HYBRID if hybrid else PROGRAMS
    files = list(read_files(image, names))
    out.mkdir(mode=0o700)
    for name, data in files:
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    print(f'Extracted {len(names)} files to {out}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=argparse.FileType('rb'))
    parser.add_argument('output', type=Path, help='new private directory outside the source tree')
    parser.add_argument("--hybrid", action="store_true", help="also extract Commando and CommandShell")
    args = parser.parse_args()
    extract(args.image, args.output, args.hybrid)
