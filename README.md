# braillescale

An experimental native braille interface and supervisor for a private Tailscale userspace network and Samba file sharing on HumanWare 2.6-era firmware. The repository contains authored C/control/configuration/build sources and a checked Tailscale policy patch. Physical-device compatibility and production readiness are not established by host tests.

Build the UI, supervisor, stat helper and portable tests on Linux with GCC, Python 3, pkg-config and D-Bus development headers:

```sh
sh build.sh host
# Optional fake-toolkit test; requires host root because the hook itself checks UID 0:
sudo -n sh settings/test_hook.sh
```

Host mode runs UI, trusted-resume, control, policy, controller transport, stat and offline packaging checks. `test` is an alias. The optional root test uses a fake toolkit in a temporary directory. `tests/test_controller_runtime.py` is a separate root-only disposable-chroot suite; it does not contact a device. Samba launcher tests can be run individually with Python (`samba/test_launch_hostname.py`, `test_launch_mounts.py`, `test_owned_pids.py`). Generated test executables are ignored.

```sh
BREAD_TARGET_LIBS=/path/to/compatible/arm-libs sh build.sh target
```

Target mode requires arm-linux-gnueabihf GCC/binutils, compatible ARM hard-float `libc.so.6`/`libdl.so.2`, and D-Bus headers. It targets Cortex-A5/VFPv3-D16. Firmware libraries are not distributed. `shared/shell/` is the minimal MIT-licensed original braille-shell input/lifecycle snapshot, with original hashes and a notice; it is not a dependency on the extraction workspace.

`network/SOURCE.json` locks Tailscale 1.104.2 (commit e26db7a5797683ec99ad1516c40b628c7f2dfd71), its archive hash, and Go 1.27.3. On Linux aarch64, `sh network/build.sh` fetches both, verifies SHA256, applies only the exact `policy-manifest.json` source state, and builds ARM binaries with upstream go.sum/module integrity checks. The authored patch disables unapproved netstack loopback fallback and keeps persisted Serve mappings inactive until authorized afresh. `sh network/test-policy.sh` and `sh network/test-startup.sh` need that fetched toolchain/source/module cache. They are not part of the portable C check. This pinned toolchain is a historical build input.

`samba/SOURCE.json` pins Alpine APK versions, download URLs, SHA256 values, public signing keys, licenses, and upstream source commits. `python3 samba/check_sources.py` downloads and hash-checks the exact APKs. `bash samba/build.sh` verifies signatures and assembles a private ARM runtime using a disposable root tree; it requires Linux aarch64 and host sudo. It packages Alpine's pinned build, rather than claiming to compile Samba from upstream. Rebuilding that dependency from source requires the per-package `source_commit` aports recipe and its source inputs. `python3 samba/fetch-sources.py` retrieves the independently pinned Samba 4.23.10 source/signature/public key; `sh samba/verify_upstream.sh` verifies the signature. Old package URLs may become unavailable; matching hash-verified archives can be supplied locally. No APKs, toolchain executables, rootfs, private keys or credentials are distributed here.

`settings/` contains only authored ABI declarations, hook/marker code, launch template and fake-toolkit test. Its target build requires `BREAD_TARGET_LIBS` and `BREAD_SETTINGS_VENDOR_SHA256` for a separately obtained compatible executable. The template additionally pins two observed toolkit library hashes. No firmware executable or disassembly is included; other firmware builds need separate compatibility work.

`source/control.h` documents the root-only Unix socket protocol at `/run/braillescale/control.sock`: fixed-size same-build requests/snapshots, bounded fields, and passwords transmitted over the socket instead of argv. `source/platform.c` uses the shared shell firmware adapter and a separate app identity. The controller retains explicit network/sharing choices and exposes Tailscale LocalAPI status; `source/policy.c` validates forwarding/mount/password policy. `package_app.py` creates offline menu payloads after all required target/network/Samba artifacts are built; it does not deploy them.

First-party code/helpers use the root MIT license. Tailscale and Go retain BSD notices under `network/licenses/`; module notices remain attached to their owners. Samba is GPL-3.0-or-later, with its full COPYING in `samba/licenses/`; other runtime packages retain the licenses recorded in `samba/SOURCE.json`. The MIT license does not relicense upstream components. Dependency pins make no present support/security-status claim.

Binary distribution additionally requires `BREAD_SAMBA_NOTICES` pointing to a reviewed notice bundle. Its `manifest.json` contains `packages` records with exact `name`, `version`, and nonempty `files` lists (`path`, `sha256`) for every package in `samba/SOURCE.json`. Paths are relative to that bundle. Assembly preserves upstream `/usr/share/doc` and license directories; assembly and payload packaging both refuse an incomplete notice bundle. The repository currently retains Samba's COPYING, but does not claim to supply every dependency copyright notice. Obtain and review those notices before building a distributable runtime; hash checks verify integrity/completeness, not legal adequacy.
