#!/usr/bin/env python3
"""Exercise production shell functions with mock mount operations; no real mounts."""
import pathlib
import re
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).with_name('launch.sh').read_text()
FUNCTIONS = SCRIPT.split('test "$(id -u)" = 0 || fail')[0]

class MountLifecycle(unittest.TestCase):
    def test_internal_binding_scopes_user_visible_userdata(self):
        bindings = re.findall(r'^\s*(bind_dir /mnt/user/[^\n]+ /share/internal)\s*$', SCRIPT, re.MULTILINE)
        self.assertEqual(len(bindings), 1)
        result = self.shell('''
bind_dir() { test "$1" = /mnt/user/userdata && test "$2" = /share/internal; }
''' + bindings[0] + '\n', mounted=False)
        self.assertEqual(result.returncode, 0, 'internal share must bind exactly user-visible userdata')

    def shell(self, body, *, mounted=True, fail_unmount=False, retain_mount=False,
              matching_identity=False, change_source=False):
        with tempfile.TemporaryDirectory(prefix='samba-mount-fixture.') as temporary:
            root = pathlib.Path(temporary)
            dirs = ['rootfs/share/usb', 'source', 'run/launch.lock', 'profile']
            for name in dirs:
                (root / name).mkdir(parents=True, exist_ok=True)
            (root / 'mounts').write_text(str(root / 'rootfs/share/usb') + '\n' if mounted else '')
            harness = FUNCTIONS + '\n' + f'''
ROOTFS='{root}/rootfs'
RUN='{root}/run'
PROFILE='{root}/profile'
CFG=$PROFILE/smb.conf
FIXTURE='{root}'
locked=yes
printf '%s\\n' "$$" > "$RUN/launch.lock/owner.pid"
owned_pids() {{ :; }}
mounted() {{ grep -Fx -- "$1" "$FIXTURE/mounts" >/dev/null; }}
mount() {{
    echo mount >> "$FIXTURE/operations"
    printf '%s\\n' "$4" >> "$FIXTURE/mounts"
    {'mv "$FIXTURE/source" "$FIXTURE/source.old"; mkdir "$FIXTURE/source"' if change_source else ':'}
}}
bs_stat() {{
    if {'true' if matching_identity else 'false'} && test "$1" = -c && test "$2" = '%d:%i' && test "$3" = "$ROOTFS/share/usb" && mounted "$3"; then
        command stat -c '%d:%i' "$FIXTURE/source"
    else command stat "$@"; fi
}}
umount() {{
    echo umount >> "$FIXTURE/operations"
    {'return 1' if fail_unmount else 'return 0' if retain_mount else ': > "$FIXTURE/mounts"; return 0'}
}}
''' + body
            return subprocess.run(['sh', '-c', harness], capture_output=True, text=True)

    def test_failed_unmount_keeps_lock_and_latch(self):
        result = self.shell('''
if cleanup; then exit 91; fi
test -d "$RUN/launch.lock"
test -f "$RUN/cleanup.failed"
''', fail_unmount=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_existing_bind_is_refused_after_source_change(self):
        # Source and destination are different directories (different inode).
        result = self.shell('bind_dir "$FIXTURE/source" /share/usb\n')
        self.assertNotEqual(result.returncode, 0, 'stale mounted destination was accepted')

    def test_successful_explicit_cleanup_clears_latch_and_lock(self):
        result = self.shell('''
touch "$RUN/cleanup.failed"
cleanup
test ! -e "$RUN/cleanup.failed"
test ! -d "$RUN/launch.lock"
''')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_new_bind_verifies_source_and_target_identity(self):
        # Mock mount returns success without establishing the expected identity.
        result = self.shell('bind_dir "$FIXTURE/source" /share/usb\n', mounted=False)
        self.assertNotEqual(result.returncode, 0, 'bind success was trusted without identity check')

    def test_matching_new_bind_succeeds_and_rechecks(self):
        result = self.shell('bind_dir "$FIXTURE/source" /share/usb\nverify_binds\n',
                            mounted=False, matching_identity=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_source_replaced_during_bind_is_refused(self):
        result = self.shell('bind_dir "$FIXTURE/source" /share/usb\n', mounted=False,
                            matching_identity=True, change_source=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('identity mismatched', result.stderr)

    def test_source_replaced_after_bind_is_refused(self):
        result = self.shell('''
bind_dir "$FIXTURE/source" /share/usb
mv "$FIXTURE/source" "$FIXTURE/source.old"
mkdir "$FIXTURE/source"
verify_binds
''', mounted=False, matching_identity=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('identity changed', result.stderr)

    def test_restart_rejects_unexplained_bind_and_latches(self):
        result = self.shell('''
rm "$RUN/launch.lock/owner.pid"
rmdir "$RUN/launch.lock"
if (assert_clean); then exit 91; fi
test -f "$RUN/cleanup.failed"
test ! -f "$FIXTURE/operations"
''')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_restart_refuses_stale_lock(self):
        result = self.shell('assert_clean\n', mounted=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('backend lock exists', result.stderr)

    def test_successful_umount_with_remaining_mount_is_failure(self):
        result = self.shell('''
if cleanup; then exit 91; fi
test -d "$RUN/launch.lock"
test -f "$RUN/cleanup.failed"
''', retain_mount=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_remaining_process_prevents_unmount_and_restart(self):
        result = self.shell('''
owned_pids() { echo 123; }
if cleanup; then exit 91; fi
test -f "$RUN/cleanup.failed"
test -d "$RUN/launch.lock"
test ! -f "$FIXTURE/operations"
''')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_stop_waits_for_foreground_launcher_cleanup(self):
        result = self.shell('''
seen=0
launcher_active() { seen=$((seen+1)); test "$seen" -lt 2; }
sleep() { echo wait >> "$FIXTURE/operations"; }
wait_launcher
test -f "$FIXTURE/operations"
test ! -e "$RUN/cleanup.failed"
''', mounted=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_stuck_foreground_launcher_keeps_restart_blocked(self):
        result = self.shell('''
launcher_active() { return 0; }
sleep() { :; }
if wait_launcher; then exit 91; fi
test -f "$RUN/cleanup.failed"
test -d "$RUN/launch.lock"
''', mounted=False)
        self.assertEqual(result.returncode, 0, result.stderr)

if __name__ == '__main__':
    unittest.main(verbosity=2)
