"""Exercise provenance verification, including accidental vendor changes."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ManifestTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue((ROOT / 'tools/verify_sources.py').is_file(),
                        'source verifier is not implemented')
        spec = importlib.util.spec_from_file_location('verify_sources', ROOT / 'tools/verify_sources.py')
        self.mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.mod)

    def fixture(self, root):
        (root / 'vendor').mkdir()
        (root / 'vendor/a.c').write_bytes(b'original\n')
        return {'schema': 1, 'files': [{
            'path': 'vendor/a.c',
            'sha256': hashlib.sha256(b'original\n').hexdigest(),
        }]}

    def test_changed_vendor_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            manifest = self.fixture(root)
            self.assertEqual(self.mod.verify(root, manifest), [])
            (root / 'vendor/a.c').write_bytes(b'changed\n')
            self.assertTrue(self.mod.verify(root, manifest))

    def test_missing_file_and_path_escape_are_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            manifest = self.fixture(root)
            (root / 'vendor/a.c').unlink()
            self.assertTrue(self.mod.verify(root, manifest))
            manifest['files'][0]['path'] = '../outside'
            self.assertTrue(self.mod.verify(root, manifest))

    def test_symlink_outside_project_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            manifest = self.fixture(root)
            (root / 'vendor/a.c').unlink()
            (root / 'vendor/a.c').symlink_to('/etc/hosts')
            self.assertTrue(self.mod.verify(root, manifest))

    def test_real_manifest(self):
        manifest = json.loads((ROOT / 'reference/source-manifest.json').read_text())
        self.assertEqual(self.mod.verify(ROOT, manifest), [])


if __name__ == '__main__':
    unittest.main()
