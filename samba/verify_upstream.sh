#!/bin/sh
set -eu
cd "$(dirname "$0")"
python3 fetch-sources.py "$@"
work=$(mktemp -d /tmp/braillescale-samba-gpg.XXXXXXXX)
trap 'rm -rf "$work"' EXIT
chmod 700 "$work"
gpg --homedir "$work" --import sources/samba-pubkey.asc
gzip -dc sources/samba-4.23.10.tar.gz | gpg --homedir "$work" --verify sources/samba-4.23.10.tar.asc -
