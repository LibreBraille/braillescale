#!/usr/bin/env python3
"""Host tests that run the controller against a fake LocalAPI. The device runs no Python."""
import json, os, socket, subprocess, tempfile, threading, time, unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]

class ControllerTests(unittest.TestCase):
    # Shutdown uses the fixed production socket, so only the chroot suite tests it.
    def test_self_test_and_no_automatic_network(self):
        result = subprocess.run([str(ROOT/'tests/controller-host'), '--self-test'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('controller self-test passed', result.stdout)

    def test_client_against_fake_localapi(self):
        # Split the headers across writes and end a large body with EOF.
        with tempfile.TemporaryDirectory() as td:
            path = td+'/api.sock'
            listener = socket.socket(socket.AF_UNIX)
            listener.bind(path); listener.listen(1)
            body = json.dumps({'BackendState':'Running','AuthURL':'','TailscaleIPs':['100.66.77.88'], 'padding':'x'*4000}).encode()
            def server():
                conn,_ = listener.accept()
                with conn:
                    conn.recv(8192)
                    conn.sendall(b'HTTP/1.0 200 OK\r\nETag: "tag"\r\n')
                    conn.sendall(b'\r\n'+body)
                listener.close()
            thread=threading.Thread(target=server);thread.start()
            result=subprocess.run([str(ROOT/'tests/controller-host'),'--probe',path],capture_output=True,text=True)
            thread.join(5)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(result.stdout.strip(),'connected')

if __name__=='__main__': unittest.main()
