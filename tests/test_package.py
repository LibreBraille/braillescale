import importlib.util
from pathlib import Path
import unittest
import sys
import io
import json
import shutil
import tarfile
import tempfile

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE))
spec = importlib.util.spec_from_file_location('braillescale_package', BASE / 'package_app.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

class Menus(unittest.TestCase):
    def test_installer_uses_private_stat_on_firmware_without_stat(self):
        manifest = {'files': {}, 'model': '_APHQT40',
                    'original_root_menu_sha256': 'a' * 64,
                    'original_user_menu_sha256': None}
        script = module.installation_script(manifest)
        helper = '$stage/files' + module.ROOT + '/bin/bs-stat'
        self.assertIn('chmod 700 "' + helper + '"', script)
        self.assertIn('"' + helper + '" -c %u /mnt/user/.owner-apps', script)
        self.assertNotIn('$(stat ', script)
    def test_preserves_apps_and_other_models(self):
        original = b'''<version>0.60</version><products><product id="_APHQT40"><app id="com.humanware.podcasts" name="system info"/><app id="com.humanware.internet_radio" name="shell"/><app id="com.humanware.clock"/></product><product id="_HWBT20"><app id="com.humanware.clock"/></product></products>'''
        result = module.add_entry(original, '_APHQT40')
        self.assertEqual(result.count(b'name="braillescale"'), 1)
        self.assertIn(b'name="shell"', result)
        self.assertIn(b'name="system info"', result)
        self.assertLess(result.index(b'name="braillescale"'), result.index(b'id="com.humanware.clock"'))
        self.assertEqual(original.split(b'<product id="_HWBT20">')[1], result.split(b'<product id="_HWBT20">')[1])
    def test_refuses_occupied_slot_and_missing_model(self):
        original = b'<version>0.60</version><products><product id="_APHQT40"><app id="com.humanware.tunein_radio"/><app id="com.humanware.clock"/></product></products>'
        with self.assertRaises(ValueError): module.add_entry(original, '_APHQT40')
        with self.assertRaises(ValueError): module.add_entry(original, '_HWBT20')
    def test_rejects_unsafe_runtime_archive(self):
        self.assertTrue(module.safe_member('usr/lib/libc.so', ''))
        self.assertFalse(module.safe_member('../../etc/passwd', ''))
        self.assertFalse(module.safe_member('/etc/passwd', ''))
        self.assertFalse(module.safe_member('usr/lib/escape', '../../../../etc/passwd'))

    def test_complete_payload_uses_only_retained_inputs_and_built_artifacts(self):
        # Model the documented source-only checkout plus outputs from each build.
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            fixture = root / 'checkout'
            fixture.mkdir()
            for name in ['README.md', 'LICENSE', 'source/S65braillescale',
                         'source/braillescale.conf', 'source/service.sh',
                         'samba/launch.sh', 'samba/smb.conf.example',
                         'samba/SOURCE.json', 'network/SOURCE.json']:
                target = fixture / name
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(BASE / name, target)
            for name in ['network/licenses', 'samba/licenses']:
                shutil.copytree(BASE / name, fixture / name)
            built = ['bin/braillescale', 'bin/controller', 'samba/bin/bs-stat',
                     'bin/tailscaled', 'bin/tailscale', 'network/tailnet-default-deny',
                     'network/tailnet-default-deny.sha256']
            for name in built:
                target = fixture / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(('fixture artifact: ' + name + '\n').encode())
            runtime = root / 'samba-rootfs.tar.gz'
            with tarfile.open(runtime, 'w:gz') as archive:
                content = b'fixture runtime executable'
                item = tarfile.TarInfo('rootfs/usr/sbin/smbd')
                item.size = len(content)
                item.mode = 0o755
                archive.addfile(item, io.BytesIO(content))
            notices = fixture / 'samba/licenses/runtime'
            notices.mkdir()
            notice = b'Fixture copyright/license text, not a real runtime distribution notice.'
            (notices / 'fixture.txt').write_bytes(notice)
            packages = json.loads((fixture / 'samba/SOURCE.json').read_text())['packages']
            notice_manifest = {'packages': [dict(name=p['name'], version=p['version'],
                files=[dict(path='fixture.txt', sha256=module.sha(notice))]) for p in packages]}
            (notices / 'manifest.json').write_text(json.dumps(notice_manifest))
            menu = b'<version>0.60</version><product id="_APHQT40"><app id="com.humanware.clock"/></product>'
            original_base = module.BASE
            module.BASE = fixture
            try:
                manifest = module.build(menu, None, '_APHQT40', root / 'payload', runtime)
                saved = notices / 'manifest.saved'
                (notices / 'manifest.json').rename(saved)
                try:
                    with self.assertRaisesRegex(ValueError, 'notice'):
                        module.build(menu, None, '_APHQT40', root / 'missing-notices', runtime)
                finally:
                    saved.rename(notices / 'manifest.json')
            finally:
                module.BASE = original_base
            with tarfile.open(root / 'payload/payload.tar.gz') as archive:
                names = set(archive.getnames())
                for name in built[:5]:
                    destination = 'bin/bs-stat' if name == 'samba/bin/bs-stat' else name
                    member = 'files' + module.ROOT + '/' + destination
                    self.assertEqual(archive.extractfile(member).read(), (fixture / name).read_bytes())
                for name in ['network/SOURCE.json', 'LICENSE']:
                    self.assertEqual(archive.extractfile('files' + module.ROOT + '/' + name).read(),
                                     (fixture / name).read_bytes())
                self.assertEqual(archive.extractfile('files' + module.ROOT + '/licenses/samba/runtime/fixture.txt').read(), notice)
                self.assertNotIn('files' + module.ROOT + '/network/REPORT.md', names)
                self.assertNotIn('files' + module.ROOT + '/network/README.md', names)
                for name, metadata in manifest['files'].items():
                    self.assertEqual(module.sha(archive.extractfile('files' + name).read()), metadata['sha256'])
                self.assertEqual(archive.extractfile('samba-rootfs.tar.gz').read(), runtime.read_bytes())
                self.assertEqual(json.loads(archive.extractfile('manifest.json').read()), manifest)

if __name__ == '__main__': unittest.main()
