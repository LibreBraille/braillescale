# braillescale

Tailscale networking for HumanWare braille readers rooted with
[Cellshock](https://github.com/LibreBraille/cellshock). It adds a braillescale item to the
reader's menu. From there you can join your tailnet and see whether SSH is available over
Tailscale.

The menu app uses the reader's own lists, dialogs and document reader through Cellshock's
`bread-app-runtime`. It has not been tested on a reader since it moved to the widget runtime.

## Requirements

- A Cellshock reader with `bread-app-runtime` 0.3-2 or later (the widget runtime, ABI 2) and
  `bread-menuext`. These currently support Braille Reader 2.6.0 and NLS eReader 3.0.1 and 3.1.0.
- A Tailscale account.

## Using it

The main list shows the connection status, then connect, the SSH status and help. Depending on
the state, connect reads sign in, cancel connection or disconnect instead.

- Connect starts Tailscale. The first time, it opens a sign-in screen. There you can read the
  link in computer braille, or save it as a text file to internal storage, a USB drive or an SD
  card and open it on another device. The saved files are deleted after you sign in.
- SSH is forwarded over Tailscale only when devDebug is enabled for the reader. You still need
  your SSH key on it.
- Leaving the app keeps braillescale connected. Disconnect stops its networking. The reader
  remembers whether you left it connected across restarts.

## How it works

- `bin/braillescale` is the menu app. It runs as a daemon from boot, started by
  `/opt/etc/init.d/S80braillescale` through `bread-app-run`, and is registered with
  `bread-menu` as activity 1010.
- `bin/controller` is a root supervisor that the app starts on first use. It runs
  `tailscaled` in userspace networking mode, and opens nothing on the tailnet except port 22
  when devDebug allows it. It talks to the app over a root-only socket at
  `/run/braillescale/control.sock`; the protocol is in `source/control.h`. `source/policy.c`
  checks the forwarding and where sign-in files may be written.
- Settings and the Tailscale identity live in `/mnt/profile/braillescale`. Removing the package
  leaves them there.

## Building

All builds run on Linux. The app needs the runtime's headers, so set `BREAD_APP_RUNTIME` to a
`bread-app-runtime` directory from Cellshock's `runtime-widgets` branch. It defaults to
`../cellshock/runtime/bread-app-runtime`.

Host tests need GCC and Python 3:

```sh
sh build.sh host
```

That runs the UI tests against a fake runtime (`tests/fake_app.c`) and the control, policy,
controller and packaging tests. `tests/test_controller_runtime.py` needs root and a disposable
chroot.

The ARM build needs `arm-linux-gnueabihf-gcc`, the reader's `libc.so.6` and a built
`libbread-app.so`:

```sh
BREAD_TARGET_LIBS=/path/to/device/libs BREAD_APP_LIB=/path/to/cellshock/dist/payload sh build.sh target
```

It targets the Cortex-A5 with VFPv3-D16. This repository includes no firmware libraries.

`network/SOURCE.json` pins Tailscale 1.104.2 and Go 1.27.3 with their hashes.
`sh network/build.sh` (Linux aarch64) fetches and checks both, applies the policy patch and
builds the ARM binaries. The patch turns off netstack's loopback fallback and keeps saved Serve
mappings inactive until they are authorized again. `network/test-policy.sh` and
`network/test-startup.sh` use that build's toolchain and module cache.

After those builds, `python3 package_app.py` writes `dist/braillescale_<version>_armv7-3.2.ipk`.

## Licenses

braillescale's own code is MIT (`LICENSE`). Tailscale and Go keep their BSD licenses, in
`network/licenses/`.
