"""Validate an externally supplied notice bundle against the exact APK lock.

Hash validation checks completeness and integrity, not the legal adequacy of text.
The distributor must obtain and review the upstream notices for each package.
"""
import hashlib
import json
from pathlib import Path


def collect_notices(directory, packages):
    directory = Path(directory)
    manifest = directory / 'manifest.json'
    if not manifest.is_file():
        raise ValueError('Samba dependency notice bundle is missing; supply BREAD_SAMBA_NOTICES with reviewed per-package notices')
    data = json.loads(manifest.read_text())
    records = {(p['name'], p['version']): p for p in data['packages']}
    files = {'manifest.json': manifest.read_bytes()}
    for package in packages:
        key = (package['name'], package['version'])
        row = records.get(key)
        if not row or not row.get('files'):
            raise ValueError('Missing dependency notice for ' + '/'.join(key))
        for item in row['files']:
            relative = Path(item['path'])
            source = directory / relative
            if relative.is_absolute() or '..' in relative.parts or not source.resolve().is_relative_to(directory.resolve()):
                raise ValueError('Unsafe dependency notice path')
            content = source.read_bytes()
            if not content or hashlib.sha256(content).hexdigest() != item['sha256']:
                raise ValueError('Dependency notice hash mismatch: ' + item['path'])
            files[relative.as_posix()] = content
    return files
