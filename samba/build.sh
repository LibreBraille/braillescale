#!/bin/bash
# Reproduce the private ARM package without changing host/vendor libraries.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
test "$(uname -m)" = aarch64 || { echo 'Pinned bootstrap requires Linux aarch64' >&2; exit 1; }
work=$(mktemp -d /tmp/braillescale-samba-build.XXXXXXXX)
echo "Build staging: $work"
python3 "$here/check_sources.py"
mkdir -p "$work/bootstrap"
tar -xzf "$here/downloads/apk-tools-static-3.0.8-r0.apk" -C "$work/bootstrap" sbin/apk.static 2>/dev/null
apk="$work/bootstrap/sbin/apk.static"
"$apk" --keys-dir "$here/keys" verify "$here"/downloads/*.apk
mkdir "$work/rootfs"
mapfile -t packages < <(python3 - "$here/SOURCE.json" "$here" <<'PY'
import json, sys
for p in json.load(open(sys.argv[1]))['packages']:
    if p['name'] not in ('apk-tools-static', 'alpine-keys'):
        print(sys.argv[2] + '/downloads/' + p['filename'])
PY
)
sudo -n "$apk" --root "$work/rootfs" --keys-dir "$here/keys" --arch armv7 --initdb --no-network --no-scripts add "${packages[@]}"
sudo -n env BREAD_SAMBA_NOTICES="${BREAD_SAMBA_NOTICES:-$here/licenses/runtime}" python3 "$here/assemble.py" "$work/rootfs" "$here"
sudo -n chown "$(id -u):$(id -g)" "$here/rootfs.tar.gz" "$here/ELF-ABI.json"
sha256sum "$here/rootfs.tar.gz"
echo 'No device accessed; native ARM probes and memory measurements remain required.'
