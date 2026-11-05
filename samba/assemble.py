#!/usr/bin/env python3
import gzip
import hashlib
import json
import os
from license_bundle import collect_notices
import pathlib
import re
import shutil
import subprocess
import sys
import tarfile

root, output = map(pathlib.Path, sys.argv[1:])
assert str(root.resolve()).startswith('/tmp/braillescale-samba-build.'), root
lock = json.loads((output / 'SOURCE.json').read_text())
notice_root = pathlib.Path(os.environ.get('BREAD_SAMBA_NOTICES', output / 'licenses/runtime'))
notices = collect_notices(notice_root, lock['packages'])
for relative, content in notices.items():
    target = root / 'usr/share/licenses/braillescale' / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(content)
# Runtime has no package manager, shell, discovery daemon, AD daemon or print worker.
keep = {'usr/sbin/smbd', 'usr/bin/testparm', 'usr/bin/smbpasswd', 'usr/bin/pdbedit', 'usr/bin/smbcontrol'}
for directory in ['usr/bin', 'usr/sbin', 'sbin', 'bin']:
    parent = root / directory
    if parent.exists():
        for path in parent.iterdir():
            if str(path.relative_to(root)) not in keep:
                if path.is_dir() and not path.is_symlink():
                    shutil.rmtree(path)
                else:
                    path.unlink()
for relative in ['lib/apk', 'var/cache/apk', 'var/log/apk.log', 'etc/apk', 'etc/init.d', 'etc/runlevels',
                 'usr/share/man', 'usr/share/apk',
                 'usr/lib/samba/rpcd_spoolss', 'usr/lib/samba/rpcd_fsrvp',
                 'usr/lib/samba/rpcd_mdssvc', 'usr/lib/samba/samba-bgqd']:
    path = root / relative
    if path.is_symlink() or path.is_file():
        path.unlink()
    elif path.is_dir():
        shutil.rmtree(path)
for relative in ['mnt/profile/braillescale/samba', 'run/braillescale/samba',
                 'share/internal', 'share/usb', 'share/sd', 'dev', 'tmp', 'root']:
    (root / relative).mkdir(parents=True, exist_ok=True)
os.chmod(root / 'tmp', 0o1777)
(root / 'etc/passwd').write_text('root:x:0:0:root:/root:/bin/false\nbraillescale:x:0:0:braillescale:/nonexistent:/bin/false\nnobody:x:65534:65534:nobody:/nonexistent:/bin/false\n')
(root / 'etc/group').write_text('root:x:0:\nnobody:x:65534:\n')
(root / 'etc/hosts').write_text('127.0.0.1 localhost braillescale\n')
(root / 'etc/nsswitch.conf').write_text('passwd: files\ngroup: files\nhosts: files\n')
(root / 'etc/resolv.conf').write_text('')
# All loader searches stay inside the chroot; no vendor library replacement.
(root / 'etc/ld-musl-armhf.path').write_text('/lib:/usr/lib:/usr/lib/samba\n')
for path in root.rglob('*'):
    if path.is_symlink():
        target = os.readlink(path)
        if target.startswith('/'):
            target = os.path.relpath(root / target.lstrip('/'), path.parent)
            path.unlink()
            path.symlink_to(target)
        assert os.path.commonpath([root.resolve(), (path.parent / target).resolve(strict=False)]) == str(root.resolve()), path
evidence = []
files = []
for path in sorted(root.rglob('*')):
    if path.is_symlink() or not path.is_file():
        continue
    files.append(path)
    if path.open('rb').read(4) != b'\x7fELF':
        continue
    def readelf(*args):
        return subprocess.check_output(['arm-linux-gnueabihf-readelf', *args, str(path)], text=True)
    header, attrs, dynamic, version = readelf('-h'), readelf('-A'), readelf('-d'), readelf('-V')
    assert 'Machine:                           ARM' in header, path
    symbols = readelf('-W', '-s')
    assert not re.search(r'\bUND\b[^\n]*@GLIBC_', symbols), path
    if 'Tag_CPU_arch:' in attrs:
        assert re.search(r'Tag_CPU_arch: v[4-7]', attrs), (path, attrs)
    assert 'VFPv4' not in attrs and 'ARMv8' not in attrs, (path, attrs)
    evidence.append({'path': str(path.relative_to(root)), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
                     'bytes': path.stat().st_size, 'attributes': attrs.strip(),
                     'needed': re.findall(r'\(NEEDED\).*?\[(.*?)\]', dynamic),
                     'rpath': re.findall(r'\((?:RPATH|RUNPATH)\).*?\[(.*?)\]', dynamic),
                     'glibc_versions': []})
names = {p.name for p in root.rglob('*') if p.is_file() or p.is_symlink()}
for item in evidence:
    for needed in item['needed']:
        assert needed in names, (item['path'], needed)
(output / 'ELF-ABI.json').write_text(json.dumps({'elf_count': len(evidence),
    'regular_bytes': sum(p.stat().st_size for p in files), 'artifacts': evidence}, indent=2) + '\n')
# Stable metadata/order/gzip timestamp; ownership is root in the deployable archive.
with (output / 'rootfs.tar.gz').open('wb') as stream:
    with gzip.GzipFile(fileobj=stream, mode='wb', mtime=0, filename='') as zipped:
        with tarfile.open(fileobj=zipped, mode='w', format=tarfile.PAX_FORMAT) as tar:
            for path in [root] + sorted(root.rglob('*')):
                info = tar.gettarinfo(str(path), 'rootfs' + ('/' + str(path.relative_to(root)) if path != root else ''))
                info.uid = info.gid = 0
                info.uname = info.gname = 'root'
                info.mtime = 0
                info.pax_headers = {}
                if info.isfile():
                    with path.open('rb') as source:
                        tar.addfile(info, source)
                else:
                    tar.addfile(info)
print(f'PASS: {len(evidence)} ARM ELF files, private dependency names resolved, no GLIBC imports')
print(f'Runtime regular files: {sum(p.stat().st_size for p in files)} bytes; archive: {(output / "rootfs.tar.gz").stat().st_size} bytes')
