#!/usr/bin/env python3
import hashlib
import json
import pathlib
import urllib.request

here = pathlib.Path(__file__).resolve().parent
(here / 'downloads').mkdir(exist_ok=True)
lock = json.loads((here / 'SOURCE.json').read_text())
for item in lock['packages']:
    path = here / 'downloads' / item['filename']
    if not path.exists():
        print('Downloading ' + item['filename'])
        urllib.request.urlretrieve(item['url'], path)
    assert hashlib.sha256(path.read_bytes()).hexdigest() == item['sha256'], path.name
for name, digest in lock['key_sha256'].items():
    assert hashlib.sha256((here / 'keys' / name).read_bytes()).hexdigest() == digest, name
print('PASS: pinned package and trust-key SHA256 values')
