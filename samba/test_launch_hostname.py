#!/usr/bin/env python3
"""Private hosts generation tests using actual launcher functions; no device calls."""
import os
import pathlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).with_name('launch.sh').read_text()
FUNCTIONS = SCRIPT.split('test "$(id -u)" = 0 || fail')[0]

class PrivateHostname(unittest.TestCase):
    def shell(self, hostname, body='prepare_hosts\n', symlink=False):
        with tempfile.TemporaryDirectory(prefix='samba-hosts-fixture.') as temporary:
            root = pathlib.Path(temporary)
            etc = root / 'rootfs/etc'
            etc.mkdir(parents=True)
            victim = root / 'outside-hosts'
            victim.write_text('untouched\n')
            hosts = etc / 'hosts'
            if symlink:
                hosts.symlink_to(victim)
            else:
                hosts.write_text('old private hosts\n')
            environment = os.environ.copy()
            environment['TEST_HOSTNAME'] = hostname
            script = FUNCTIONS + '\n' + f"ROOTFS='{root}/rootfs'\n" + '''
uname() { test "$1" = -n; printf '%s\\n' "$TEST_HOSTNAME"; }
''' + body
            result = subprocess.run(['sh', '-c', script], capture_output=True,
                                    text=True, env=environment)
            return result, hosts.read_text(), victim.read_text(), list(etc.glob('.hosts.*'))

    def test_actual_kernel_hostname_added_to_private_loopback_mapping(self):
        result, hosts, victim, temporary = self.shell('BrReader')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(hosts, '127.0.0.1 localhost braillescale BrReader\n')
        self.assertEqual(victim, 'untouched\n')
        self.assertEqual(temporary, [])

    def test_valid_hostname_forms(self):
        for hostname in ['BrReader', 'reader-1', 'reader.example', 'a', 'a' * 63]:
            with self.subTest(hostname=hostname):
                result, hosts, _, _ = self.shell(hostname)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(' ' + hostname + '\n', hosts)

    def test_malformed_hostname_cannot_inject_hosts_entries(self):
        for hostname in ['', '-reader', 'reader-', '.reader', 'reader.', 'reader..x',
                         'a' * 64, 'reader name', 'reader\n203.0.113.1 attack',
                         'reader\talias', 'reader#comment', 'reader/../../x', '$(touch injected)',
                         'r\u00e9ader', 'r\rname', 'r:name']:
            with self.subTest(hostname=repr(hostname)):
                result, hosts, victim, temporary = self.shell(hostname)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(hosts, 'old private hosts\n')
                self.assertEqual(victim, 'untouched\n')
                self.assertEqual(temporary, [])

    def test_private_hosts_symlink_is_refused(self):
        result, hosts, victim, temporary = self.shell('BrReader', symlink=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(hosts, 'untouched\n')
        self.assertEqual(victim, 'untouched\n')
        self.assertEqual(temporary, [])

if __name__ == '__main__':
    unittest.main(verbosity=2)
