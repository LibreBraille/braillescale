#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export GOROOT="$HERE/toolchain/go" GOCACHE="$HERE/cache/build" GOMODCACHE="$HERE/cache/mod"
export GOTOOLCHAIN=local GOMAXPROCS=2 CGO_ENABLED=0
export TS_LOGS_DIR="$HERE/test-state" TS_NO_LOGS_NO_SUPPORT=true
export PATH="$GOROOT/bin:$PATH"
cd "$HERE/tailscale-1.104.2"
# ipnlocal's test-only syspolicy helpers require counter types even though the
# production package compiles without them.
TAGS=$(cat "$HERE/build-tags.txt" | sed 's/ts_omit_clientmetrics,//;s/ts_omit_syspolicy,//;s/ts_omit_drive,//')
go test -p 2 -tags "$TAGS" -run TestBraillescalePersisted -count=1 -timeout 90s ./ipn/ipnlocal
