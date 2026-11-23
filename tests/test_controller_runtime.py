#!/usr/bin/env python3
"""Run the real controller in a throwaway host chroot against a fake LocalAPI.

Needs host root only for chroot. It touches no device, network or host service.
"""
import ctypes, json, os, shutil, socket, struct, subprocess, tempfile, threading, time, unittest, zlib
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CONTROLLER=Path(os.environ.get('BS_CONTROLLER_TEST_BINARY',str(ROOT/'tests/controller-host')))
MAGIC=0x42534332
# bs_action in source/control.h
REFRESH,CONNECT,DISCONNECT,EXPORT_INTERNAL,EXPORT_USB,EXPORT_SD,CANCEL_LOGIN,SHUTDOWN=range(8)
# bs_state
STOPPED,STARTING,NEEDS_LOGIN,CONNECTED=range(4)

class Snapshot(ctypes.Structure):
    _fields_=[('state',ctypes.c_int),('busy',ctypes.c_int),('debug_allowed',ctypes.c_int),
              ('ssh_forwarded',ctypes.c_int),('error',ctypes.c_int),('auth_seconds_left',ctypes.c_uint),
              ('address',ctypes.c_char*64),('auth_url',ctypes.c_char*512),
              ('message',ctypes.c_char*160),('export_path',ctypes.c_char*128),
              ('network_desired',ctypes.c_int)]

@unittest.skipUnless(os.geteuid()==0,'isolated chroot test needs host sudo')
class Runtime(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='braillescale-runtime-')
        self.fs=Path(self.temp.name)
        self.app=self.fs/'opt/lib/braillescale'
        self.run=self.fs/'run/braillescale'
        for p in [self.app/'bin',self.app/'network',self.run,
                  self.fs/'mnt/profile/braillescale',self.fs/'mnt/user/userdata/documents',
                  self.fs/'mnt/usb',self.fs/'mnt/sd',self.fs/'proc',self.fs/'dev']:
            p.mkdir(parents=True,exist_ok=True);p.chmod(0o700)
        self.copy_elf(CONTROLLER,'/bin/controller')
        self.copy_elf(ROOT/'tests/policy-tests','/bin/policy-tests')
        self.copy_elf(Path('/bin/sh'),'/bin/sh')
        self.copy_elf(Path('/bin/sleep'),'/bin/sleep')
        (self.app/'bin/tailscaled').write_text('#!/bin/sh\necho $$ > /run/braillescale/fake-network.pid\nexec /bin/sleep 300\n')
        (self.app/'bin/tailscaled').chmod(0o700)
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
        self.start_controller()
        self.assertEqual(self.requests,[],'opening supervisor must not start networking')

    def start_controller(self):
        self.child=subprocess.Popen(['chroot',str(self.fs),'/bin/controller','--foreground'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        deadline=time.monotonic()+3
        while not (self.run/'control.sock').exists() and time.monotonic()<deadline:time.sleep(.01)
        self.assertIsNone(self.child.poll())

    def restart_controller(self):
        self.child.terminate();self.child.wait(12)
        self.start_controller()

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

    def command(self,action):
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(12);s.connect(str(self.run/'control.sock'))
            s.sendall(struct.pack('<Ii',MAGIC,action))
            response=b''
            while len(response)<4+ctypes.sizeof(Snapshot):
                chunk=s.recv(4096)
                self.assertTrue(chunk,'controller must return a complete snapshot');response+=chunk
        self.assertEqual(struct.unpack('<I',response[:4])[0],MAGIC)
        return Snapshot.from_buffer_copy(response[4:])

    def tearDown(self):
        if hasattr(self,'child'):
            self.child.terminate()
            try:self.child.wait(12)
            except subprocess.TimeoutExpired:self.child.kill();self.child.wait()
        self.stop=True;self.listener.close();self.thread.join(3);self.temp.cleanup()

    def test_auth_export_completion_cancel_and_debug(self):
        s=self.command(CONNECT)
        self.assertEqual(s.state,NEEDS_LOGIN);self.assertTrue(s.auth_url);self.assertGreater(s.auth_seconds_left,0)
        s=self.command(EXPORT_INTERNAL);self.assertEqual(s.error,0)
        file=self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt';self.assertTrue(file.exists())
        self.assertNotEqual(self.command(EXPORT_USB).error,0,'unmounted USB must not get a sign-in file')
        self.backend='Running';s=self.command(REFRESH)
        self.assertEqual(s.state,CONNECTED);self.assertFalse(s.auth_url);self.assertFalse(file.exists())
        self.assertTrue(s.debug_allowed);self.assertTrue(s.ssh_forwarded)
        self.assertEqual(self.serve,{'TCP':{'22':{'TCPForward':'127.0.0.1:22'}}})
        e=self.fs/'sys/bus/i2c/devices/0-0050/eeprom';e.write_bytes(bytes(128))
        s=self.command(REFRESH);self.assertFalse(s.ssh_forwarded);self.assertEqual(self.serve,{})
        self.backend='NeedsLogin';self.command(REFRESH);self.command(EXPORT_INTERNAL);self.assertTrue(file.exists())
        s=self.command(CANCEL_LOGIN);self.assertEqual(s.state,STOPPED);self.assertFalse(file.exists());self.assertFalse(s.auth_url)

    def test_old_sharing_forwards_are_replaced(self):
        self.serve={'TCP':{'445':{'TCPForward':'127.0.0.1:1445'},'873':{'TCPForward':'127.0.0.1:1873'}}}
        self.command(CONNECT);self.backend='Running';s=self.command(REFRESH)
        self.assertEqual(s.state,CONNECTED)
        self.assertEqual(self.serve,{'TCP':{'22':{'TCPForward':'127.0.0.1:22'}}})

    def test_wrong_binary_is_denied_before_login(self):
        self.version='1.104.2-unpatched';s=self.command(CONNECT)
        self.assertNotEqual(s.error,0)
        self.assertFalse(any(path.endswith('login-interactive') for _,path,_ in self.requests))

    def test_detached_export_is_cleaned_when_storage_returns(self):
        self.command(CONNECT);self.command(EXPORT_INTERNAL)
        documents=self.fs/'mnt/user/userdata/documents';detached=self.fs/'detached-documents'
        documents.rename(detached)
        self.backend='Running';self.command(REFRESH)
        self.assertTrue((detached/'braillescale-sign-in.txt').exists())
        detached.rename(documents);self.command(REFRESH)
        self.assertFalse((documents/'braillescale-sign-in.txt').exists(),
                         'export cleanup must stay pending while its storage is unavailable')

    def test_mount_guard_and_pending_removable_cleanup(self):
        self.command(CONNECT)
        self.assertNotEqual(self.command(EXPORT_USB).error,0)
        mounts=self.fs/'proc/self/mountinfo'
        mounts.write_text('44 1 8:1 / /mnt/usb rw - vfat /dev/sda1 rw\n')
        self.assertEqual(self.command(EXPORT_USB).error,0)
        usb=self.fs/'mnt/usb';detached=self.fs/'detached-usb'
        usb.rename(detached);usb.mkdir();mounts.write_text('')
        self.command(CANCEL_LOGIN)
        self.assertTrue((detached/'braillescale-sign-in.txt').exists())
        usb.rmdir();detached.rename(usb)
        mounts.write_text('45 1 8:1 / /mnt/usb rw - vfat /dev/sda1 rw\n')
        self.command(REFRESH)
        self.assertFalse((usb/'braillescale-sign-in.txt').exists())

    def test_foreign_service_configuration_fails_closed(self):
        self.command(CONNECT);self.backend='Running';self.serve={'AllowFunnel':{'x':True}}
        s=self.command(REFRESH);self.assertEqual(s.state,STOPPED);self.assertNotEqual(s.error,0)
        self.assertEqual(self.serve,{'AllowFunnel':{'x':True}},'foreign configuration must be preserved')

    def test_internal_export_goes_only_to_documents(self):
        for path in ['mnt/user/privatedata','mnt/user/userdata/.private','mnt/user/userdata/books',
                     'mnt/user/userdata/online-books','mnt/user/userdata/release-notes']:
            (self.fs/path).mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,BS_TEST_INTERNAL_ROOTS='1')
        result=subprocess.run(['chroot',str(self.fs),'/bin/policy-tests'],env=env,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        self.command(CONNECT);self.assertEqual(self.command(EXPORT_INTERNAL).error,0)
        self.assertTrue((self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt').exists())
        self.assertFalse((self.fs/'mnt/user/userdata/braillescale-sign-in.txt').exists())

    def test_status_failure_closes_existing_ssh_ingress(self):
        self.command(CONNECT);self.backend='Running';s=self.command(REFRESH)
        self.assertTrue(s.ssh_forwarded)
        self.status_code=500
        s=self.command(REFRESH)
        self.assertEqual(s.state,STOPPED);self.assertFalse(s.ssh_forwarded);self.assertNotEqual(s.error,0)

    def test_malformed_status_closes_existing_ssh_ingress(self):
        self.command(CONNECT);self.backend='Running';s=self.command(REFRESH)
        self.assertTrue(s.ssh_forwarded)
        self.status_body=b'{"Version":"1.104.2-braillescale-serveonly2","BackendState":3}'
        s=self.command(REFRESH)
        self.assertEqual(s.state,STOPPED);self.assertFalse(s.ssh_forwarded);self.assertNotEqual(s.error,0)

    def test_export_is_removed_if_private_journal_cannot_be_saved(self):
        self.command(CONNECT)
        blocker=self.fs/'mnt/profile/braillescale/exports.new';blocker.touch()
        s=self.command(EXPORT_INTERNAL)
        self.assertNotEqual(s.error,0,'an unjournaled sign-in export must not be reported saved')
        self.assertFalse((self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt').exists())

    def test_network_child_dies_with_controller(self):
        self.command(CONNECT)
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
        self.command(CONNECT);self.backend='Running'
        e=self.fs/'sys/bus/i2c/devices/0-0050/eeprom'
        self.on_serve_get=lambda:e.write_bytes(bytes(128))
        s=self.command(REFRESH)
        self.assertFalse(s.ssh_forwarded,'a stale permitted read must not rearm SSH')
        self.assertFalse(s.debug_allowed);self.assertEqual(self.serve,{})

    def test_network_restart_requires_fresh_service_authorization(self):
        self.command(CONNECT);self.backend='Running';self.command(REFRESH)
        before=sum(method=='POST' and path.endswith('serve-config') for method,path,_ in self.requests)
        pidfile=self.run/'fake-network.pid';deadline=time.monotonic()+2
        while not pidfile.exists() and time.monotonic()<deadline:time.sleep(.01)
        os.kill(int(pidfile.read_text()),9);time.sleep(.02)
        self.command(REFRESH);self.command(CONNECT)
        after=sum(method=='POST' and path.endswith('serve-config') for method,path,_ in self.requests)
        self.assertGreater(after,before,'a new network process must receive a fresh Serve authorization')

    def test_connected_choice_auto_reconnects_after_controller_restart(self):
        self.backend='Running';s=self.command(CONNECT)
        self.assertTrue(s.network_desired)
        before=len(self.requests)
        self.restart_controller()
        deadline=time.monotonic()+4
        while len(self.requests)==before and time.monotonic()<deadline:time.sleep(.02)
        self.assertGreater(len(self.requests),before,'startup must reconnect without a UI Connect action')
        s=self.command(REFRESH);self.assertEqual(s.state,CONNECTED);self.assertTrue(s.network_desired)

    def test_manual_disconnect_stays_off_after_restart(self):
        self.backend='Running';self.command(CONNECT)
        s=self.command(DISCONNECT);self.assertFalse(s.network_desired)
        before=len(self.requests);self.restart_controller();time.sleep(1.2)
        self.assertEqual(len(self.requests),before,'manual Disconnect must survive restart')
        s=self.command(REFRESH);self.assertFalse(s.network_desired);self.assertEqual(s.state,STOPPED)

    def test_cancel_login_persists_off_and_cleans_exports(self):
        self.command(CONNECT);self.command(EXPORT_INTERNAL);s=self.command(CANCEL_LOGIN)
        self.assertFalse(s.network_desired)
        before=len(self.requests);self.restart_controller();time.sleep(1.2)
        self.assertEqual(len(self.requests),before)
        s=self.command(REFRESH);self.assertEqual(s.state,STOPPED);self.assertFalse(s.network_desired)
        self.assertFalse((self.fs/'mnt/user/userdata/documents/braillescale-sign-in.txt').exists())

    def test_transient_failure_preserves_choice_and_reconnects_after_restart(self):
        self.backend='Running';self.command(CONNECT)
        settings=self.fs/'mnt/profile/braillescale/settings';saved=settings.read_bytes()
        self.assertEqual(saved,b'BS\x03\x01\x00\x00\x00\x00')
        self.status_code=500;s=self.command(REFRESH)
        self.assertEqual(s.state,STOPPED);self.assertTrue(s.network_desired)
        self.assertEqual(settings.read_bytes(),saved)
        self.status_code=200;self.restart_controller();s=self.command(REFRESH)
        self.assertEqual(s.state,CONNECTED)

    def write_settings(self,data):
        self.child.terminate();self.child.wait(12)
        settings=self.fs/'mnt/profile/braillescale/settings';settings.write_bytes(data);settings.chmod(0o600)
        self.start_controller()

    def test_settings_from_sharing_versions_keep_the_network_choice(self):
        self.backend='Running'
        self.write_settings(b'BS\x02\x00\x01\x01\x00\x00')
        deadline=time.monotonic()+4
        while not self.requests and time.monotonic()<deadline:time.sleep(.02)
        s=self.command(REFRESH);self.assertTrue(s.network_desired);self.assertEqual(s.state,CONNECTED)

    def test_invalid_settings_default_off(self):
        for data in [b'BS\x02\x00\x02\x01\x00\x00',b'BS\x03\x02\x00\x00\x00\x00',b'BS\x01\x00',b'XX\x03\x01\x00\x00\x00\x00']:
            self.write_settings(data)
            s=self.command(REFRESH);self.assertFalse(s.network_desired,data);self.assertEqual(s.state,STOPPED)

    def test_maintenance_shutdown_preserves_choice_without_reconnecting(self):
        self.backend='Running';self.command(CONNECT)
        settings=self.fs/'mnt/profile/braillescale/settings';saved=settings.read_bytes()
        before=len(self.requests);self.command(SHUTDOWN);self.child.wait(12)
        self.assertEqual(settings.read_bytes(),saved)
        self.assertEqual(len(self.requests),before,'shutdown must not trigger auto-reconnect after its response')

    def test_auto_reconnect_respects_memory_guard_and_retries_when_memory_returns(self):
        self.backend='Running';self.command(CONNECT)
        (self.fs/'proc/meminfo').write_text('MemAvailable: 20000 kB\n')
        self.restart_controller();s=self.command(REFRESH)
        self.assertTrue(s.network_desired);self.assertNotEqual(s.state,CONNECTED);self.assertFalse(s.ssh_forwarded)
        before=len(self.requests)
        (self.fs/'proc/meminfo').write_text('MemAvailable: 140000 kB\n')
        deadline=time.monotonic()+8
        while len(self.requests)==before and time.monotonic()<deadline:time.sleep(.03)
        self.assertGreater(len(self.requests),before,'remembered Connect must retry without a UI action')
        self.assertEqual(self.command(REFRESH).state,CONNECTED)

    def test_failed_disconnect_journal_cannot_restore_old_connected_choice(self):
        self.backend='Running';self.command(CONNECT)
        (self.fs/'mnt/profile/braillescale/settings.new').touch()
        s=self.command(DISCONNECT);self.assertNotEqual(s.error,0);self.assertFalse(s.network_desired)
        self.restart_controller();s=self.command(REFRESH)
        self.assertFalse(s.network_desired);self.assertEqual(s.state,STOPPED)

    def test_failed_initial_preferences_close_runtime_back_off_and_recover(self):
        self.backend='Running';self.prefs_code=500
        s=self.command(CONNECT)
        self.assertEqual(s.state,STOPPED,'a failed initial PATCH must close the uninitialized daemon')
        self.assertTrue(s.network_desired);self.assertFalse(s.ssh_forwarded);self.assertNotEqual(s.error,0)
        before=sum(method=='PATCH' and path.endswith('/prefs') for method,path,_ in self.requests)
        time.sleep(2.2);self.command(REFRESH)
        after=sum(method=='PATCH' and path.endswith('/prefs') for method,path,_ in self.requests)
        self.assertEqual(after,before,'failed startup must use reconnect backoff, not two-second PATCH polling')
        self.prefs_code=200;deadline=time.monotonic()+8
        while not self.serve and time.monotonic()<deadline:time.sleep(.03)
        self.assertTrue(self.serve,'automatic retry must recover without another UI Connect')
        s=self.command(REFRESH);self.assertEqual(s.state,CONNECTED);self.assertTrue(s.network_desired)

if __name__=='__main__':unittest.main()
