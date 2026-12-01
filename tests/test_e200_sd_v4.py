import gzip
import hashlib
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'firmware/scripts'))
from e200_rootfs import prepare_v4_rootfs, verify_build_pair
import e200_rootfs


def newc(files):
    out = bytearray()
    for idx, (name, value, mode) in enumerate((*files, ('TRAILER!!!', b'', 0)), 1):
        name = name.encode() + b'\0'
        out.extend(b'070701' + ''.join(f'{n:08x}' for n in
            (idx, mode, 0, 0, 1, 0, len(value), 0, 0, 0, 0, len(name), 0)).encode())
        out.extend(name)
        out.extend(b'\0' * (-len(out) % 4))
        out.extend(value)
        out.extend(b'\0' * (-len(out) % 4))
    return gzip.compress(out, mtime=0)


OLD_NETWORK = b'auto eth0\niface eth0 inet static\n    address 192.168.1.10\n    netmask 255.255.255.0\n'
NEW_NETWORK = b'auto lo\niface lo inet loopback\n\nauto eth0\niface eth0 inet static\n    address 192.168.3.122\n    netmask 255.255.255.0\n'


class E200V4Image(unittest.TestCase):
    def test_only_intended_entries_replaced(self):
        files = [('etc/e200-firmware-release', b'firmware=e200-gnss-shell-v2\nprofile=generic\n', 0o100644),
                 ('usr/bin/gnss-ps', b'old', 0o100755), ('other', b'odd length', 0o100600),
                 ('etc/network/interfaces', OLD_NETWORK, 0o100644)]
        updated = prepare_v4_rootfs(newc(files), b'new binary', 'generic')
        files[0] = ('etc/e200-firmware-release', b'firmware=e200-gnss-digital-v4\nprofile=generic\n', 0o100644)
        files[1] = ('usr/bin/gnss-ps', b'new binary', 0o100755)
        files[3] = ('etc/network/interfaces', NEW_NETWORK, 0o100644)
        self.assertEqual(gzip.decompress(updated), gzip.decompress(newc(files)))
        self.assertEqual(updated, prepare_v4_rootfs(newc([
            ('etc/e200-firmware-release', b'firmware=e200-gnss-shell-v2\nprofile=generic\n', 0o100644),
            ('usr/bin/gnss-ps', b'old', 0o100755), ('other', b'odd length', 0o100600),
                 ('etc/network/interfaces', OLD_NETWORK, 0o100644)]), b'new binary', 'generic'))

    def test_reject_wrong_profile_or_linked_program(self):
        base = [('etc/e200-firmware-release', b'firmware=e200-gnss-shell-v2\nprofile=lab\n', 0o100644),
                ('usr/bin/gnss-ps', b'old', 0o100755)]
        with self.assertRaisesRegex(ValueError, 'profile'):
            prepare_v4_rootfs(newc(base), b'new', 'generic')
        base[1] = ('usr/bin/gnss-ps', b'elsewhere', 0o120777)
        with self.assertRaisesRegex(ValueError, 'regular file'):
            prepare_v4_rootfs(newc(base), b'new', 'lab')

    def test_build_pair_rejects_ps_from_other_build(self):
        with tempfile.TemporaryDirectory() as temp:
            manifest = Path(temp)/'sha256'
            xsa, bit, ps = b'new xsa', b'new bit', b'new ps'
            entries = [('build/path/e200_gnss.xsa', xsa), ('build/path/e200_gnss.bit', bit), ('build/path/gnss-ps', ps)]
            manifest.write_text(''.join(f'{hashlib.sha256(b).hexdigest()}  {name}\n' for name,b in entries))
            verify_build_pair(manifest, xsa, bit, ps)
            with self.assertRaisesRegex(ValueError, 'gnss-ps'):
                verify_build_pair(manifest, xsa, bit, b'old ps')


class E200NetworkImage(unittest.TestCase):
    def test_lab_refresh_preserves_release_ps_keys_and_other_entries(self):
        source = [('etc/e200-firmware-release', b'firmware=e200-gnss-digital-v4\nprofile=lab\n', 0o100644),
                  ('usr/bin/gnss-ps', b'keep program', 0o100755),
                  ('etc/network/interfaces', OLD_NETWORK, 0o100644),
                  ('etc/init.d/S50dropbear', b'old listener 192.168.1.10', 0o100755),
                  ('etc/e200-ssh/host_key', b'keep host key', 0o100600),
                  ('root/.ssh/authorized_keys', b'keep client key', 0o100600)]
        updated = e200_rootfs.prepare_network_rootfs(newc(source), 'lab')
        expected = list(source)
        expected[2] = ('etc/network/interfaces', NEW_NETWORK, 0o100644)
        script = (Path(__file__).resolve().parents[1] / 'firmware/board/e200/buildroot/S50dropbear').read_bytes()
        self.assertIn(b'192.168.3.122:22', script)
        expected[3] = ('etc/init.d/S50dropbear', script, 0o100755)
        self.assertEqual(gzip.decompress(updated), gzip.decompress(newc(expected)))
        self.assertEqual(updated, e200_rootfs.prepare_network_rootfs(updated, 'lab'))

    def test_refresh_rejects_missing_or_linked_network_and_missing_lab_listener(self):
        source = [('etc/e200-firmware-release', b'firmware=e200-gnss-digital-v4\nprofile=lab\n', 0o100644),
                  ('usr/bin/gnss-ps', b'keep', 0o100755)]
        for network in ([], [('etc/network/interfaces', OLD_NETWORK, 0o120777)],
                        [('etc/network/interfaces', OLD_NETWORK, 0o100644)]):
            with self.subTest(network=network), self.assertRaises(ValueError):
                e200_rootfs.prepare_network_rootfs(newc(source + network), 'lab')

    def test_network_manifest_checks_listener_matches_the_persisted_address(self):
        board = Path(__file__).resolve().parents[1] / 'firmware/board/e200/buildroot'
        service = (board / 'S50dropbear').read_bytes()
        files = [('etc/e200-firmware-release', b'firmware=e200-gnss-digital-v4\nprofile=lab\n', 0o100644),
                 ('usr/bin/gnss-ps', b'keep', 0o100755),
                 ('etc/network/interfaces', NEW_NETWORK, 0o100644),
                 ('etc/init.d/S50dropbear', service, 0o100755),
                 ('etc/e200-ssh/host_key', b'private', 0o100600),
                 ('root/.ssh/authorized_keys', b'client public', 0o100600),
                 ('etc/e200-ssh/host_key.pub', b'ssh-ed25519 publickey\n', 0o100644)]
        settings = e200_rootfs.read_network_settings(newc(files), 'lab')
        self.assertEqual(settings['address'], '192.168.3.122')
        self.assertEqual(settings['prefix_length'], 24)
        self.assertEqual(settings['ssh_port'], 22)
        self.assertIsNone(settings['gateway'])
        files[3] = ('etc/init.d/S50dropbear', service.replace(b'192.168.3.122', b'192.168.1.10'), 0o100755)
        with self.assertRaisesRegex(ValueError, 'SSH listener'):
            e200_rootfs.read_network_settings(newc(files), 'lab')
