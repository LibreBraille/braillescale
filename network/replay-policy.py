#!/usr/bin/env python3
"""Prove the final tests fail without the two production guards, then restore."""
import pathlib
import subprocess
import tarfile

here = pathlib.Path(__file__).resolve().parent
source = here / "tailscale-1.104.2" / "wgengine/netstack/netstack.go"
patched = source.read_bytes()
with tarfile.open(here / "tailscale-v1.104.2.tar.gz") as archive:
    original = archive.extractfile("tailscale-1.104.2/wgengine/netstack/netstack.go").read()
try:
    source.write_bytes(original)
    result = subprocess.run(["sh", str(here / "test-policy.sh")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
finally:
    source.write_bytes(patched)
(here.parent / "evidence/network-policy-red.txt").write_bytes(result.stdout)
assert result.returncode != 0, "Regression tests unexpectedly pass without policy guards"
for expected in [b"TestBraillescaleTCPFamilies", b"TestBraillescaleUDPDefaultDeny", b"unauthorized backend dial", b"100.64.1.2:873", b"[fd7a:115c:a1e0::123]:873"]:
    assert expected in result.stdout, "Missing expected red evidence: " + repr(expected)
print("Red replay confirmed: unpatched TCP IPv4/IPv6 and UDP fallback violate policy")
