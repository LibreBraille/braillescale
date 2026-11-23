#!/bin/sh
# Build the pinned, patched tailscaled. Run it in WSL on aarch64, from any directory.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/.." && pwd)
VERSION=1.104.2
COMMIT=e26db7a5797683ec99ad1516c40b628c7f2dfd71
GO_VERSION=1.27.3
SOURCE_SHA256=4c1c806e16507414a1459afcdc399f6a1323c21a1ac90f07bea0465fd8fd7e1d
GO_SHA256=a06e99309dbcbdca1a8ccd2282c3ee146e55930886e26b4f1193269587165f49
case $(uname -sm) in 'Linux aarch64') ;; *) echo 'needs a Linux aarch64 build host for the pinned arm64 Go archive' >&2; exit 1;; esac
df -h "$HERE"
free -m
fetch() {
    if [ ! -f "$2" ]; then curl --fail --location --retry 3 "$1" -o "$2.part"; mv "$2.part" "$2"; fi
    printf '%s  %s\n' "$3" "$2" | sha256sum -c -
}
fetch "https://codeload.github.com/tailscale/tailscale/tar.gz/refs/tags/v$VERSION" "$HERE/tailscale-v$VERSION.tar.gz" "$SOURCE_SHA256"
fetch "https://go.dev/dl/go$GO_VERSION.linux-arm64.tar.gz" "$HERE/go$GO_VERSION.linux-arm64.tar.gz" "$GO_SHA256"
if [ ! -d "$HERE/tailscale-$VERSION" ]; then tar xzf "$HERE/tailscale-v$VERSION.tar.gz" -C "$HERE"; fi
python3 "$HERE/apply-policy.py" "$HERE/tailscale-$VERSION"
mkdir -p "$HERE/toolchain" "$HERE/cache/build" "$HERE/cache/mod" "$ROOT/bin" "$HERE/host" "$HERE/licenses"
if [ ! -x "$HERE/toolchain/go/bin/go" ]; then tar xzf "$HERE/go$GO_VERSION.linux-arm64.tar.gz" -C "$HERE/toolchain"; fi
export GOROOT="$HERE/toolchain/go" PATH="$HERE/toolchain/go/bin:$PATH"
export GOCACHE="$HERE/cache/build" GOMODCACHE="$HERE/cache/mod" GOTOOLCHAIN=local
export GOMAXPROCS=2 CGO_ENABLED=0 GOFLAGS=-mod=readonly
export GOPROXY=https://proxy.golang.org GOSUMDB=sum.golang.org
cd "$HERE/tailscale-$VERSION"
go version
# Let upstream featuretags pick the minimal build, keeping netstack and Serve.
KEEP=cli,netstack,serve,nattraversal,portmapper,unixsocketidentity,dns,health,bakedroots,ipnbus,cachenetmap,connreject,dnsresolvecache
TAGS=$(go run -p 2 ./cmd/featuretags --min --add="$KEEP")
printf '%s\n' "$KEEP" > "$HERE/features-kept.txt"
printf '%s\n' "$TAGS" > "$HERE/build-tags.txt"
LDFLAGS="-s -w -buildid= -X tailscale.com/version.shortStamp=$VERSION -X tailscale.com/version.longStamp=$VERSION-braillescale-serveonly2-ge26db7a57 -X tailscale.com/version.gitCommitStamp=$COMMIT"
GOOS=linux GOARCH=arm GOARM=7 go build -p 2 -trimpath -buildvcs=false -tags "$TAGS" -ldflags "$LDFLAGS" -o "$ROOT/bin/tailscaled" ./cmd/tailscaled
# Ship the CLI as a wrapper script. A hard link would become a second 15 MiB
# copy if packaging on Windows drops links.
cat > "$ROOT/bin/tailscale" <<'EOF'
#!/bin/sh
TS_BE_CLI=1 exec "$(dirname -- "$0")/tailscaled" "$@"
EOF
chmod 755 "$ROOT/bin/tailscale" "$ROOT/bin/tailscaled"
if [ "${BUILD_HOST_PROBE:-1}" = 1 ]; then
    GOOS=linux GOARCH=arm64 go build -p 2 -trimpath -buildvcs=false -tags "$TAGS" -ldflags "$LDFLAGS" -o "$HERE/host/tailscaled" ./cmd/tailscaled
    ln -sf tailscaled "$HERE/host/tailscale"
fi
cp LICENSE "$HERE/licenses/TAILSCALE-LICENSE"
cp "$GOROOT/LICENSE" "$HERE/licenses/GO-LICENSE"
go version -m "$ROOT/bin/tailscaled" > "$HERE/go-build-info.txt"
go list -deps -tags "$TAGS" ./cmd/tailscaled > "$HERE/dependency-packages.txt"
go list -m -json all > "$HERE/dependency-modules.json"
python3 "$HERE/collect-licenses.py"
# The marker is valid only when shipped with this binary and its hash.
printf '%s\n' braillescale-netstack-default-deny-v2 > "$HERE/tailnet-default-deny"
sha256sum "$ROOT/bin/tailscaled" > "$HERE/tailnet-default-deny.sha256"
sha256sum "$ROOT/bin/tailscaled" "$ROOT/bin/tailscale"
wc -c "$ROOT/bin/tailscaled" "$ROOT/bin/tailscale"
