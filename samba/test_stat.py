#!/usr/bin/env python3
"""Independent metadata/CLI checks for the tiny stat helper."""
import os
import pathlib
import stat
import subprocess
import tempfile
import unittest

BINARY = pathlib.Path(__file__).with_name('bin') / 'bs-stat-host'

class StatHelper(unittest.TestCase):
    def run_stat(self, *args):
        return subprocess.run([str(BINARY), *args], capture_output=True, text=True)

    def test_metadata_formats_match_os_lstat(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / 'file with spaces'
            path.write_text('probe\n')
            path.chmod(0o640)
            info = os.lstat(path)
            for fmt, expected in [('%u', str(info.st_uid)),
                                  ('%a', format(stat.S_IMODE(info.st_mode), 'o')),
                                  ('%d:%i', f'{info.st_dev}:{info.st_ino}')]:
                with self.subTest(format=fmt):
                    result = self.run_stat('-c', fmt, str(path))
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout, expected + '\n')

    def test_directory_and_dangling_symlink_use_lstat_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            link = pathlib.Path(directory) / 'dangling'
            link.symlink_to('missing-target')
            for path in [pathlib.Path(directory), link]:
                info = os.lstat(path)
                result = self.run_stat('-c', '%d:%i', str(path))
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, f'{info.st_dev}:{info.st_ino}\n')

    def test_missing_file_fails_without_metadata(self):
        with tempfile.TemporaryDirectory() as directory:
            result = self.run_stat('-c', '%u', directory + '/missing')
            self.assertEqual(result.returncode, 1)
            self.assertEqual(result.stdout, '')

    def test_only_explicit_supported_formats_and_arguments(self):
        for args in [(), ('--help',), ('-c', '%n', '/'), ('-c', '%u\n%n', '/'),
                     ('-L', '-c', '%u', '/'), ('-c', '%u', '/', '/tmp'),
                     ('%u', '/'), ('-c', '%u')]:
            with self.subTest(args=args):
                result = self.run_stat(*args)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, '')

if __name__ == '__main__':
    unittest.main(verbosity=2)
