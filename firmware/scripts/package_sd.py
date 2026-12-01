#!/usr/bin/env python3
"""Check the hardware handoff and package E200 GNSS SD boot files."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile
import tempfile
import xml.etree.ElementTree as ET
from zipfile import BadZipFile, ZipFile

from e200_rootfs import (PS, V2_ID, V4_ID, V4_DMA_ID, prepare_dma_rootfs,
                         prepare_v4_rootfs, read_dma_rootfs, read_v4_ps, read_network_settings, verify_build_pair)

BIT_NAME = 'e200_gnss.bit'
FORMAT = 'e200-gnss-shell-sd-v1'
FORMAT_V4 = 'e200-gnss-digital-v4-sd-v1'
FORMAT_V4_LAB = 'e200-gnss-digital-v4-lab-sd-v1'
FORMAT_V4_DMA = 'e200-gnss-digital-v4-dma-sd-v1'
BOOT_NAMES = ('BOOT.BIN', BIT_NAME, 'uEnv.txt', 'zImage', 'devicetree.dtb', 'rootfs.cpio.gz')
ID_REG = (0x43C10000, 0x10000)
RADIO_REG = (0x43C00000, 0x10000)
MAILBOX_REGS = {'gnss_mailbox_tx': (0x43C20000, 0x10000),
                'gnss_mailbox_rx': (0x43C30000, 0x10000)}
SOURCE_LOCK = Path(__file__).resolve().parent.parent / 'sources.lock.json'


def require(condition, error):
    if not condition:
        raise ValueError(error)


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def inspect_xsa(path):
    with ZipFile(path) as xsa:
        members = xsa.namelist()
        require([name for name in members if name.endswith('.bit')] == [BIT_NAME],
                f'XSA must contain exactly {BIT_NAME}')
        require(members.count('system.hwh') == 1, 'XSA must contain one system.hwh')
        root = ET.fromstring(xsa.read('system.hwh'))
        soc = root.find('SYSTEMINFO')
        require(soc is not None and (soc.get('DEVICE'), soc.get('PACKAGE'), soc.get('SPEEDGRADE')) ==
                ('7z020', 'clg400', '-2'), 'XSA part does not match E200')
        instances = {m.get('INSTANCE'): m for m in root.findall('./MODULES/MODULE')}
        for name, kind in {'axi_ad9361_0': 'axi_ad9361', 'gnss_id': 'axi_gpio',
                           'gmii_to_rgmii_0': 'gmii_to_rgmii',
                           'processing_system7_0': 'processing_system7',
                           **dict.fromkeys(MAILBOX_REGS, 'axi_gpio')}.items():
            require(name in instances and instances[name].get('MODTYPE') == kind,
                    f'XSA does not contain {name} ({kind})')
        require(all(not name.startswith(('fpv_', 'spectrum_')) for name in instances),
                'FPV application IP found in XSA')
        regs = {r.get('INSTANCE'): (int(r.get('BASEVALUE'), 0), int(r.get('HIGHVALUE'), 0))
                for r in instances['processing_system7_0'].iter('MEMRANGE')}
        for name, (base, span) in {'gnss_id': ID_REG, 'axi_ad9361_0': RADIO_REG, **MAILBOX_REGS}.items():
            require(regs.get(name) == (base, base + span - 1), f'wrong XSA range for {name}')
        bit = xsa.read(BIT_NAME)
        require(len(bit) > 1024 and bytes.fromhex('aa995566') in bit[:4096],
                'invalid Xilinx bitstream header')
        return bit


def write_bit(xsa_path, target):
    bit = inspect_xsa(xsa_path)
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as temporary:
        temporary.write(bit)
        temp_path = Path(temporary.name)
    temp_path.replace(target)


def fdtget(dtb, node, prop, kind='s'):
    return subprocess.check_output(['fdtget', '-t', kind, dtb, node, prop], text=True).strip()


def validate_payload(boot, firmware_id=V2_ID):
    for name in BOOT_NAMES:
        require((boot / name).is_file() and (boot / name).stat().st_size, f'missing or empty: {name}')
    conf = dict(line.split('=', 1) for line in (boot / 'uEnv.txt').read_text().splitlines() if line)
    require(conf.get('firmware_id') == firmware_id, 'incorrect boot firmware ID')
    require('uio_pdrv_genirq.of_id=gnss-mailbox-uio' in conf.get('bootargs', '').split(),
            'missing mailbox UIO binding in boot arguments')
    spans = []
    for key, name in [('bitstream', BIT_NAME), ('kernel', 'zImage'),
                      ('devicetree', 'devicetree.dtb'), ('ramdisk', 'rootfs.cpio.gz')]:
        require(conf.get(f'{key}_image') == name, f'invalid {key} filename in uEnv.txt')
        start = int(conf[f'{key}_load_address'], 0)
        stop = start + (boot / name).stat().st_size
        require(0 <= start < stop <= 0x10000000 and start % 4 == 0,
                f'{key} exceeds E200 boot RAM window')
        spans.append((start, stop, name))
    spans.sort()
    for (_, end, low), (start, _, high) in zip(spans, spans[1:]):
        require(end <= start, f'{low} and {high} load ranges overlap')

    with (boot / 'BOOT.BIN').open('rb') as stream:
        stream.seek(0x20)
        require(stream.read(8) == struct.pack('<II', 0xAA995566, 0x584C4E58), 'invalid Zynq boot header')
    with (boot / 'zImage').open('rb') as stream:
        stream.seek(0x24)
        require(stream.read(4) == struct.pack('<I', 0x016F2818), 'invalid ARM zImage header')
    with gzip.open(boot / 'rootfs.cpio.gz', 'rb') as stream:
        require(stream.read(6) == b'070701', 'rootfs is not a newc cpio archive')
        while stream.read(1024 * 1024):
            pass  # Read through gzip CRC/footer.

    dtb = boot / 'devicetree.dtb'
    gnss = fdtget(dtb, '/__symbols__', 'gnss_id')
    radio = fdtget(dtb, '/__symbols__', 'axi_ad9361_0')
    for node, addr in [(gnss, ID_REG), (radio, RADIO_REG)]:
        actual = tuple(int(x, 16) for x in fdtget(dtb, node, 'reg', 'x').split())
        require(actual == addr, f'wrong DT range for {node}')
    require(fdtget(dtb, gnss, 'xlnx,gpio-width', 'u') == '32', 'DT shell ID has wrong width')
    require(fdtget(dtb, gnss, 'gpio-line-names') == 'gnss-shell-id', 'DT shell ID line is missing')
    require(fdtget(dtb, radio, 'status') == 'disabled', 'RF driver must remain disabled in shell DT')
    for name, addr in MAILBOX_REGS.items():
        node = fdtget(dtb, '/__symbols__', name)
        actual = tuple(int(x, 16) for x in fdtget(dtb, node, 'reg', 'x').split())
        require(actual == addr, f'wrong DT range for {node}')
        require(fdtget(dtb, node, 'compatible') == 'gnss-mailbox-uio' and
                fdtget(dtb, node, 'linux,uio-name') == name.replace('_', '-'),
                f'wrong UIO binding for {node}')


def verify(output):
    info = json.loads((output / 'manifest.json').read_text())
    ids = {FORMAT: V2_ID, FORMAT_V4: V4_ID, FORMAT_V4_LAB: V4_ID, FORMAT_V4_DMA: V4_DMA_ID}
    require(info['format'] in ids, 'wrong SD bundle format')
    require(set(info['files']) == set(BOOT_NAMES), 'wrong SD file manifest')
    for name, expected in info['files'].items():
        require(sha256(output / name) == expected, f'checksum mismatch: {name}')
    checksums = (output / 'SHA256SUMS').read_text().splitlines()
    require(len(checksums) == len(BOOT_NAMES) and set(checksums) == {
        f'{value}  {name}' for name, value in info['files'].items()}, 'SD checksum list does not match manifest')
    validate_payload(output, ids[info['format']])
    if info['format'] in (FORMAT_V4, FORMAT_V4_LAB):
        profile = 'lab' if info['format'] == FORMAT_V4_LAB else 'generic'
        require(info['profile'] == profile and info['pl_abi'] == '0xA3', 'wrong v4 board profile or ABI')
        ps = read_v4_ps((output / 'rootfs.cpio.gz').read_bytes(), info['profile'])
        require(hashlib.sha256(ps).hexdigest() == info['ps_sha256'], 'PS program inside v4 rootfs does not match manifest')
    if info['format'] == FORMAT_V4_LAB:
        require(read_network_settings((output / 'rootfs.cpio.gz').read_bytes(), 'lab') == info['network'],
                'lab rootfs network/SSH settings differ from manifest')
    if info['format'] == FORMAT_V4_DMA:
        require(info['profile'] == 'generic' and info['pl_abi'] == '0xA3', 'wrong DMA board profile or ABI')
        validate_dma_dt(output / 'devicetree.dtb')
        files = read_dma_rootfs((output / 'rootfs.cpio.gz').read_bytes())
        require({name: hashlib.sha256(data).hexdigest() for name, data in files.items()} == info['dma_rootfs'],
                'DMA programs inside rootfs do not match manifest')
        require(info['dma_rootfs'][PS] == info['ps_sha256'], 'DMA image replaced the v4 PS program')
    print(f'E200 GNSS bundle verified: {output}')
    return info


def package(out, inputs, xsa, uenv, rootfs):
    files = {
        'BOOT.BIN': inputs / 'BOOT.BIN', BIT_NAME: inputs / BIT_NAME, 'uEnv.txt': uenv,
        'zImage': inputs / 'linux/arch/arm/boot/zImage',
        'devicetree.dtb': inputs / 'devicetree.dtb',
        'rootfs.cpio.gz': rootfs,
    }
    require(files[BIT_NAME].read_bytes() == inspect_xsa(xsa), 'SD bitstream differs from XSA')
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.e200-gnss-', dir=out.parent) as staging:
        stage = Path(staging)
        for name, original in files.items():
            shutil.copyfile(original, stage / name)
        lock = json.loads(SOURCE_LOCK.read_text())
        info = {'format': FORMAT, 'xsa_sha256': sha256(xsa),
                'sources': {k: v['commit'] for k, v in lock['components'].items()},
                'files': {name: sha256(stage / name) for name in BOOT_NAMES}}
        (stage / 'manifest.json').write_text(json.dumps(info, indent=2, sort_keys=True) + '\n')
        (stage / 'SHA256SUMS').write_text(''.join(f'{value}  {name}\n' for name, value in info['files'].items()))
        verify(stage)
        archive = out.parent / f'{out.name}-bootfiles.tar.gz'
        tar_temp = stage / archive.name
        with tarfile.open(tar_temp, 'w:gz') as tar:
            for name in (*BOOT_NAMES, 'manifest.json', 'SHA256SUMS'):
                tar.add(stage / name, arcname=name)
        out.mkdir(exist_ok=True)
        for name in (*BOOT_NAMES, 'SHA256SUMS', 'manifest.json'):
            (stage / name).replace(out / name)
        tar_temp.replace(archive)
        print(f'Wrote {archive}')
    verify(out)


def package_v4(out, base, xsa_path, ps_path, build_checksums):
    baseline = verify(base)
    require(baseline['format'] == FORMAT, 'v4 packaging needs a verified v2 base bundle')
    require(out.resolve() != base.resolve(), 'output must not replace the v2 bundle')
    xsa, ps = xsa_path.read_bytes(), ps_path.read_bytes()
    bit = inspect_xsa(xsa_path)
    require(ps[:6] == b'\x7fELF\x01\x01' and ps[18:20] == b'\x28\x00', 'expected an ARM ELF32 PS program')
    verify_build_pair(build_checksums, xsa, bit, ps)
    env = (base / 'uEnv.txt').read_text().replace(f'firmware_id={V2_ID}\n', f'firmware_id={V4_ID}\n', 1)
    rootfs = prepare_v4_rootfs((base / 'rootfs.cpio.gz').read_bytes(), ps, 'generic')
    names = (*BOOT_NAMES, 'manifest.json', 'SHA256SUMS')
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.e200-v4-', dir=out.parent) as staging:
        stage = Path(staging)
        for name in ('BOOT.BIN', 'zImage', 'devicetree.dtb'):
            shutil.copyfile(base / name, stage / name)
        (stage / BIT_NAME).write_bytes(bit)
        (stage / 'rootfs.cpio.gz').write_bytes(rootfs)
        (stage / 'uEnv.txt').write_text(env)
        files = {name: sha256(stage / name) for name in BOOT_NAMES}
        info = dict(baseline, format=FORMAT_V4, profile='generic', pl_abi='0xA3', files=files,
                    xsa_sha256=hashlib.sha256(xsa).hexdigest(), ps_sha256=hashlib.sha256(ps).hexdigest(),
                    baseline_xsa_sha256=baseline['xsa_sha256'])
        (stage / 'manifest.json').write_text(json.dumps(info, indent=2, sort_keys=True)+'\n')
        (stage / 'SHA256SUMS').write_text(''.join(f'{value}  {name}\n' for name, value in files.items()))
        verify(stage)
        archive = out.parent / f'{out.name}-bootfiles.tar.gz'
        archive_stage = stage / archive.name
        with archive_stage.open('wb') as f, gzip.GzipFile(filename='', fileobj=f, mode='wb', mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode='w') as tar:
                for name in names:
                    entry = tar.gettarinfo(str(stage / name), arcname=name)
                    entry.uid = entry.gid = entry.mtime = 0
                    entry.uname = entry.gname = ''
                    entry.mode = 0o644
                    with (stage / name).open('rb') as content:
                        tar.addfile(entry, content)
        out.mkdir(exist_ok=True)
        for name in names:
            (stage / name).replace(out / name)
        archive_stage.replace(archive)
        print(f'Wrote {archive}')
    verify(out)


def package_v4_lab(out, base, lab_base):
    """Keep the verified digital v4 PL/PS pair and provision this board's lab rootfs."""
    baseline, lab = verify(base), verify(lab_base)
    require(baseline['format'] == FORMAT_V4 and lab['format'] == FORMAT,
            'lab v4 packaging needs verified generic v4 and lab v2 base bundles')
    require(out.resolve() not in (base.resolve(), lab_base.resolve()), 'output must not replace a source bundle')
    require(baseline['sources'] == lab['sources'] and
            baseline['baseline_xsa_sha256'] == lab['xsa_sha256'], 'lab and generic build lineages differ')
    for name in ('zImage', 'devicetree.dtb'):
        require(sha256(base / name) == sha256(lab_base / name), f'lab base differs in {name}')
    ps = read_v4_ps((base / 'rootfs.cpio.gz').read_bytes(), 'generic')
    rootfs = prepare_v4_rootfs((lab_base / 'rootfs.cpio.gz').read_bytes(), ps, 'lab')
    network = read_network_settings(rootfs, 'lab')
    names = (*BOOT_NAMES, 'manifest.json', 'SHA256SUMS', 'known_hosts')
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.e200-v4-lab-', dir=out.parent) as temporary:
        stage = Path(temporary)
        for name in BOOT_NAMES:
            if name != 'rootfs.cpio.gz':
                shutil.copyfile(base / name, stage / name)
        (stage / 'rootfs.cpio.gz').write_bytes(rootfs)
        files = {name: sha256(stage / name) for name in BOOT_NAMES}
        info = dict(baseline, format=FORMAT_V4_LAB, profile='lab', files=files, network=network,
                    generic_v4_manifest_sha256=sha256(base / 'manifest.json'),
                    lab_base_rootfs_sha256=sha256(lab_base / 'rootfs.cpio.gz'))
        (stage / 'manifest.json').write_text(json.dumps(info, indent=2, sort_keys=True)+'\n')
        (stage / 'SHA256SUMS').write_text(''.join(f'{value}  {name}\n' for name, value in files.items()))
        (stage / 'known_hosts').write_text(f"{network['address']} {network['ssh_host_public_key']}\n")
        verify(stage)
        archive = out.parent / f'{out.name}-bootfiles.tar.gz'
        archive_stage = stage / archive.name
        with archive_stage.open('wb') as f, gzip.GzipFile(filename='', fileobj=f, mode='wb', mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode='w') as tar:
                for name in names:
                    entry = tar.gettarinfo(str(stage / name), arcname=name)
                    entry.uid = entry.gid = entry.mtime = 0
                    entry.uname = entry.gname = ''
                    entry.mode = 0o644
                    with (stage / name).open('rb') as content:
                        tar.addfile(entry, content)
        out.mkdir(exist_ok=True, mode=0o700)
        out.chmod(0o700)
        for name in names:
            (stage / name).replace(out / name)
            (out / name).chmod(0o600)
        archive_stage.chmod(0o600)
        archive_stage.replace(archive)
        print(f'Wrote {archive}')
    verify(out)


def validate_dma_dt(dtb):
    dma = fdtget(dtb, '/__symbols__', 'iq_dma')
    ctrl = fdtget(dtb, '/__symbols__', 'iq_ctrl')
    rx = f'{dma}/dma-channel'
    require(fdtget(dtb, dma, 'compatible') == 'xlnx,axi-dma-1.00.a' and
            fdtget(dtb, rx, 'compatible') == 'xlnx,axi-dma-s2mm-channel' and
            fdtget(dtb, ctrl, 'compatible') == 'black-pigeon,e200-gnss-iq-v1', 'wrong IQ DMA binding')
    require(fdtget(dtb, dma, 'reg', 'x') == '40430000 10000' and
            fdtget(dtb, ctrl, 'reg', 'x') == '43c40000 10000 43c50000 10000', 'wrong IQ MMIO mapping')
    require(fdtget(dtb, rx, 'interrupts', 'x') == '0 1d 4' and
            fdtget(dtb, rx, 'xlnx,datawidth', 'u') == '32' and
            fdtget(dtb, dma, 'xlnx,sg-length-width', 'u') == '23', 'wrong IQ DMA hardware contract')
    require(fdtget(dtb, ctrl, 'dmas', 'x') == f"{fdtget(dtb, dma, 'phandle', 'x')} 1" and
            fdtget(dtb, ctrl, 'dma-names') == 'rx', 'wrong capture DMA channel reference')


def validate_dma_xsa(path):
    bit = inspect_xsa(path)
    with ZipFile(path) as xsa:
        root = ET.fromstring(xsa.read('system.hwh'))
    instances = {m.get('INSTANCE'): m for m in root.findall('./MODULES/MODULE')}
    for cell, kind in {'iq_ctrl': 'axi_gpio', 'iq_meta': 'axi_gpio', 'iq_dma': 'axi_dma',
                       'iq_tap': 'gnss_iq_capture'}.items():
        require(cell in instances and instances[cell].get('MODTYPE') == kind, f'wrong XSA IQ module: {cell}')
    ps = instances['processing_system7_0']
    regs = {r.get('INSTANCE'): (int(r.get('BASEVALUE'), 0), int(r.get('HIGHVALUE'), 0))
            for r in ps.iter('MEMRANGE')}
    for cell, address in {'iq_dma': 0x40430000, 'iq_ctrl': 0x43c40000, 'iq_meta': 0x43c50000}.items():
        require(regs.get(cell) == (address, address+0xffff), f'wrong XSA IQ address: {cell}')
    for mod, values in [(ps, {'PCW_USE_S_AXI_HP0': '1', 'PCW_IRQ_F2P_INTR': '1'}),
                        (instances['iq_dma'], {'C_INCLUDE_SG': '0', 'C_INCLUDE_MM2S': '0', 'C_INCLUDE_S2MM': '1',
                                               'C_SG_LENGTH_WIDTH': '23', 'C_S_AXIS_S2MM_TDATA_WIDTH': '32'})]:
        params = {p.get('NAME'): p.get('VALUE') for p in mod.iter('PARAMETER')}
        require(all(params.get(k) == v for k, v in values.items()), 'wrong IQ DMA XSA settings')
    return bit


def package_v4_dma(out, base, xsa, dtbo, module, cli, trace, init, kernel):
    baseline = verify(base)
    require(baseline['format'] == FORMAT_V4, 'DMA packaging needs a verified generic v4 bundle')
    require(out.resolve() != base.resolve(), 'DMA bundle must not replace the v4 bundle')
    require(sha256(kernel) == baseline['files']['zImage'], 'capture module build kernel differs from base v4')
    bit = validate_dma_xsa(xsa)
    additions = {'usr/lib/gnss_iq.ko': module.read_bytes(), 'usr/bin/gnss-iq-capture': cli.read_bytes(),
                 'usr/bin/gnss-ps-iq-diag': trace.read_bytes(), 'etc/init.d/S46gnss-iq': init.read_bytes()}
    for name in ('usr/lib/gnss_iq.ko', 'usr/bin/gnss-iq-capture', 'usr/bin/gnss-ps-iq-diag'):
        elf = additions[name]
        require(elf[:6] == b'\x7fELF\x01\x01' and elf[18:20] == b'\x28\x00', f'not ARM ELF32: {name}')
    rootfs = prepare_dma_rootfs((base / 'rootfs.cpio.gz').read_bytes(), additions)
    env = (base / 'uEnv.txt').read_text().replace(f'firmware_id={V4_ID}\n', f'firmware_id={V4_DMA_ID}\n', 1)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.e200-v4-dma-', dir=out.parent) as work:
        stage = Path(work)
        for name in ('BOOT.BIN', 'zImage'):
            shutil.copyfile(base / name, stage / name)
        (stage / BIT_NAME).write_bytes(bit)
        (stage / 'rootfs.cpio.gz').write_bytes(rootfs)
        (stage / 'uEnv.txt').write_text(env)
        subprocess.run(['fdtoverlay', '-i', base / 'devicetree.dtb', '-o', stage / 'devicetree.dtb', dtbo], check=True)
        files = {name: sha256(stage / name) for name in BOOT_NAMES}
        inner = {name: hashlib.sha256(data).hexdigest() for name, data in read_dma_rootfs(rootfs).items()}
        info = dict(baseline, format=FORMAT_V4_DMA, files=files, dma_rootfs=inner,
                    xsa_sha256=sha256(xsa), v4_xsa_sha256=baseline['xsa_sha256'])
        (stage / 'manifest.json').write_text(json.dumps(info, indent=2, sort_keys=True)+'\n')
        (stage / 'SHA256SUMS').write_text(''.join(f'{value}  {name}\n' for name, value in files.items()))
        verify(stage)
        out.mkdir(exist_ok=True)
        for name in (*BOOT_NAMES, 'manifest.json', 'SHA256SUMS'):
            (stage / name).replace(out / name)
    verify(out)


def disk_image(boot, output):
    """Create an MBR disk file and round-trip every file through FAT32."""
    verify(boot)
    start_sector = 2048
    volume_sectors = 129024  # 64 MiB disk, 1 MiB reserved before the FAT32 partition.
    sector_size = 512
    with tempfile.TemporaryDirectory(prefix='.sd-image-', dir=output.parent) as staging:
        work = Path(staging)
        disk = work / 'sd.img'
        with disk.open('wb') as stream:
            stream.truncate((start_sector + volume_sectors) * sector_size)
        layout = f'label: dos\nunit: sectors\n\nstart={start_sector}, size={volume_sectors}, type=c, bootable\n'
        subprocess.run(['sfdisk', '--no-tell-kernel', '--no-reread', disk],
                       input=layout, text=True, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(['mkfs.fat', '-F', '32', '-n', 'E200GNSS', '--offset', str(start_sector),
                        disk, str(volume_sectors // 2)], check=True)
        volume = f'{disk}@@{start_sector * sector_size}'
        names = (*BOOT_NAMES, 'manifest.json', 'SHA256SUMS')
        subprocess.run(['mcopy', '-i', volume, *(boot / name for name in names), '::'], check=True)
        for name in names:
            subprocess.run(['mcopy', '-i', volume, f'::{name}', work / name], check=True)
            require(sha256(boot / name) == sha256(work / name), f'FAT32 readback mismatch: {name}')
        digest = sha256(disk)
        checksum = work / 'image.sha256'
        checksum.write_text(f'{digest}  {output.name}\n')
        disk.replace(output)
        checksum.replace(output.with_suffix(output.suffix + '.sha256'))
        print(f'E200 SD image verified and written: {output}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    extract = commands.add_parser('extract-bit')
    extract.add_argument('xsa', type=Path)
    extract.add_argument('output', type=Path)
    bundle = commands.add_parser('package')
    for key in ['xsa', 'inputs', 'uenv', 'rootfs', 'output']:
        bundle.add_argument(f'--{key}', type=Path, required=True)
    v4 = commands.add_parser('package-v4')
    for key in ['base', 'xsa', 'ps', 'build-checksums', 'output']:
        v4.add_argument(f'--{key}', type=Path, required=True)
    lab = commands.add_parser('package-v4-lab')
    for key in ('base', 'lab-base', 'output'):
        lab.add_argument(f'--{key}', type=Path, required=True)
    dma = commands.add_parser('package-v4-dma')
    for key in ('base', 'xsa', 'dtbo', 'module', 'cli', 'trace', 'init', 'kernel', 'output'):
        dma.add_argument(f'--{key}', type=Path, required=True)
    image = commands.add_parser('image')
    image.add_argument('boot', type=Path)
    image.add_argument('output', type=Path)
    check = commands.add_parser('verify')
    check.add_argument('output', type=Path)
    args = parser.parse_args()
    try:
        if args.action == 'extract-bit':
            write_bit(args.xsa, args.output)
        elif args.action == 'package':
            package(args.output, args.inputs, args.xsa, args.uenv, args.rootfs)
        elif args.action == 'package-v4':
            package_v4(args.output, args.base, args.xsa, args.ps, args.build_checksums)
        elif args.action == 'package-v4-lab':
            package_v4_lab(args.output, args.base, args.lab_base)
        elif args.action == 'package-v4-dma':
            package_v4_dma(args.output, args.base, args.xsa, args.dtbo, args.module, args.cli, args.trace, args.init, args.kernel)
        elif args.action == 'image':
            disk_image(args.boot, args.output)
        else:
            verify(args.output)
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError, ET.ParseError, BadZipFile) as exc:
        parser.exit(1, f'SD validation failed: {exc}\n')


if __name__ == '__main__':
    main()
