#!/usr/bin/env python3
"""Fetch only hash-pinned dependency archives; never install packages."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import urllib.request

BASE = Path(__file__).resolve().parent
LOCK = 'upstream.lock.json'
DESTINATION = 'sources'

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive-dir', type=Path, help='use existing archives instead of downloading')
    parser.add_argument('--verify-only', action='store_true', help='verify without copying or fetching')
    args = parser.parse_args()
    packages = json.loads((BASE / LOCK).read_text())
    entries = packages.items() if isinstance(packages, dict) else ((p['filename'], p) for p in packages)
    destination = BASE / DESTINATION
    for name, item in entries:
        archive = (args.archive_dir or destination) / name
        if not archive.is_file():
            if args.verify_only or args.archive_dir:
                raise SystemExit('Missing pinned archive: ' + str(archive))
            destination.mkdir(parents=True, exist_ok=True)
            temporary = archive.with_suffix(archive.suffix + '.part')
            urllib.request.urlretrieve(item['url'], temporary)
            with temporary.open('rb') as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != item['sha256']:
                    temporary.unlink()
                    raise SystemExit('Dependency hash mismatch: ' + name)
            temporary.replace(archive)
        with archive.open('rb') as stream:
            actual = hashlib.file_digest(stream, 'sha256').hexdigest()
        if actual != item['sha256']:
            raise SystemExit('Dependency hash mismatch: ' + name)
        if args.archive_dir and not args.verify_only:
            destination.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(archive, destination / name)
        print('Verified ' + name)

if __name__ == '__main__':
    main()
