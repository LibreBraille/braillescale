"""Check that a nested notice in the main module (the Cobra fork) is collected."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

BASE = Path(__file__).resolve().parents[1]

class NetworkNotices(unittest.TestCase):
    def test_linked_main_module_fork_retains_its_own_notice(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copyfile(BASE / 'network/collect-licenses.py', root / 'collect-licenses.py')
            (root / 'go-build-info.txt').write_text('')
            (root / 'dependency-packages.txt').write_text('tailscale.com/tempfork/spf13/cobra\n')
            fork = root / 'tailscale-1.104.2/tempfork/spf13/cobra'
            fork.mkdir(parents=True)
            retained = BASE / 'network/licenses/tailscale.com__tempfork__spf13__cobra@v1.104.2/LICENSE.txt'
            shutil.copyfile(retained, fork / 'LICENSE.txt')
            unrelated = root / 'tailscale-1.104.2/unlinked'
            unrelated.mkdir()
            (unrelated / 'LICENSE').write_text('unlinked fixture')
            subprocess.run([sys.executable, str(root / 'collect-licenses.py')], check=True, capture_output=True)
            output = root / 'licenses/tailscale.com__tempfork__spf13__cobra@v1.104.2/LICENSE.txt'
            self.assertEqual(output.read_bytes(), retained.read_bytes())
            manifest = json.loads((root / 'licenses/MANIFEST.json').read_text())
            self.assertEqual([row['module'] for row in manifest], ['tailscale.com/tempfork/spf13/cobra'])
            self.assertEqual(manifest[0]['files'][0]['sha256'], hashlib.sha256(retained.read_bytes()).hexdigest())
            self.assertFalse((root / 'licenses/tailscale.com__unlinked@v1.104.2').exists())

if __name__ == '__main__':
    unittest.main()
