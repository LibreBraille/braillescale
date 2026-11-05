#!/bin/sh
set -eu
[ "$(id -u)" = 0 ] || { echo "This fake-toolkit test requires host root (production hook checks UID 0)." >&2; exit 77; }
cd "$(dirname "$0")"
out=$(mktemp -d /tmp/bs-settings-test.XXXXXX)
trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fPIC -shared fake_toolkit.c -o "$out/libfake.so"
cc -std=gnu11 -Wall -Wextra -Werror test_hook.c -L"$out" -lfake -Wl,-rpath,"$out" -o "$out/SystemSettings.vendor"
cc -std=gnu11 -Wall -Wextra -Werror -fPIC -shared hook.c marker.c -DBS_RUN_DIR='"'"$out"'/run"' -ldl -o "$out/hook.so"
EXPECT_DISABLED=1 LD_PRELOAD="$out/hook.so" "$out/SystemSettings.vendor" "$out/run/native-settings.pid"
BS_SETTINGS_HOOK=1 LD_PRELOAD="$out/hook.so" "$out/SystemSettings.vendor" "$out/run/native-settings.pid"
test ! -e "$out/run/native-settings.pid"
