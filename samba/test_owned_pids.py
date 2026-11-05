#!/usr/bin/env python3
"""Production owned_pids logic against an isolated mock proc tree."""
import pathlib
import shlex
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).with_name('launch.sh').read_text()
FUNCTIONS = SCRIPT.split('test "$(id -u)" = 0 || fail')[0]
FUNCTIONS = FUNCTIONS.replace('for proc in /proc/[0-9]*; do', 'for proc in "$PROC_FIXTURE"/[0-9]*; do')
PRIVATE = '/fixture/private/rootfs'

class OwnedProcesses(unittest.TestCase):
    def fixture(self, entries):
        with tempfile.TemporaryDirectory(prefix='samba-proc-fixture.') as temporary:
            root = pathlib.Path(temporary)
            for pid, comm, process_root, executable in entries:
                proc = root / str(pid)
                proc.mkdir()
                if comm is not None:
                    (proc / 'comm').write_text(comm[:15] + '\n')
                (proc / 'root').symlink_to(process_root)
                (proc / 'exe').symlink_to(executable)
            script = FUNCTIONS + '\n' + f'ROOTFS={shlex.quote(PRIVATE)}\nPROC_FIXTURE={shlex.quote(str(root))}\n' + '''
readlink() { printf '%s\\n' "$1" >> "$PROC_FIXTURE/readlinks"; command readlink "$@"; }
owned_pids
'''
            result = subprocess.run(['sh', '-c', script], capture_output=True, text=True)
            calls = (root / 'readlinks').read_text().splitlines() if (root / 'readlinks').exists() else []
            return result, calls

    def test_unrelated_processes_do_not_spawn_readlink(self):
        result, calls = self.fixture([(pid, 'vendor-reader', '/', '/usr/bin/reader') for pid in range(100, 300)])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, '')
        self.assertEqual(calls, [])

    def test_samba_helper_names_and_truncated_comm_are_candidates(self):
        names = ['smbd', 'smbd-notifyd', 'smbd-cleanupd', 'smbd: client session', 'samba-dcerpcd', 'rpcd_classic']
        entries = []
        for pid, name in enumerate(names, 100):
            executable = '/usr/sbin/smbd' if name.startswith('smbd') else '/usr/lib/samba/' + name
            entries.append((pid, name, PRIVATE, PRIVATE + executable))
        result, calls = self.fixture(entries)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.splitlines(), [str(pid) for pid in range(100, 106)])
        self.assertEqual(len(calls), 12)

    def test_candidate_in_wrong_chroot_is_rejected_before_exe_lookup(self):
        result, calls = self.fixture([(100, 'smbd', '/vendor/root', PRIVATE + '/usr/sbin/smbd')])
        self.assertEqual(result.stdout, '')
        self.assertEqual(len(calls), 1)
        self.assertTrue(calls[0].endswith('/root'))

    def test_matching_chroot_with_wrong_executable_is_rejected(self):
        result, calls = self.fixture([(100, 'smbd', PRIVATE, '/vendor/smbd')])
        self.assertEqual(result.stdout, '')
        self.assertEqual(len(calls), 2)

    def test_missing_comm_is_skipped_without_readlink(self):
        result, calls = self.fixture([(100, None, PRIVATE, PRIVATE + '/usr/sbin/smbd')])
        self.assertEqual(result.stdout, '')
        self.assertEqual(calls, [])

if __name__ == '__main__':
    unittest.main(verbosity=2)
