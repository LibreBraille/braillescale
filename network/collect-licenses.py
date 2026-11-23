#!/usr/bin/env python3
"""Copy license and notice files for every linked module, including nested ones."""
import hashlib
import json
import pathlib
import shutil

here = pathlib.Path(__file__).resolve().parent
licenses = here / "licenses"
licenses.mkdir(exist_ok=True)
rows = []
for line in (here / "go-build-info.txt").read_text().splitlines():
    fields = line.split()
    if not fields or fields[0] != "dep":
        continue
    module, version = fields[1:3]
    escaped = "".join("!" + c.lower() if c.isupper() else c for c in module)
    folder = here / "cache" / "mod" / (escaped + "@" + version)
    out = licenses / (module.replace("/", "__") + "@" + version)
    out.mkdir(exist_ok=True)
    found = []
    for path in sorted(folder.iterdir()):
        if path.is_file() and path.name.upper().split(".")[0] in {
            "LICENSE", "LICENCE", "COPYING", "COPYRIGHT", "NOTICE", "PATENTS", "AUTHORS"
        }:
            shutil.copyfile(path, out / path.name)
            found.append({"name": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
    if not found:
        raise SystemExit("Missing root license for " + module)
    rows.append({"module": module, "version": version, "files": found})
# A linked package inside the main module can carry its own third-party
# license, as tempfork/spf13/cobra does. Walk up from each linked package and
# collect any notices found, since the module root notice may not cover them.
source = here / 'tailscale-1.104.2'
seen = set()
for package in (here / 'dependency-packages.txt').read_text().splitlines():
    if not package.startswith('tailscale.com/'):
        continue
    directory = source / package[len('tailscale.com/'):]
    while directory != source and directory.is_relative_to(source):
        if directory.is_dir() and directory not in seen:
            seen.add(directory)
            found = []
            relative = directory.relative_to(source).as_posix()
            module = 'tailscale.com/' + relative
            out = licenses / (module.replace('/', '__') + '@v1.104.2')
            for path in sorted(directory.iterdir()):
                if path.is_file() and path.name.upper().split('.')[0] in {
                    'LICENSE', 'LICENCE', 'COPYING', 'COPYRIGHT', 'NOTICE', 'PATENTS', 'AUTHORS'
                }:
                    out.mkdir(exist_ok=True)
                    shutil.copyfile(path, out / path.name)
                    found.append({'name': path.name, 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()})
            if found:
                rows.append({'module': module, 'version': 'v1.104.2', 'files': found})
        directory = directory.parent
(licenses / "MANIFEST.json").write_text(json.dumps(rows, indent=2) + "\n")
print("Collected licenses for", len(rows), "linked modules")
