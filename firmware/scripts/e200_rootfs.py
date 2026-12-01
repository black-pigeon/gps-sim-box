"""Replace selected regular files while preserving Buildroot newc metadata."""
import gzip
import hashlib
import ipaddress
import re
import stat
from pathlib import Path

V2_ID = 'e200-gnss-shell-v2'
V4_ID = 'e200-gnss-digital-v4'
RELEASE = 'etc/e200-firmware-release'
PS = 'usr/bin/gnss-ps'


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _entries(data):
    start = 0
    seen = set()
    while start + 110 <= len(data):
        header = data[start:start+110]
        _require(header[:6] == b'070701', 'unexpected newc header')
        fields = [int(header[i:i+8], 16) for i in range(6, 110, 8)]
        namesize, size = fields[11], fields[6]
        name_end = start + 110 + namesize
        _require(0 < namesize <= len(data)-start-110 and data[name_end-1] == 0, 'invalid newc path')
        name = data[start+110:name_end-1].decode().removeprefix('./')
        _require(name not in seen and '\0' not in name, 'duplicate or invalid newc path')
        seen.add(name)
        payload = (name_end + 3) & ~3
        end = (payload + size + 3) & ~3
        _require(end <= len(data), 'truncated newc entry')
        if name == 'TRAILER!!!':
            _require(not size and not any(data[end:]), 'invalid newc trailer')
            return
        yield name, start, payload, end, fields
        start = end
    raise ValueError('missing newc trailer')


def _release(firmware, profile):
    return f'firmware={firmware}\nprofile={profile}\n'.encode()


def _inspect(data, firmware, profile):
    records = {entry[0]: entry[1:] for entry in _entries(data)}
    _require(RELEASE in records and PS in records, 'missing E200 release or PS program in rootfs')
    for name in (RELEASE, PS):
        fields = records[name][3]
        _require(stat.S_ISREG(fields[1]) and fields[4] == 1, f'{name} is not a standalone regular file')
    _require(records[PS][3][1] & 0o111, 'GNSS PS program is not executable')
    _, payload, _, fields = records[RELEASE]
    _require(data[payload:payload+fields[6]] == _release(firmware, profile), 'unexpected E200 rootfs profile or firmware')
    if profile == 'generic':
        _require(not any(n.startswith(('etc/e200-ssh/', 'root/.ssh/')) for n in records),
                 'per-board SSH material found in generic image')
    return records


def _replace_files(data, records, replacements):
    out = bytearray()
    last = 0
    for name in sorted(replacements, key=lambda key: records[key][0]):
        start, payload, end, _ = records[name]
        new = replacements[name]
        out.extend(data[last:start+54])
        out.extend(f'{len(new):08x}'.encode())
        out.extend(data[start+62:payload])
        out.extend(new)
        out.extend(b'\0' * (-len(out) % 4))
        last = end
    out.extend(data[last:])
    return gzip.compress(out, mtime=0)


def _network_updates(records, profile):
    board = Path(__file__).resolve().parents[1] / 'board/e200/buildroot'
    files = {'etc/network/interfaces': board / 'interfaces'}
    if profile == 'lab':
        files['etc/init.d/S50dropbear'] = board / 'S50dropbear'
    for name in files:
        _require(name in records, f'missing {name} in rootfs')
        fields = records[name][3]
        _require(stat.S_ISREG(fields[1]) and fields[4] == 1,
                 f'{name} is not a standalone regular file')
        if name.endswith('S50dropbear'):
            _require(fields[1] & 0o111, 'Dropbear init script is not executable')
    return {name: source.read_bytes() for name, source in files.items()}


def prepare_network_rootfs(base, profile):
    """Refresh current network defaults in a cached E200 image, preserving its programs and keys."""
    data = gzip.decompress(base)
    records = {entry[0]: entry[1:] for entry in _entries(data)}
    _require(RELEASE in records, 'missing E200 release in rootfs')
    _, payload, _, fields = records[RELEASE]
    marker = data[payload:payload+fields[6]]
    firmware = next((name for name in (V2_ID, V4_ID, V4_DMA_ID)
                     if marker == _release(name, profile)), None)
    _require(firmware is not None, 'unexpected E200 rootfs profile or firmware')
    records = _inspect(data, firmware, profile)
    return _replace_files(data, records, _network_updates(records, profile))


def prepare_v4_rootfs(base, ps, profile):
    data = gzip.decompress(base)
    records = _inspect(data, V2_ID, profile)
    replacements = {RELEASE: _release(V4_ID, profile), PS: ps}
    replacements.update(_network_updates(records, profile))
    return _replace_files(data, records, replacements)


def read_v4_ps(rootfs, profile):
    data = gzip.decompress(rootfs)
    _, payload, _, fields = _inspect(data, V4_ID, profile)[PS]
    return data[payload:payload+fields[6]]


def read_network_settings(rootfs, profile):
    data = gzip.decompress(rootfs)
    records = _inspect(data, V4_ID, profile)

    def content(name, executable=False, private=False):
        _require(name in records, f'missing {name} in rootfs')
        _, payload, _, fields = records[name]
        _require(stat.S_ISREG(fields[1]) and fields[4] == 1, f'{name} is not a standalone regular file')
        _require(not executable or fields[1] & 0o111, f'{name} is not executable')
        _require(not private or not fields[1] & 0o077, f'{name} is accessible to non-root users')
        return data[payload:payload+fields[6]]

    interfaces = content('etc/network/interfaces').decode()
    _require(re.search(r'^iface eth0 inet static$', interfaces, re.M), 'eth0 is not static')
    address = re.findall(r'^\s*address\s+(\S+)\s*$', interfaces, re.M)
    netmask = re.findall(r'^\s*netmask\s+(\S+)\s*$', interfaces, re.M)
    _require(len(address) == len(netmask) == 1, 'ambiguous eth0 static address/netmask')
    interface = ipaddress.IPv4Interface(f'{address[0]}/{netmask[0]}')
    gateway = re.findall(r'^\s*gateway\s+(\S+)\s*$', interfaces, re.M)
    _require(len(gateway) <= 1, 'ambiguous default gateway')
    result = {'interface': 'eth0', 'address': str(interface.ip), 'prefix_length': interface.network.prefixlen,
              'netmask': str(interface.network.netmask), 'gateway': gateway[0] if gateway else None}
    if profile == 'lab':
        service = content('etc/init.d/S50dropbear', executable=True)
        _require(f'-p {interface.ip}:22'.encode() in service, 'SSH listener does not match eth0 static address')
        _require(content('etc/e200-ssh/host_key', private=True), 'empty SSH host key')
        _require(content('root/.ssh/authorized_keys', private=True), 'empty SSH client public key')
        public = content('etc/e200-ssh/host_key.pub').decode().strip()
        _require(public.startswith('ssh-ed25519 ') and len(public.split()) == 2, 'invalid SSH host public key')
        result.update(ssh_port=22, ssh_host_public_key=public)
    return result


def verify_build_pair(manifest, xsa, bit, ps):
    expected = {}
    for line in manifest.read_text().splitlines():
        match = re.fullmatch(r'([a-f0-9]{64})  (.+)', line)
        _require(match is not None, 'invalid verified build checksum entry')
        name = Path(match[2]).name
        _require(name not in expected, f'duplicate verified build component: {name}')
        expected[name] = match[1]
    components = {'e200_gnss.xsa': xsa,'e200_gnss.bit': bit,'gnss-ps': ps}
    _require(expected.keys() == components.keys(), 'verified build must include XSA, bit and GNSS PS')
    for name, data in components.items():
        _require(hashlib.sha256(data).hexdigest() == expected[name], f'verified build mismatch: {name}')


V4_DMA_ID = 'e200-gnss-digital-v4-dma'
DMA_FILES = {'usr/lib/gnss_iq.ko': 0o644, 'usr/bin/gnss-iq-capture': 0o755,
             'usr/bin/gnss-ps-iq-diag': 0o755, 'etc/init.d/S46gnss-iq': 0o755}


def prepare_dma_rootfs(base, additions):
    """Append the capture module, utility and init hook to the generic archive."""
    data = gzip.decompress(prepare_network_rootfs(base, 'generic'))
    records = _inspect(data, V4_ID, 'generic')
    _require(set(additions) == set(DMA_FILES) and not (records.keys() & additions.keys()),
             'unexpected DMA rootfs entries')
    _require(all(name.rpartition('/')[0] in records for name in additions),
             'missing parent directory for DMA rootfs entry')
    start, payload, end, _ = records[RELEASE]
    marker = _release(V4_DMA_ID, 'generic')
    trailer = max(record[2] for record in records.values())
    out = bytearray(data[:start+54] + f'{len(marker):08x}'.encode() + data[start+62:payload] + marker)
    out.extend(b'\0' * (-len(out) % 4))
    out.extend(data[end:trailer])
    ino = max(record[3][0] for record in records.values())
    for name, content in additions.items():
        _require(bool(content), f'empty DMA rootfs file: {name}')
        ino += 1
        path = name.encode() + b'\0'
        fields = (ino, stat.S_IFREG | DMA_FILES[name], 0, 0, 1, 0, len(content), 0, 0, 0, 0, len(path), 0)
        out.extend(b'070701' + b''.join(f'{item:08x}'.encode() for item in fields) + path)
        out.extend(b'\0' * (-len(out) % 4))
        out.extend(content)
        out.extend(b'\0' * (-len(out) % 4))
    out.extend(data[trailer:])
    return gzip.compress(out, mtime=0)


def read_dma_rootfs(rootfs):
    data = gzip.decompress(rootfs)
    records = _inspect(data, V4_DMA_ID, 'generic')
    files = {}
    for name in (PS, *DMA_FILES):
        _require(name in records, f'missing {name} in DMA rootfs')
        _, payload, _, fields = records[name]
        if name in DMA_FILES:
            _require(fields[1] == stat.S_IFREG | DMA_FILES[name] and fields[4] == 1,
                     f'incorrect permissions or type for DMA rootfs entry {name}')
        files[name] = data[payload:payload+fields[6]]
    return files
