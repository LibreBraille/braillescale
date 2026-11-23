"""Build the braillescale opkg package for Cellshock readers."""
from pathlib import Path, PurePosixPath
import argparse
import gzip
import io
import tarfile

BASE = Path(__file__).resolve().parent
VERSION = '0.3-1'
ARCHITECTURE = 'armv7-3.2'
ROOT = 'opt/lib/braillescale'
ACTIVITY = 1010
SERVICE = 'braillescale'
EXEC = f'/opt/bin/bread-app-run /{ROOT}/bin/braillescale --daemon'
BREAD_MENU = '/opt/lib/bread-menuext/bread-menu'
REGISTRY = 'opt/etc/bread-menu/apps.d/braillescale.conf'
INIT = 'opt/etc/init.d/S80braillescale'

# bread-menu reads this to add the menu row, the launcher and the D-Bus policy for
# com.humanware.app.braillescale. source/main.c opens the same activity and service.
CONF = ''.join(line + '\n' for line in (
    f'id={ACTIVITY}', f'app_id=org.bread.menutest.{ACTIVITY}', 'name=braillescale',
    f'exec={EXEC}', 'menu=braillescale', f'service={SERVICE}')).encode()

INIT_SCRIPT = f'''#!/bin/sh
# Starts the menu app at boot. The app starts the controller, which restores the
# connection if the user left it connected.
set -eu
root=/{ROOT}
case "${{1:-start}}" in
    start) /opt/bin/bread-app-run "$root/bin/braillescale" --daemon ;;
    stop)
        "$root/bin/braillescale" --shutdown >/dev/null 2>&1 || :
        if [ -f /run/braillescale.pid ]; then
            /sbin/start-stop-daemon -K -q --oknodo --retry TERM/3/KILL/1 \\
                -p /run/braillescale.pid --exec "$root/bin/braillescale"
        fi ;;
    restart) "$0" stop; "$0" start ;;
    *) echo 'Usage: S80braillescale {{start|stop|restart}}' >&2; exit 2 ;;
esac
'''.encode()

GUARD = b'''#!/bin/sh
set -eu
[ -z "${IPKG_INSTROOT:-${OPKG_INSTROOT:-}}" ] || exit 0
'''
POSTINST = GUARD + f'''root=/{ROOT}
# These checks start nothing and register nothing.
"$root/bin/braillescale" --probe
"$root/bin/controller" --self-test
"$root/bin/tailscaled" --version >/dev/null
status=0
/bin/sh {BREAD_MENU} sync --require {SERVICE} || status=$?
case "$status" in
    0) ;;
    3) echo 'braillescale: the root filesystem is read-only; the menu entry is added at the next boot.' >&2 ;;
    *) echo "braillescale: menu registration failed (bread-menu exit $status)." >&2; exit 1 ;;
esac
/{INIT} start
echo 'braillescale installed; networking stays off until you choose connect.'
'''.encode()
PRERM = GUARD + f'''/{INIT} stop
case "${{1:-}}" in upgrade) exit 0 ;; esac
conf=/{REGISTRY}
if [ -e "$conf" ] || [ -L "$conf" ]; then mv -f "$conf" "$conf.removing"; fi
status=0
/bin/sh {BREAD_MENU} sync --require {SERVICE} || status=$?
case "$status" in
    0|3)
        rm -f "$conf.removing"
        [ "$status" = 0 ] || echo 'braillescale: the root filesystem is read-only; the menu entry is removed at the next boot.' >&2 ;;
    *)
        if [ -e "$conf.removing" ] || [ -L "$conf.removing" ]; then mv -f "$conf.removing" "$conf"; fi
        echo "braillescale: menu removal failed (bread-menu exit $status)." >&2
        exit 1 ;;
esac
echo 'braillescale removed. Its Tailscale identity and settings stay in /mnt/profile/braillescale.'
'''.encode()


def tar_info(name, mode, size=0, kind=tarfile.REGTYPE):
    info = tarfile.TarInfo('./' + name)
    info.type, info.mode, info.size, info.mtime = kind, mode, size, 0
    info.uid = info.gid = 0
    info.uname = info.gname = ''
    return info


def archive(files):
    """Return a deterministic gzip tar of FILES ({path: (data, mode)})."""
    output = io.BytesIO()
    with tarfile.open(fileobj=output, mode='w', format=tarfile.GNU_FORMAT) as tar:
        directories = {str(parent) for name in files for parent in PurePosixPath(name).parents if str(parent) != '.'}
        for directory in sorted(directories):
            tar.addfile(tar_info(directory + '/', 0o755, kind=tarfile.DIRTYPE))
        for name, (data, mode) in sorted(files.items()):
            tar.addfile(tar_info(name, mode, len(data)), io.BytesIO(data))
    return gzip.compress(output.getvalue(), compresslevel=9, mtime=0)


def payload_files():
    """Return every packaged file. The binaries must already be built."""
    def read(relative):
        data = (BASE / relative).read_bytes()
        return data.replace(b'\r\n', b'\n') if relative.endswith(('.sh', '.md')) else data
    files = {
        REGISTRY: (CONF, 0o644),
        INIT: (INIT_SCRIPT, 0o755),
        ROOT + '/README.md': (read('README.md'), 0o644),
        ROOT + '/LICENSE': (read('LICENSE'), 0o644),
        ROOT + '/network/SOURCE.json': (read('network/SOURCE.json'), 0o644),
        ROOT + '/network/tailnet-default-deny': (read('network/tailnet-default-deny'), 0o644),
        ROOT + '/network/tailnet-default-deny.sha256': (read('network/tailnet-default-deny.sha256'), 0o644),
    }
    # No Tailscale identity or SSH host key is packaged. The controller
    # creates its state directory, mode 0700, on first use.
    for name in ['braillescale', 'controller', 'tailscaled', 'tailscale']:
        files[ROOT + '/bin/' + name] = (read('bin/' + name), 0o755)
    for local in sorted((BASE / 'network/licenses').rglob('*')):
        if local.is_file():
            relative = local.relative_to(BASE / 'network/licenses').as_posix()
            files[ROOT + '/licenses/network/' + relative] = (local.read_bytes(), 0o644)
    return files


def build_ipk(output):
    files = payload_files()
    control = f'''Package: braillescale
Version: {VERSION}
Architecture: {ARCHITECTURE}
Section: net
Priority: optional
Maintainer: LibreBraille
Depends: bread-app-runtime (>= 0.3-2), bread-menuext (>= 0.2-1)
Description: Tailscale networking for Cellshock braille readers.
Installed-Size: {sum(len(data) for data, _ in files.values())}
'''.encode()
    scripts = {'control': (control, 0o644), 'postinst': (POSTINST, 0o755), 'prerm': (PRERM, 0o755)}
    package = archive({'debian-binary': (b'2.0\n', 0o644),
                       'control.tar.gz': (archive(scripts), 0o644),
                       'data.tar.gz': (archive(files), 0o644)})
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(package)
    return output


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=BASE / f'dist/braillescale_{VERSION}_{ARCHITECTURE}.ipk')
    print(build_ipk(parser.parse_args().output))
