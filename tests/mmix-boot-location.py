#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check MMIX boot-disk and configuration discovery with disposable images."""
import argparse
import json
import os
from pathlib import Path
import select
import shutil
import subprocess
import time
import uuid


def command(args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, **kwargs)


def filesystem(work, build, name, marker):
    tree = work / (name + '-tree')
    modules = tree / 'boot/grub/mmix-qemu_virt'
    modules.mkdir(parents=True)
    for pattern in ('*.mod', '*.lst'):
        for source in (build / 'grub-core').glob(pattern):
            shutil.copyfile(source, modules / source.name)
    if marker is not None:
        (tree / 'boot/grub/grub.cfg').write_text(f'echo {marker}\nhalt\n')
    output = work / (name + '.ext4')
    with output.open('wb') as stream:
        stream.truncate(64 * 1024 * 1024)
    command(['mkfs.ext4', '-q', '-F', '-b', '4096', '-m', '0',
             '-O', '^orphan_file,^metadata_csum_seed', '-d', tree, output])
    return output


def disk(work, name, payloads):
    output = work / (name + '.img')
    with output.open('wb') as stream:
        stream.truncate((2 + 64 * len(payloads)) * 1024 * 1024)
    table = 'label: gpt\nunit: sectors\n'
    for index, (payload, kind) in enumerate(payloads):
        identity = uuid.uuid5(uuid.NAMESPACE_URL, name + ':' + str(index))
        table += f'start={2048 + 131072 * index},size=131072,type={kind},uuid={identity}\n'
    command(['sfdisk', '--no-reread', '--no-tell-kernel', output],
            input=table, text=True, stdout=subprocess.DEVNULL)
    for index, (payload, _) in enumerate(payloads):
        command(['dd', f'if={payload}', f'of={output}', 'bs=1M',
                 f'seek={1 + 64 * index}', 'conv=notrunc,sparse', 'status=none'])
    return output


def launch(args, name, disks, expected, *, fw_cfg=False, failure=False, cpus=1):
    work, build = args.work, args.build
    cmd = [str(args.qemu), '-M', 'virt,graphics=off', '-m', '512M', '-smp', str(cpus),
           '-display', 'none', '-serial', 'stdio', '-monitor', 'none',
           '-bios', str(args.firmware)]
    for index, (image, priority) in enumerate(disks):
        # Read-only backends are sufficient: neither firmware nor GRUB writes.
        cmd += ['-drive', f'if=none,id=d{index},file={image.name},format=raw,readonly=on',
                '-device', f'virtio-blk-device,drive=d{index},bootindex={priority}']
    if fw_cfg:
        cmd += ['-fw_cfg', f'name=opt/mmix/kernel,file={build}/grub-core/kernel.exec']
    (work / (name + '-command.json')).write_text(json.dumps(cmd, indent=2) + '\n')
    start = time.monotonic()
    process = subprocess.Popen(cmd, cwd=work, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    data = bytearray()
    try:
        while time.monotonic() - start < 60:
            if select.select([process.stdout], [], [], 1)[0]:
                block = os.read(process.stdout.fileno(), 65536)
                if not block:
                    break
                data.extend(block)
                if failure and expected.encode() in data:
                    break
    finally:
        if process.poll() is None:
            process.terminate()
        process.wait(timeout=10)
    (work / (name + '-serial.log')).write_bytes(data)
    assert expected.encode() in data, (name, bytes(data[-2000:]))
    if not failure:
        assert process.returncode == 0, (name, process.returncode)
    assert b'WRONG_DISK' not in data, (name, bytes(data[-2000:]))
    print(name + ': PASS', flush=True)
    return bytes(data)


def main(args):
    args.work.mkdir(parents=True, exist_ok=True)
    good = filesystem(args.work, args.build, 'good', 'BOOT_LOCATION_PASS')
    other = filesystem(args.work, args.build, 'other', 'WRONG_DISK')
    missing = filesystem(args.work, args.build, 'missing', None)
    esp = args.work / 'esp.fat'
    with esp.open('wb') as stream:
        stream.truncate(64 * 1024 * 1024)
    command(['mkfs.fat', '-F', '32', '-s', '1', esp], stdout=subprocess.DEVNULL)
    command(['mmd', '-i', esp, '::/MMIX', '::/MMIX/GRUB'])
    command(['mcopy', '-i', esp, args.build / 'grub-core/kernel.exec', '::/MMIX/GRUB/CORE.ELF'])
    first = disk(args.work, 'root-first', [(good, 'L'), (esp, 'U')])
    second = disk(args.work, 'esp-first', [(esp, 'U'), (good, 'L')])
    distractor = disk(args.work, 'other-disk', [(other, 'L'), (esp, 'U')])
    no_menu = disk(args.work, 'no-menu', [(esp, 'U'), (missing, 'L')])
    ambiguous = disk(args.work, 'ambiguous', [(esp, 'U'), (good, 'L'), (good, 'L')])
    launch(args, 'root-first', [(first, 1)], 'BOOT_LOCATION_PASS')
    launch(args, 'esp-first', [(second, 1)], 'BOOT_LOCATION_PASS')
    for cpus in (2, 4):
        launch(args, f'esp-first-{cpus}-cpus', [(second, 1)],
               'BOOT_LOCATION_PASS', cpus=cpus)
    # Select each transport in turn; one must map to hd1 rather than hd0.
    outputs = [launch(args, 'selected-second', [(distractor, 2), (second, 1)], 'BOOT_LOCATION_PASS'),
               launch(args, 'selected-first', [(second, 1), (distractor, 2)], 'BOOT_LOCATION_PASS')]
    assert any(b'(hd1,gpt2)' in output for output in outputs)
    launch(args, 'no-cross-disk-fallback', [(distractor, 2), (no_menu, 1)],
           'no boot configuration', failure=True)
    launch(args, 'ambiguous-menu', [(ambiguous, 1)],
           'multiple boot configurations', failure=True)
    launch(args, 'legacy', [(good, 1)], 'BOOT_LOCATION_PASS', fw_cfg=True)
    launch(args, 'fw-cfg-gpt', [(second, 1)], 'BOOT_LOCATION_PASS', fw_cfg=True)
    launch(args, 'fw-cfg-multiple-disks', [(second, 1), (distractor, 2)],
           'firmware bootpath is required', fw_cfg=True, failure=True)
    broken = args.work / 'broken.img'
    shutil.copyfile(second, broken)
    with broken.open('r+b') as stream:
        stream.seek(512)
        stream.write(b'BROKEN!!')
    launch(args, 'backup-gpt', [(broken, 1)], 'BOOT_LOCATION_PASS')
    with broken.open('r+b') as stream:
        stream.seek(-512, 2)
        stream.write(b'BROKEN!!')
    launch(args, 'both-gpt-invalid', [(broken, 1)],
           'no valid GPT header or partition table', fw_cfg=True, failure=True)



if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('qemu', 'firmware', 'build', 'work'):
        parser.add_argument('--' + option, type=lambda value: Path(value).resolve(), required=True)
    main(parser.parse_args())
