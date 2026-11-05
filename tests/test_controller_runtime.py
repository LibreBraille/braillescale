#!/usr/bin/env python3
"""Run real C supervisor in an isolated host chroot with a Unix LocalAPI fixture.

Requires host root only for chroot. No target, real network or host-service access.
"""
import ctypes, json, os, shlex, shutil, socket, struct, subprocess, tempfile, threading, time, unittest, zlib
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CONTROLLER=Path(os.environ.get('BS_CONTROLLER_TEST_BINARY',str(ROOT/'tests/controller-host')))

class Snapshot(ctypes.Structure):
    _fields_=[('state',ctypes.c_int),('busy',ctypes.c_int),('sharing',ctypes.c_int),
              ('read_only',ctypes.c_int),('password_set',ctypes.c_int),
              ('debug_allowed',ctypes.c_int),('ssh_forwarded',ctypes.c_int),
              ('error',ctypes.c_int),('auth_seconds_left',ctypes.c_uint),
              ('address',ctypes.c_char*64),('auth_url',ctypes.c_char*512),
              ('message',ctypes.c_char*160),('export_path',ctypes.c_char*128),
              ('passwordless',ctypes.c_int),('network_desired',ctypes.c_int),
              ('sharing_desired',ctypes.c_int)]

@unittest.skipUnless(os.geteuid()==0,'isolated chroot test needs host sudo')
class Runtime(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='braillescale-runtime-')
        self.fs=Path(self.temp.name)
        self.app=self.fs/'mnt/user/.owner-apps/braillescale'
        self.run=self.fs/'run/braillescale'
        for p in [self.app/'bin',self.app/'network',self.app/'samba',self.run,
                  self.fs/'mnt/profile/braillescale',self.fs/'mnt/user/userdata/documents',
                  self.fs/'mnt/usb',self.fs/'mnt/sd',self.fs/'proc',self.fs/'dev']:
            p.mkdir(parents=True,exist_ok=True);p.chmod(0o700)
        self.copy_elf(CONTROLLER,'/bin/controller')
        self.copy_elf(ROOT/'tests/policy-tests','/bin/policy-tests')
        self.copy_elf(Path('/bin/sh'),'/bin/sh')
        self.copy_elf(Path('/bin/sleep'),'/bin/sleep')
        (self.app/'bin/tailscaled').write_text('#!/bin/sh\necho $$ > /run/braillescale/fake-network.pid\nexec /bin/sleep 300\n')
        (self.app/'bin/tailscaled').chmod(0o700)
        (self.app/'samba/launch.sh').write_text('#!/bin/sh\nif [ "$1" = start ]; then echo $$ > /run/braillescale/fake-smb.pid; exec /bin/sleep 300; fi\nexit 0\n')
        (self.app/'samba/launch.sh').chmod(0o700)
        rsync=self.fs/'usr/bin/rsync';rsync.parent.mkdir(parents=True,exist_ok=True)
        rsync.write_text('#!/bin/sh\nexec /bin/sleep 300\n');rsync.chmod(0o700)
        (self.app/'network/tailnet-default-deny').write_text('braillescale-netstack-default-deny-v2\n')
        (self.fs/'proc/meminfo').write_text('MemAvailable: 140000 kB\n')
        (self.fs/'proc/self').mkdir()
        (self.fs/'proc/self/mountinfo').write_text('')
        (self.fs/'dev/null').touch()
        e=bytearray(128);e[:4]=bytes.fromhex('fecaadbe');e[24:33]=b'DevDebug\0'
        # Vendor CRC starts all-ones and does not take the final XOR.
        struct.pack_into('<I',e,60,zlib.crc32(e[:60])^0xffffffff)
        ep=self.fs/'sys/bus/i2c/devices/0-0050';ep.mkdir(parents=True);(ep/'eeprom').write_bytes(e)
        self.backend='NeedsLogin';self.version='1.104.2-braillescale-serveonly2-test'
        self.status_code=200;self.status_body=None;self.prefs_code=200
        self.on_serve_get=None
        self.serve=None;self.requests=[];self.stop=False
        self.listener=socket.socket(socket.AF_UNIX);self.listener.bind(str(self.run/'tailscaled.sock'))
        self.listener.listen(8);self.listener.settimeout(.1)
        self.thread=threading.Thread(target=self.server,daemon=True);self.thread.start()
        self.child=subprocess.Popen(['chroot',str(self.fs),'/bin/controller','--foreground'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        deadline=time.monotonic()+3
        while not (self.run/'control.sock').exists() and time.monotonic()<deadline:time.sleep(.01)
        self.assertIsNone(self.child.poll(),'controller must remain idle without auto-connect')
        self.assertEqual(self.requests,[],'opening supervisor must not start networking')

    def copy_elf(self,src,dest):
        target=self.fs/dest.lstrip('/');target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(src,target)
        for line in subprocess.check_output(['ldd',str(src)],text=True).splitlines():
            for word in line.split():
                if word.startswith('/') and Path(word).exists():
                    out=self.fs/word.lstrip('/');out.parent.mkdir(parents=True,exist_ok=True)
                    if not out.exists():shutil.copy2(word,out)

    def server(self):
        while not self.stop:
            try:c,_=self.listener.accept()
            except socket.timeout:continue
            except OSError:break
            with c:
                c.settimeout(2);data=b''
                try:
                    while b'\r\n\r\n' not in data:data+=c.recv(8192)
                    header,body=data.split(b'\r\n\r\n',1)
                    length=next((int(x.split(b':',1)[1]) for x in header.split(b'\r\n') if x.lower().startswith(b'content-length:')),0)
                    while len(body)<length:body+=c.recv(8192)
                    method,path,_=header.split(b'\r\n')[0].decode().split(' ')
                    self.requests.append((method,path,body))
                    code=200;reply=b'{}';extra=b''
                    if path.startswith('/localapi/v0/status'):
                        code=self.status_code
                        reply=json.dumps({'Version':self.version,'BackendState':self.backend,
                          'AuthURL':'https://login.tailscale.com/a/test-token' if self.backend=='NeedsLogin' else '',
                          'TailscaleIPs':['100.99.88.77'] if self.backend=='Running' else []}).encode()
                        if self.status_body is not None:reply=self.status_body
                    elif path=='/localapi/v0/prefs':code=self.prefs_code
                    elif path=='/localapi/v0/login-interactive':code=204;reply=b''
                    elif path=='/localapi/v0/serve-config':
                        if method=='POST':self.serve=json.loads(body)
                        elif self.on_serve_get:self.on_serve_get()
                        reply=json.dumps(self.serve).encode();extra=b'ETag: "fixture"\r\n'
                    c.sendall(f'HTTP/1.0 {code} OK\r\nContent-Length: {len(reply)}\r\n'.encode()+extra+b'\r\n'+reply)
                except (BrokenPipeError,ConnectionResetError,socket.timeout):pass

    def command(self,action,value=0,secret=b''):
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(12);s.connect(str(self.run/'control.sock'))
            s.sendall(struct.pack('<Iii129s3x',0x42534331,action,value,secret))
            response=b''
            while len(response)<4+ctypes.sizeof(Snapshot):
                chunk=s.recv(4096)
                self.assertTrue(chunk,'controller must return a complete snapshot');response+=chunk
        self.assertEqual(struct.unpack('<I',response[:4])[0],0x42534331)
        return Snapshot.from_buffer_copy(response[4:])

    def tearDown(self):
        if hasattr(self,'child'):
            self.child.terminate()
            try:self.child.wait(12)
            except subprocess.TimeoutExpired:self.child.kill();self.child.wait()
        self.stop=True;self.listener.close();self.thread.join(3);self.temp.cleanup()

    def test_auth_export_completion_cancel_and_debug(self):
        s=self.command(1)
        self.assertEqual(s.state,2);self.assertTrue(s.auth_url);self.assertGreater(s.auth_seconds_left,0)
        s=self.command(6);self.assertEqual(s.error,0)
        file=self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt';self.assertTrue(file.exists())
        self.assertNotEqual(self.command(7).error,0,'unmounted USB must not get a sign-in file')
        self.backend='Running';s=self.command(0)
        self.assertEqual(s.state,3);self.assertFalse(s.auth_url);self.assertFalse(file.exists())
        self.assertTrue(s.debug_allowed);self.assertTrue(s.ssh_forwarded)
        self.assertEqual(self.serve,{'TCP':{'22':{'TCPForward':'127.0.0.1:22'}}})
        e=self.fs/'sys/bus/i2c/devices/0-0050/eeprom';e.write_bytes(bytes(128))
        s=self.command(0);self.assertFalse(s.ssh_forwarded);self.assertEqual(self.serve,{})
        self.backend='NeedsLogin';self.command(0);self.command(6);self.assertTrue(file.exists())
        s=self.command(9);self.assertEqual(s.state,0);self.assertFalse(file.exists());self.assertFalse(s.auth_url)

    def test_wrong_binary_is_denied_before_login(self):
        self.version='1.104.2-unpatched';s=self.command(1)
        self.assertNotEqual(s.error,0)
        self.assertFalse(any(path.endswith('login-interactive') for _,path,_ in self.requests))

    def test_detached_export_is_cleaned_when_storage_returns(self):
        self.command(1);self.command(6)
        documents=self.fs/'mnt/user/userdata/documents';detached=self.fs/'detached-documents'
        documents.rename(detached)
        self.backend='Running';self.command(0)
        self.assertTrue((detached/'braillescale-sign-in.txt').exists())
        detached.rename(documents);self.command(0)
        self.assertFalse((documents/'braillescale-sign-in.txt').exists(),
                         'export cleanup must stay pending while its storage is unavailable')

    def test_mount_guard_and_pending_removable_cleanup(self):
        self.command(1)
        self.assertNotEqual(self.command(7).error,0)
        mounts=self.fs/'proc/self/mountinfo'
        mounts.write_text('44 1 8:1 / /mnt/usb rw - vfat /dev/sda1 rw\n')
        self.assertEqual(self.command(7).error,0)
        usb=self.fs/'mnt/usb';detached=self.fs/'detached-usb'
        usb.rename(detached);usb.mkdir();mounts.write_text('')
        self.command(9)
        self.assertTrue((detached/'braillescale-sign-in.txt').exists())
        usb.rmdir();detached.rename(usb)
        mounts.write_text('45 1 8:1 / /mnt/usb rw - vfat /dev/sda1 rw\n')
        self.command(0)
        self.assertFalse((usb/'braillescale-sign-in.txt').exists())

    def test_foreign_service_configuration_fails_closed(self):
        self.command(1);self.backend='Running';self.serve={'AllowFunnel':{'x':True}}
        s=self.command(0);self.assertEqual(s.state,0);self.assertNotEqual(s.error,0)
        self.assertEqual(self.serve,{'AllowFunnel':{'x':True}},'foreign configuration must be preserved')

    def test_generated_configuration_passes_actual_samba_launcher_validator(self):
        s=self.command(5,secret=b'fixture-only-password')
        self.assertEqual(s.error,0)
        cfg=self.fs/'mnt/profile/braillescale/samba/smb.conf'
        launcher=(ROOT/'samba/launch.sh').read_text()
        functions=launcher.split('\ntest "$(id -u)" = 0',1)[0]
        self.assertNotEqual(functions,launcher,'launcher validation entry point must be identified')
        result=subprocess.run(['/bin/sh','-c',functions+'\nCFG='+shlex.quote(str(cfg))+'\nvalidate_sections\n'],capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        rsync=(self.fs/'mnt/profile/braillescale/rsyncd.conf').read_text()
        self.assertIn('[internal]\npath = /mnt/user/userdata\n',rsync)
        self.assertIn('[documents]\npath = /mnt/user/userdata/documents\n',rsync)
        self.assertNotIn('path = /mnt/user\n',rsync)
        self.assertNotIn('path = /mnt/profile',rsync)
        self.assertNotIn('path = /mnt/user/privatedata',rsync)

    def test_exact_user_visible_root_allowlist_and_document_export_destination(self):
        for path in ['mnt/user/privatedata','mnt/user/userdata/.private','mnt/user/userdata/books',
                     'mnt/user/userdata/online-books','mnt/user/userdata/release-notes']:
            (self.fs/path).mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,BS_TEST_INTERNAL_ROOTS='1')
        result=subprocess.run(['chroot',str(self.fs),'/bin/policy-tests'],env=env,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        self.command(1);self.assertEqual(self.command(6).error,0)
        self.assertTrue((self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt').exists())
        self.assertFalse((self.fs/'mnt/user/userdata/braillescale-sign-in.txt').exists())

    def test_status_failure_closes_existing_ssh_ingress(self):
        self.command(1);self.backend='Running';s=self.command(0)
        self.assertTrue(s.ssh_forwarded)
        self.status_code=500
        s=self.command(0)
        self.assertEqual(s.state,0);self.assertFalse(s.ssh_forwarded);self.assertNotEqual(s.error,0)

    def test_malformed_status_closes_existing_ssh_ingress(self):
        self.command(1);self.backend='Running';s=self.command(0)
        self.assertTrue(s.ssh_forwarded)
        self.status_body=b'{"Version":"1.104.2-braillescale-serveonly2","BackendState":3}'
        s=self.command(0)
        self.assertEqual(s.state,0);self.assertFalse(s.ssh_forwarded);self.assertNotEqual(s.error,0)

    def test_failed_cleanup_is_reported_and_blocks_restart(self):
        self.assertEqual(self.command(5,secret=b'fixture-only-password').error,0)
        self.command(1);self.backend='Running';self.command(0)
        launcher=self.app/'samba/launch.sh'
        launcher.write_text('#!/bin/sh\ncase "$1" in stop|stopcleanup) exit 1;; start|startforeground) echo called > /run/braillescale/unsafe-start; exec /bin/sleep 300;; *) exit 0;; esac\n')
        launcher.chmod(0o700)
        s=self.command(2)
        self.assertNotEqual(s.error,0,'failed private cleanup must be visible')
        self.command(1);s=self.command(3,1)
        self.assertNotEqual(s.error,0)
        self.assertFalse((self.run/'unsafe-start').exists(),'a cleanup failure must block backend restart')

    def test_export_is_removed_if_private_journal_cannot_be_saved(self):
        self.command(1)
        blocker=self.fs/'mnt/profile/braillescale/exports.new';blocker.touch()
        s=self.command(6)
        self.assertNotEqual(s.error,0,'an unjournaled sign-in export must not be reported saved')
        self.assertFalse((self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt').exists())

    def test_network_child_dies_with_controller(self):
        self.command(1)
        pidfile=self.run/'fake-network.pid';deadline=time.monotonic()+2
        while not pidfile.exists() and time.monotonic()<deadline:time.sleep(.01)
        pid=int(pidfile.read_text())
        self.child.kill();self.child.wait()
        def alive():
            try:return Path(f'/proc/{pid}/stat').read_text().split()[2]!='Z'
            except FileNotFoundError:return False
        deadline=time.monotonic()+2
        while alive() and time.monotonic()<deadline:time.sleep(.01)
        was_alive=alive()
        if was_alive:os.kill(pid,9) # clean only the known fixture child after recording failure
        self.assertFalse(was_alive,'an armed network process must not outlive its supervisor')

    def test_debug_is_revalidated_immediately_before_serve_post(self):
        self.command(1);self.backend='Running'
        e=self.fs/'sys/bus/i2c/devices/0-0050/eeprom'
        self.on_serve_get=lambda:e.write_bytes(bytes(128))
        s=self.command(0)
        self.assertFalse(s.ssh_forwarded,'a stale permitted read must not rearm SSH')
        self.assertFalse(s.debug_allowed);self.assertEqual(self.serve,{})

    def test_network_restart_requires_fresh_service_authorization(self):
        self.command(1);self.backend='Running';self.command(0)
        before=sum(method=='POST' and path.endswith('serve-config') for method,path,_ in self.requests)
        pidfile=self.run/'fake-network.pid';deadline=time.monotonic()+2
        while not pidfile.exists() and time.monotonic()<deadline:time.sleep(.01)
        os.kill(int(pidfile.read_text()),9);time.sleep(.02)
        self.command(0);self.command(1)
        after=sum(method=='POST' and path.endswith('serve-config') for method,path,_ in self.requests)
        self.assertGreater(after,before,'a new network process must receive a fresh Serve authorization')

    def test_mount_id_change_restarts_backend_even_with_same_device_number(self):
        mounts=self.fs/'proc/self/mountinfo'
        mounts.write_text('44 1 8:1 / /mnt/usb rw - vfat /dev/sda1 rw\n')
        self.assertEqual(self.command(5,secret=b'fixture-only-password').error,0)
        self.command(1);self.backend='Running';self.command(0)
        self.assertTrue(self.command(3,1).sharing)
        before=(self.run/'fake-smb.pid').read_text()
        mounts.write_text('45 1 8:1 / /mnt/usb rw - vfat /dev/sda1 rw\n')
        self.assertTrue(self.command(0).sharing)
        after=(self.run/'fake-smb.pid').read_text()
        self.assertNotEqual(after,before,'a different mount ID must invalidate the old private bind')

    def test_explicit_passwordless_mode_has_no_password_utility_or_rsync_auth(self):
        launcher=self.app/'samba/launch.sh'
        launcher.write_text('#!/bin/sh\nif [ "$1" = password ]; then echo called > /run/braillescale/unwanted-password-tool; exit 99; fi\nif [ "$1" = start ]; then exec /bin/sleep 300; fi\nexit 0\n')
        launcher.chmod(0o700)
        s=self.command(5,secret=b'')
        self.assertEqual(s.error,0);self.assertTrue(s.passwordless);self.assertFalse(s.password_set)
        self.assertFalse((self.run/'unwanted-password-tool').exists())
        cfg=(self.fs/'mnt/profile/braillescale/samba/smb.conf').read_text()
        self.assertIn('map to guest = Bad User',cfg);self.assertIn('guest only = yes',cfg)
        self.assertIn('guest ok = yes',cfg);self.assertNotIn('valid users = braillescale',cfg)
        rsync=(self.fs/'mnt/profile/braillescale/rsyncd.conf').read_text()
        self.assertNotIn('auth users',rsync);self.assertNotIn('secrets file',rsync)
        self.assertIn('address = 127.0.0.1\nport = 1873',rsync)
        self.command(1);self.backend='Running';self.command(0)
        s=self.command(3,1);self.assertTrue(s.sharing)
        self.assertEqual(self.serve['TCP']['873']['TCPForward'],'127.0.0.1:1873')

    def test_one_character_password_restores_protected_configuration(self):
        self.assertEqual(self.command(5,secret=b'').error,0)
        s=self.command(5,secret=b'x')
        self.assertEqual(s.error,0);self.assertTrue(s.password_set);self.assertFalse(s.passwordless)
        cfg=(self.fs/'mnt/profile/braillescale/samba/smb.conf').read_text()
        self.assertIn('map to guest = Never',cfg);self.assertIn('guest ok = no',cfg)
        self.assertIn('valid users = braillescale',cfg)
        rsync=(self.fs/'mnt/profile/braillescale/rsyncd.conf').read_text()
        self.assertIn('auth users = braillescale',rsync);self.assertIn('secrets file = ',rsync)

    def restart_controller(self):
        self.child.terminate();self.child.wait(12)
        self.child=subprocess.Popen(['chroot',str(self.fs),'/bin/controller','--foreground'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        deadline=time.monotonic()+3
        while not (self.run/'control.sock').exists() and time.monotonic()<deadline:time.sleep(.01)
        self.assertIsNone(self.child.poll())

    def test_passwordless_choice_persists_but_does_not_start_sharing(self):
        self.assertEqual(self.command(5,secret=b'').error,0)
        self.restart_controller();s=self.command(0)
        self.assertTrue(s.passwordless);self.assertFalse(s.password_set);self.assertFalse(s.sharing)
        self.assertEqual(s.state,0)

    def test_corrupt_access_mode_fails_closed_even_with_an_old_secret(self):
        self.assertEqual(self.command(5,secret=b'x').error,0)
        (self.fs/'mnt/profile/braillescale/access.mode').write_bytes(b'broken')
        self.restart_controller();s=self.command(0)
        self.assertFalse(s.passwordless);self.assertFalse(s.password_set);self.assertFalse(s.sharing)

    def test_failed_protection_does_not_restore_passwordless_access(self):
        self.assertEqual(self.command(5,secret=b'').error,0)
        launcher=self.app/'samba/launch.sh'
        launcher.write_text('#!/bin/sh\nif [ "$1" = password ]; then exit 1; fi\nexit 0\n');launcher.chmod(0o700)
        s=self.command(5,secret=b'x')
        self.assertNotEqual(s.error,0);self.assertFalse(s.passwordless);self.assertFalse(s.password_set)
        self.restart_controller();s=self.command(0)
        self.assertFalse(s.passwordless);self.assertFalse(s.password_set)

    def test_password_helper_can_finish_after_the_old_five_second_timeout(self):
        launcher=self.app/'samba/launch.sh'
        launcher.write_text('#!/bin/sh\nif [ "$1" = password ]; then /bin/sleep 6; fi\nexit 0\n');launcher.chmod(0o700)
        s=self.command(5,secret=b'x')
        self.assertEqual(s.error,0);self.assertTrue(s.password_set);self.assertFalse(s.passwordless)

    def test_connected_choice_auto_reconnects_after_controller_restart(self):
        self.backend='Running';s=self.command(1)
        self.assertTrue(s.network_desired)
        before=len(self.requests)
        self.restart_controller()
        deadline=time.monotonic()+4
        while len(self.requests)==before and time.monotonic()<deadline:time.sleep(.02)
        self.assertGreater(len(self.requests),before,'startup must reconnect without a UI Connect action')
        s=self.command(0);self.assertEqual(s.state,3);self.assertTrue(s.network_desired)
        self.assertFalse(s.sharing_desired);self.assertFalse(s.sharing)

    def test_manual_disconnect_stays_off_and_retains_sharing_choice(self):
        self.command(5,secret=b'');self.backend='Running';self.command(1)
        s=self.command(3,1);self.assertTrue(s.sharing_desired);self.assertTrue(s.sharing)
        s=self.command(2);self.assertFalse(s.network_desired);self.assertTrue(s.sharing_desired)
        self.assertFalse(s.sharing)
        before=len(self.requests);self.restart_controller();time.sleep(1.2)
        self.assertEqual(len(self.requests),before,'manual Disconnect must survive restart')
        s=self.command(0);self.assertFalse(s.network_desired);self.assertTrue(s.sharing_desired)
        s=self.command(1);self.assertTrue(s.sharing)
        s=self.command(3,0);self.assertFalse(s.sharing_desired)
        self.restart_controller();s=self.command(0);self.assertTrue(s.network_desired)
        self.assertFalse(s.sharing_desired);self.assertFalse(s.sharing)

    def test_cancel_login_persists_off_and_cleans_exports(self):
        self.command(1);self.command(6);s=self.command(9)
        self.assertFalse(s.network_desired)
        before=len(self.requests);self.restart_controller();time.sleep(1.2)
        self.assertEqual(len(self.requests),before)
        s=self.command(0);self.assertEqual(s.state,0);self.assertFalse(s.network_desired)
        self.assertFalse((self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt').exists())

    def test_transient_failure_preserves_desired_choices_and_reconnects_after_restart(self):
        self.command(5,secret=b'');self.backend='Running';self.command(1);self.command(3,1)
        settings=self.fs/'mnt/profile/braillescale/settings';saved=settings.read_bytes()
        self.status_code=500;s=self.command(0)
        self.assertEqual(s.state,0);self.assertTrue(s.network_desired);self.assertTrue(s.sharing_desired)
        self.assertFalse(s.sharing);self.assertEqual(settings.read_bytes(),saved)
        self.status_code=200;self.restart_controller();s=self.command(0)
        self.assertEqual(s.state,3);self.assertTrue(s.sharing);self.assertTrue(s.sharing_desired)

    def test_legacy_settings_preserve_write_choice_and_default_network_sharing_off(self):
        self.child.terminate();self.child.wait(12)
        settings=self.fs/'mnt/profile/braillescale/settings';settings.write_bytes(b'BS\x01\x00');settings.chmod(0o600)
        self.child=subprocess.Popen(['chroot',str(self.fs),'/bin/controller','--foreground'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        deadline=time.monotonic()+3
        while not (self.run/'control.sock').exists() and time.monotonic()<deadline:time.sleep(.01)
        s=self.command(0);self.assertFalse(s.read_only);self.assertFalse(s.network_desired)
        self.assertFalse(s.sharing_desired);self.assertEqual(s.state,0)
        s=self.command(3,1);self.assertTrue(s.sharing_desired);self.assertFalse(s.sharing)
        self.assertFalse(s.network_desired)
        self.assertEqual(settings.read_bytes(),b'BS\x02\x00\x00\x01\x00\x00')

    def test_maintenance_shutdown_preserves_desire_without_restarting_during_teardown(self):
        self.backend='Running';self.command(1)
        settings=self.fs/'mnt/profile/braillescale/settings';saved=settings.read_bytes()
        launcher=self.app/'samba/launch.sh'
        launcher.write_text('#!/bin/sh\nif [ "$1" = stopcleanup ]; then /bin/sleep 2; fi\nexit 0\n');launcher.chmod(0o700)
        before=len(self.requests);self.command(10);self.child.wait(12)
        self.assertEqual(settings.read_bytes(),saved)
        self.assertEqual(len(self.requests),before,'shutdown must not trigger auto-reconnect after its response')

    def test_auto_reconnect_respects_memory_guard_and_retries_when_memory_returns(self):
        self.backend='Running';self.command(1)
        (self.fs/'proc/meminfo').write_text('MemAvailable: 20000 kB\n')
        self.restart_controller();s=self.command(0)
        self.assertTrue(s.network_desired);self.assertNotEqual(s.state,3)
        self.assertFalse(s.sharing);self.assertFalse(s.ssh_forwarded)
        before=len(self.requests)
        (self.fs/'proc/meminfo').write_text('MemAvailable: 140000 kB\n')
        deadline=time.monotonic()+8
        while len(self.requests)==before and time.monotonic()<deadline:time.sleep(.03)
        self.assertGreater(len(self.requests),before,'remembered Connect must retry without a UI action')
        self.assertEqual(self.command(0).state,3)

    def test_invalid_settings_default_off_even_with_configured_access(self):
        self.command(5,secret=b'');self.child.terminate();self.child.wait(12)
        settings=self.fs/'mnt/profile/braillescale/settings';settings.write_bytes(b'BS\x02\x00\x02\x01\x00\x00');settings.chmod(0o600)
        self.child=subprocess.Popen(['chroot',str(self.fs),'/bin/controller','--foreground'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        deadline=time.monotonic()+3
        while not (self.run/'control.sock').exists() and time.monotonic()<deadline:time.sleep(.01)
        s=self.command(0);self.assertTrue(s.read_only);self.assertFalse(s.network_desired)
        self.assertFalse(s.sharing_desired);self.assertTrue(s.passwordless)
        self.assertEqual(s.state,0);self.assertFalse(s.sharing)

    def test_failed_disconnect_journal_cannot_restore_old_connected_choice(self):
        self.backend='Running';self.command(1)
        (self.fs/'mnt/profile/braillescale/settings.new').touch()
        s=self.command(2);self.assertNotEqual(s.error,0);self.assertFalse(s.network_desired)
        self.restart_controller();s=self.command(0)
        self.assertFalse(s.network_desired);self.assertEqual(s.state,0)

    def test_failed_initial_preferences_close_runtime_back_off_and_recover(self):
        self.command(5,secret=b'');self.command(3,1)
        self.backend='Running';self.prefs_code=500
        s=self.command(1)
        self.assertEqual(s.state,0,'a failed initial PATCH must close the uninitialized daemon')
        self.assertTrue(s.network_desired);self.assertTrue(s.sharing_desired)
        self.assertFalse(s.sharing);self.assertFalse(s.ssh_forwarded);self.assertNotEqual(s.error,0)
        settings=self.fs/'mnt/profile/braillescale/settings';saved=settings.read_bytes()
        before=sum(method=='PATCH' and path.endswith('/prefs') for method,path,_ in self.requests)
        time.sleep(2.2);self.command(0)
        after=sum(method=='PATCH' and path.endswith('/prefs') for method,path,_ in self.requests)
        self.assertEqual(after,before,'failed startup must use reconnect backoff, not two-second PATCH polling')
        self.assertEqual(settings.read_bytes(),saved)
        self.prefs_code=200;deadline=time.monotonic()+8
        while not self.serve and time.monotonic()<deadline:time.sleep(.03)
        self.assertTrue(self.serve,'automatic retry must recover without another UI Connect')
        s=self.command(0);self.assertEqual(s.state,3);self.assertTrue(s.sharing)
        self.assertTrue(s.network_desired);self.assertTrue(s.sharing_desired)
        self.assertEqual(settings.read_bytes(),saved)

if __name__=='__main__':unittest.main()
