#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the common GPT reader through a native grub-fstest build."""
import pathlib
import struct
import subprocess
import sys
import tempfile
import uuid
import zlib


def image(sector_size=512, entry_size=128):
    blocks = 2048
    data = bytearray(blocks * sector_size)
    data[446 + 4] = 0xee
    struct.pack_into('<II', data, 446 + 8, 1, len(data) // 512 - 1)
    data[510:512] = b'\x55\xaa'
    table = bytearray(4 * entry_size)
    table[:16] = uuid.UUID('0fc63daf-8483-4772-8e79-3d69d8477de4').bytes_le
    table[16:32] = uuid.UUID('d596dc21-13f4-4944-a757-4a0b567df7c3').bytes_le
    struct.pack_into('<QQ', table, 32, 64, 127)
    # Exercise non-128-byte strides and the offset used by later entries.
    table[entry_size:entry_size + 16] = table[:16]
    table[entry_size + 16:entry_size + 32] = uuid.UUID(
        'bb141663-c47b-44e0-a7ad-9704ab5e7c70').bytes_le
    struct.pack_into('<QQ', table, entry_size + 32, 128, 191)
    n = (len(table) + sector_size - 1) // sector_size
    for current, alternate, entries in [(1, blocks - 1, 2),
                                         (blocks - 1, 1, blocks - n - 1)]:
        header = bytearray(sector_size)
        struct.pack_into('<8sIIIIQQQQ16sQIII', header, 0, b'EFI PART',
                         0x10000, 92, 0, 0, current, alternate, 64,
                         blocks - n - 2, bytes(16), entries, 4, entry_size,
                         zlib.crc32(table))
        struct.pack_into('<I', header, 16, zlib.crc32(header[:92]))
        data[current * sector_size:(current + 1) * sector_size] = header
        data[entries * sector_size:entries * sector_size + len(table)] = table
    return data


def header_crc(data, offset):
    struct.pack_into('<I', data, offset + 16, 0)
    size = struct.unpack_from('<I', data, offset + 12)[0]
    struct.pack_into('<I', data, offset + 16, zlib.crc32(data[offset:offset + size]))


def check(fstest, directory, name, data, valid):
    disk = directory / (name + '.img')
    disk.write_bytes(data)
    result = subprocess.run([fstest, str(disk), 'ls'], capture_output=True,
                            text=True, timeout=30)
    found = '(loop0,gpt1)' in result.stdout and '(loop0,gpt2)' in result.stdout
    passed = found if valid else '(loop0,gpt' not in result.stdout
    assert passed, (name, result.returncode, result.stdout, result.stderr)
    assert disk.read_bytes() == data, name + ': disk was modified'
    print(name + ': PASS')


def main(fstest):
    with tempfile.TemporaryDirectory(prefix='grub-gpt-') as temporary:
        directory = pathlib.Path(temporary)
        for size in (512, 4096):
            for stride in (128, 256, 1024):
                pristine = image(size, stride)
                for case in ('valid', 'primary-signature', 'primary-header-crc',
                             'primary-table-crc', 'backup-signature', 'both-invalid',
                             'primary-geometry', 'both-table-crc', 'bad-entry-size',
                             'table-outside-disk', 'partition-outside-usable'):
                    data = bytearray(pristine)
                    last = len(data) - size
                    valid = case not in ('both-invalid', 'both-table-crc',
                                         'bad-entry-size', 'table-outside-disk',
                                         'partition-outside-usable')
                    if case in ('primary-signature', 'both-invalid'):
                        data[size:size + 8] = b'BROKEN!!'
                    if case in ('backup-signature', 'both-invalid'):
                        data[last:last + 8] = b'BROKEN!!'
                    if case == 'primary-header-crc':
                        data[size + 16] ^= 1
                    if case in ('primary-table-crc', 'both-table-crc'):
                        data[2 * size] ^= 1
                    if case == 'both-table-crc':
                        table = struct.unpack_from('<Q', data, last + 72)[0]
                        data[table * size] ^= 1
                    if case == 'primary-geometry':
                        struct.pack_into('<Q', data, size + 24, 999)
                        header_crc(data, size)
                    if case in ('bad-entry-size', 'table-outside-disk',
                                'partition-outside-usable'):
                        data[last:last + 8] = b'BROKEN!!'
                        if case == 'bad-entry-size':
                            struct.pack_into('<I', data, size + 84, 0)
                        elif case == 'table-outside-disk':
                            struct.pack_into('<Q', data, size + 72, (1 << 64) - 2)
                        else:
                            struct.pack_into('<Q', data, 2 * size + 40, 100000)
                            struct.pack_into('<I', data, size + 88, zlib.crc32(
                                data[2 * size:2 * size + stride * 4]))
                        header_crc(data, size)
                    check(fstest, directory, f'{size}-{stride}-{case}', data, valid)


if __name__ == '__main__':
    main(str(pathlib.Path(sys.argv[1]).resolve()))
