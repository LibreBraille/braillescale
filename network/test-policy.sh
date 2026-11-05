#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export GOROOT="$HERE/toolchain/go" GOCACHE="$HERE/cache/build" GOMODCACHE="$HERE/cache/mod"
export GOTOOLCHAIN=local GOMAXPROCS=2 CGO_ENABLED=0
export TS_LOGS_DIR="$HERE/test-state" TS_NO_LOGS_NO_SUPPORT=true
export PATH="$GOROOT/bin:$PATH"
cd "$HERE/tailscale-1.104.2"
TAGS=$(cat "$HERE/build-tags.txt")
if [ "${POLICY_METRICS:-0}" = 1 ]; then
    # Upstream's full suite asserts clientmetric counters. Enable only that
    # instrumentation for its suite; production keeps clientmetrics omitted.
    TAGS=$(printf '%s' "$TAGS" | sed 's/ts_omit_clientmetrics,//')
fi
go test -p 2 -tags "$TAGS" -run "${POLICY_TEST_RUN:-TestAcceptTCPLoopbackForwardVsRST|TestBraillescale}" -count=1 -timeout 90s ./wgengine/netstack
