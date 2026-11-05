#!/usr/bin/env python3
"""Apply only to the exact pinned source, or verify an already patched tree."""
import hashlib
import json
import pathlib
import subprocess
import sys

here = pathlib.Path(__file__).resolve().parent
source = pathlib.Path(sys.argv[1])
manifest = json.loads((here / "policy-manifest.json").read_text())
patch = (here / "serve-only.patch").read_bytes()
assert hashlib.sha256(patch).hexdigest() == manifest["patch_sha256"], "patch checksum mismatch"
states = []
for item in manifest["files"]:
    path = source / item["path"]
    actual = hashlib.sha256(path.read_bytes()).hexdigest() if path.exists() else None
    if actual == item["patched_sha256"]:
        states.append("patched")
    elif actual == item["original_sha256"]:
        states.append("original")
    else:
        raise SystemExit("Refusing unexpected source content: " + str(path))
if set(states) == {"original"}:
    subprocess.run(["patch", "-p1", "--batch", "--forward"], cwd=source, input=patch, check=True)
elif set(states) != {"patched"}:
    raise SystemExit("Refusing partly patched source tree")
for item in manifest["files"]:
    assert hashlib.sha256((source / item["path"]).read_bytes()).hexdigest() == item["patched_sha256"]
print("Verified policy:", manifest["policy"])
