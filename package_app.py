"""Prepare native menu integration and an isolated braillescale payload."""
from pathlib import Path, PurePosixPath
import argparse
import hashlib
import io
import json
import os
from samba.license_bundle import collect_notices
import posixpath
import re
import tarfile
import xml.etree.ElementTree as ET

BASE = Path(__file__).resolve().parent
ROOT = '/mnt/user/.owner-apps/braillescale'
APP_ID = 'com.humanware.tunein_radio'
ENTRY = ('<app id="' + APP_ID + '" xml="braillescale.xml" name="braillescale" '
         'locName="braillescale" active="true" optional="true" switchToOnBoot="false" bootFlags="3"/>')

def sha(data):
    return hashlib.sha256(data).hexdigest()

def add_entry(data, model):
    if not re.fullmatch(r'_[A-Z0-9]+', model):
        raise ValueError('Invalid model')
    tree = ET.fromstring(b'<root>' + data + b'</root>')
    if tree.findtext('version') != '0.60':
        raise ValueError('Unverified menu version')
    products = tree.findall('.//product[@id="' + model + '"]')
    if len(products) != 1 or products[0].find('.//app[@id="' + APP_ID + '"]') is not None:
        raise ValueError('Missing model or occupied activity')
    pattern = r'(<product\s+id="' + re.escape(model) + r'"\s*>)(.*?)(</product>)'
    def insert(match):
        body = match[2]
        anchor = re.search(r'<app\s+id="com\.humanware\.clock"', body)
        if not anchor:
            raise ValueError('Missing clock anchor')
        return match[1] + body[:anchor.start()] + ENTRY + '\n\t\t' + body[anchor.start():] + match[3]
    result, count = re.subn(pattern, insert, data.decode(), flags=re.S)
    if count != 1:
        raise ValueError('Unsupported menu serialization')
    return result.encode()

def safe_member(name, link):
    path = PurePosixPath(name)
    if path.is_absolute() or '..' in path.parts:
        return False
    if link:
        if link.startswith('/'):
            return False
        resolved = posixpath.normpath(posixpath.join(posixpath.dirname(name), link))
        if resolved == '..' or resolved.startswith('../'):
            return False
    return True

def validate_rootfs(path):
    """Nested runtime archives may contain confined relative symlinks only."""
    links = set()
    with tarfile.open(path) as archive:
        members = archive.getmembers()
        for member in members:
            if not safe_member(member.name, member.linkname if member.issym() or member.islnk() else ''):
                raise ValueError('Unsafe runtime archive member: ' + member.name)
            if not (member.isfile() or member.isdir() or member.issym() or member.islnk()):
                raise ValueError('Runtime special file refused: ' + member.name)
            if member.issym():
                links.add(PurePosixPath(member.name))
        for member in members:
            if any(parent in links for parent in PurePosixPath(member.name).parents):
                raise ValueError('Archive traverses a symlink: ' + member.name)

def build(root_menu, user_menu, model, output, samba_archive):
    validate_rootfs(samba_archive)
    notice_root = Path(os.environ.get('BREAD_SAMBA_NOTICES', BASE / 'samba/licenses/runtime'))
    dependencies = json.loads((BASE / 'samba/SOURCE.json').read_text())['packages']
    dependency_notices = collect_notices(notice_root, dependencies)
    # The empty state/profile is created by the controller with mode0700.
    # No Tailscale identity, share credential, or host SSH key is packaged.
    files = {
        ROOT+'/README.md': ((BASE/'README.md').read_bytes(), 0o644),
        ROOT+'/LICENSE': ((BASE/'LICENSE').read_bytes(), 0o644),
        ROOT+'/bin/braillescale': ((BASE/'bin/braillescale').read_bytes(), 0o755),
        ROOT+'/bin/controller': ((BASE/'bin/controller').read_bytes(), 0o755),
        ROOT+'/bin/bs-stat': ((BASE/'samba/bin/bs-stat').read_bytes(), 0o755),
        ROOT+'/bin/tailscaled': ((BASE/'bin/tailscaled').read_bytes(), 0o755),
        ROOT+'/bin/tailscale': ((BASE/'bin/tailscale').read_bytes(), 0o755),
        '/usr/bin/TuneinRadio': (('#!/bin/sh\nexec '+ROOT+'/bin/braillescale --daemon\n').encode(), 0o755),
        '/etc/init.d/S65braillescale': ((BASE/'source/S65braillescale').read_bytes().replace(b'\r\n', b'\n'), 0o755),
        '/etc/dbus-1/system.d/braillescale.conf': ((BASE/'source/braillescale.conf').read_bytes(), 0o644),
        '/mnt/profile/appsConfigs/braillescale.xml': (('<version>0.60</version>\n<app id="'+APP_ID+'"><type>app</type><exec>TuneinRadio</exec></app>\n').encode(), 0o644),
        '/mnt/profile/appmenu.xml': (add_entry(root_menu, model), 0o600),
        '/mnt/profile/userprofile/appmenu.xml': (add_entry(user_menu if user_menu is not None else root_menu, model), 0o600),
    }
    # Exact runtime marker and launcher are populated by their owning workers.
    for relative, local, mode in [
        ('network/tailnet-default-deny', 'network/tailnet-default-deny', 0o644),
        ('samba/launch.sh', 'samba/launch.sh', 0o755),
        ('samba/smb.conf.example', 'samba/smb.conf.example', 0o644),
        ('service.sh', 'source/service.sh', 0o755),
    ]:
        files[ROOT+'/'+relative] = ((BASE/local).read_bytes().replace(b'\r\n', b'\n'), mode)
    for local in (BASE/'network/licenses').rglob('*'):
        if local.is_file():
            relative=local.relative_to(BASE/'network/licenses').as_posix()
            files[ROOT+'/licenses/network/'+relative]=(local.read_bytes(),0o644)
    for name in ['SOURCE.json','tailnet-default-deny.sha256']:
        files[ROOT+'/network/'+name]=((BASE/'network'/name).read_bytes(),0o644)
    for local in (BASE/'samba/licenses').rglob('*'):
        if local.is_file():
            relative=local.relative_to(BASE/'samba/licenses').as_posix()
            files[ROOT+'/licenses/samba/'+relative]=(local.read_bytes(),0o644)
    for relative, data in dependency_notices.items():
        files[ROOT+'/licenses/samba/runtime/'+relative] = (data, 0o644)
    files[ROOT+'/samba/SOURCE.json']=((BASE/'samba/SOURCE.json').read_bytes(),0o644)
    manifest = {'model':model, 'version':'2.6.0_build5120', 'activity':32,
        'root':ROOT, 'original_root_menu_sha256':sha(root_menu),
        'original_user_menu_sha256':sha(user_menu) if user_menu is not None else None,
        'files':{path:{'sha256':sha(data),'mode':oct(mode),'bytes':len(data)} for path,(data,mode) in files.items()},
        'samba_archive':{'sha256':sha(Path(samba_archive).read_bytes()),'target':ROOT+'/samba/rootfs'}}
    output.mkdir(parents=True, exist_ok=True)
    members = { 'files'+path:(data,mode) for path,(data,mode) in files.items() }
    members['original/root-menu.xml']=(bytes(root_menu),0o600)
    if user_menu is not None:
        members['original/user-menu.xml']=(bytes(user_menu),0o600)
    members['samba-rootfs.tar.gz']=(Path(samba_archive).read_bytes(),0o600)
    members['manifest.json']=((json.dumps(manifest,indent=2)+'\n').encode(),0o600)
    members['install.sh']=(installation_script(manifest).encode(),0o700)
    members['uninstall.sh']=(uninstallation_script(manifest).encode(),0o700)
    members['checks.sha256']=(''.join(sha(data)+'  '+name+'\n' for name,(data,_) in members.items()).encode(),0o600)
    for name,(data,_) in members.items():
        path=output/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)
    with tarfile.open(output/'payload.tar.gz','w:gz') as archive:
        for name,(data,mode) in members.items():
            info=tarfile.TarInfo(name);info.mode=mode;info.size=len(data);archive.addfile(info,io.BytesIO(data))
    return manifest

def menu_guard(m):
    text='[ "$(sha256sum /mnt/profile/appmenu.xml | awk \'{print $1}\')" = '+m['original_root_menu_sha256']+' ]\n'
    if m['original_user_menu_sha256']:
        text+='[ "$(sha256sum /mnt/profile/userprofile/appmenu.xml | awk \'{print $1}\')" = '+m['original_user_menu_sha256']+' ]\n'
    else:text+='[ ! -e /mnt/profile/userprofile/appmenu.xml ]\n'
    return text

def installation_script(m):
    outside={p:v for p,v in m['files'].items() if not p.startswith(ROOT+'/')}
    new=[p for p in outside if not p.endswith('/appmenu.xml')]
    return '''#!/bin/sh
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin
export PATH
umask 077
cd "$(dirname "$0")"
stage=$(pwd)
root='''+ROOT+'''
backup=/root/braillescale-backup
[ ! -e "$backup" ] && [ ! -L "$backup" ]
[ ! -e "$root" ] && [ ! -L "$root" ]
[ ! -e "$root.new" ] && [ ! -L "$root.new" ]
grep -q 2.6.0_build5120 /etc/sw-versions
[ "$(/usr/sbin/readEeprom -m 2>/dev/null)" = '''+m['model']+''' ]
'''+menu_guard(m)+''.join('[ ! -e '+p+' ] && [ ! -L '+p+' ]\n' for p in new)+'''sha256sum -c checks.sha256
mkdir -p /mnt/user/.owner-apps
[ "$(readlink -f /mnt/user/.owner-apps)" = /mnt/user/.owner-apps ]
chmod 700 "$stage/files'''+ROOT+'''/bin/bs-stat"
[ "$("$stage/files'''+ROOT+'''/bin/bs-stat" -c %u /mnt/user/.owner-apps)" = 0 ]
chmod 700 /mnt/user/.owner-apps
mkdir -m 700 "$root.new"
cp -R "$stage/files'''+ROOT+'''/." "$root.new/"
gunzip -c "$stage/samba-rootfs.tar.gz" | tar -xf - -C "$root.new/samba"
'''+''.join('chmod '+format(int(v['mode'],8),'o')+' "$root.new/'+p[len(ROOT)+1:]+'"\n' for p,v in m['files'].items() if p.startswith(ROOT+'/'))+'''# Probes neither register an activity nor start networking.
"$root.new/bin/braillescale" --probe
"$root.new/bin/controller" --self-test
"$root.new/bin/tailscaled" --version
chroot "$root.new/samba/rootfs" /usr/sbin/smbd -V
chroot "$root.new/samba/rootfs" /usr/bin/testparm -V
'''+menu_guard(m)+'''mkdir -m 700 "$backup"
cp -R original "$backup/"
cp manifest.json uninstall.sh "$backup/"
chmod 600 "$backup/manifest.json"
chmod 700 "$backup/uninstall.sh"
mv "$root.new" "$root"
put() {
    temporary="$(dirname "$2")/.braillescale-$(basename "$2").new"
    [ ! -e "$temporary" ] && [ ! -L "$temporary" ]
    cp "$1" "$temporary"; chmod "$3" "$temporary"; mv "$temporary" "$2"; cmp "$1" "$2"
}
begun=1
rollback() {
    result=$?
    trap - EXIT
    if [ "$result" != 0 ] && [ "$begun" = 1 ]; then
        set +e
        /etc/init.d/S65braillescale stop
        "$root/bin/braillescale" --shutdown
        cp "$backup/original/root-menu.xml" /mnt/profile/appmenu.xml
'''+('        cp "$backup/original/user-menu.xml" /mnt/profile/userprofile/appmenu.xml\n' if m['original_user_menu_sha256'] else '        rm -f /mnt/profile/userprofile/appmenu.xml\n')+''.join('        rm -f '+p+'\n' for p in new)+'''        dbus-send --system --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ReloadConfig >/dev/null
        /usr/bin/monit restart appmenu
    fi
    exit "$result"
}
trap rollback EXIT
'''+''.join('put "$stage/files'+p+'" '+p+' '+format(int(v['mode'],8),'o')+'\n' for p,v in outside.items())+'''sync
dbus-send --system --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ReloadConfig >/dev/null
/etc/init.d/S65braillescale start
/usr/bin/monit restart appmenu
echo 'braillescale installed; networking remains off until Connect.'
'''

def uninstallation_script(m):
    outside=[p for p in m['files'] if not p.startswith(ROOT+'/') and not p.endswith('/appmenu.xml')]
    return '''#!/bin/sh
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin
export PATH
cd /root/braillescale-backup
'''+''.join('[ "$(sha256sum '+p+' | awk \'{print $1}\')" = '+v['sha256']+' ]\n' for p,v in m['files'].items())+'''root='''+ROOT+'''
[ ! -e "$root.disabled" ] && [ ! -L "$root.disabled" ]
/etc/init.d/S65braillescale stop
"$root/bin/braillescale" --shutdown
if awk -v prefix="$root/" 'index($5,prefix)==1 {found=1} END {exit !found}' /proc/self/mountinfo; then
    echo 'Private runtime still has mounts; cleanup required before uninstall.' >&2
    exit 1
fi
cp original/root-menu.xml /mnt/profile/.braillescale-restore.new
chmod 600 /mnt/profile/.braillescale-restore.new
mv /mnt/profile/.braillescale-restore.new /mnt/profile/appmenu.xml
'''+('cp original/user-menu.xml /mnt/profile/userprofile/.braillescale-restore.new\nchmod 600 /mnt/profile/userprofile/.braillescale-restore.new\nmv /mnt/profile/userprofile/.braillescale-restore.new /mnt/profile/userprofile/appmenu.xml\n' if m['original_user_menu_sha256'] else 'rm -f /mnt/profile/userprofile/appmenu.xml\n')+''.join('rm -f '+p+'\n' for p in outside)+'''mv "$root" "$root.disabled"
sync
dbus-send --system --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ReloadConfig >/dev/null
/usr/bin/monit restart appmenu
echo 'braillescale removed from menu/startup; private identity and disabled runtime retained.'
'''

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--menu',type=Path,required=True);p.add_argument('--user-menu',type=Path)
    p.add_argument('--model',required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--samba-archive',type=Path,required=True)
    a=p.parse_args()
    m=build(a.menu.read_bytes(),a.user_menu.read_bytes() if a.user_menu else None,a.model,a.output,a.samba_archive)
    print('Prepared braillescale:',len(m['files']),'files plus private Samba runtime')
