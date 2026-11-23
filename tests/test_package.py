import importlib.util
import io
from pathlib import Path
import shutil
import tarfile
import tempfile
import unittest

BASE = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('braillescale_package', BASE / 'package_app.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def members(data):
    """Map each gzip tar member's name, without the leading ./, to its bytes, or to its
    TarInfo if it is not a regular file."""
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        return {m.name[2:]: (archive.extractfile(m).read() if m.isfile() else m) for m in archive.getmembers()}


class Package(unittest.TestCase):
    def test_registration_matches_the_app(self):
        main = (BASE / 'source/main.c').read_text()
        self.assertIn(f'#define BS_ACTIVITY {module.ACTIVITY}', main)
        self.assertIn(f'#define BS_SERVICE "com.humanware.app.{module.SERVICE}"', main)
        conf = dict(line.split('=', 1) for line in module.CONF.decode().splitlines())
        self.assertEqual(conf['id'], str(module.ACTIVITY))
        self.assertEqual(conf['app_id'], f'org.bread.menutest.{module.ACTIVITY}')
        self.assertEqual(conf['service'], module.SERVICE)
        self.assertTrue(conf['exec'].startswith('/opt/bin/bread-app-run /opt/lib/braillescale/bin/braillescale'))

    def test_package_holds_the_built_artifacts(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            checkout = root / 'checkout'
            for name in ['README.md', 'LICENSE', 'network/SOURCE.json']:
                (checkout / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(BASE / name, checkout / name)
            shutil.copytree(BASE / 'network/licenses', checkout / 'network/licenses')
            built = ['bin/braillescale', 'bin/controller', 'bin/tailscaled', 'bin/tailscale',
                     'network/tailnet-default-deny', 'network/tailnet-default-deny.sha256']
            for name in built:
                (checkout / name).parent.mkdir(parents=True, exist_ok=True)
                (checkout / name).write_bytes(b'fixture ' + name.encode())
            original = module.BASE
            module.BASE = checkout
            try:
                first = module.build_ipk(root / 'one.ipk').read_bytes()
                second = module.build_ipk(root / 'two.ipk').read_bytes()
            finally:
                module.BASE = original
            self.assertEqual(first, second)
            outer = members(first)
            self.assertEqual(outer['debian-binary'], b'2.0\n')
            control = members(outer['control.tar.gz'])
            self.assertIn(b'Depends: bread-app-runtime (>= 0.3-2), bread-menuext (>= 0.2-1)\n',
                          control['control'])
            self.assertIn(b'--probe', control['postinst'])
            data = members(outer['data.tar.gz'])
            prefix = 'opt/lib/braillescale/'
            for name in built[:4]:
                self.assertEqual(data[prefix + 'bin/' + Path(name).name], (checkout / name).read_bytes())
            self.assertFalse([name for name in data if 'samba' in name])
            self.assertEqual(data['opt/etc/bread-menu/apps.d/braillescale.conf'], module.CONF)
            self.assertIn('opt/etc/init.d/S80braillescale', data)
            self.assertFalse([name for name in data if 'tailscaled.state' in name or name.endswith('.key')])


if __name__ == '__main__':
    unittest.main()
