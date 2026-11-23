#!/bin/sh
set -eu
cd "$(dirname "$0")"
mode=${1:-host}
case "$mode" in host|test|target) ;; *) echo 'Usage: sh build.sh [host|test|target]' >&2; exit 2;; esac
runtime=${BREAD_APP_RUNTIME:-../cellshock/runtime/bread-app-runtime}
[ -f "$runtime/source/app.h" ] || {
    echo "build.sh: no bread-app-runtime at $runtime; set BREAD_APP_RUNTIME" >&2
    exit 2
}
mkdir -p bin
cc=${CC:-gcc}
flags="-std=gnu11 -O2 -Wall -Wextra -Werror -Isource -I$runtime/source"
if [ "$mode" = target ]; then
    : "${BREAD_TARGET_LIBS:?Set BREAD_TARGET_LIBS to the directory with the device libc.so.6}"
    lib=${BREAD_APP_LIB:-$runtime/../../dist/payload}
    [ -f "$lib/libbread-app.so" ] || { echo "build.sh: no libbread-app.so in $lib; set BREAD_APP_LIB" >&2; exit 2; }
    arm='-mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard -fno-tree-vectorize'
    arm-linux-gnueabihf-gcc $flags -no-pie -nodefaultlibs $arm \
        source/main.c source/ui.c source/control.c source/json.c \
        -L"$lib" -lbread-app -Wl,--enable-new-dtags,-rpath,/opt/lib/bread-app-runtime \
        -Wl,--allow-shlib-undefined -L"$BREAD_TARGET_LIBS" -Wl,-l:libc.so.6 -lgcc -o bin/braillescale
    arm-linux-gnueabihf-gcc $flags -no-pie -nodefaultlibs $arm \
        source/controller.c source/control.c source/json.c source/policy.c \
        -L"$BREAD_TARGET_LIBS" -Wl,-l:libc.so.6 -lgcc -o bin/controller
    exit
fi
$cc $flags -Itests source/ui.c tests/test_ui.c tests/fake_app.c -o bin/test-ui
bin/test-ui
# Build the app against the fake runtime to check that it compiles and links.
$cc $flags -Itests source/main.c source/ui.c source/control.c source/json.c tests/fake_app.c -o bin/braillescale-host
sh tests/control-build.sh
python3 tests/test_package.py
python3 tests/test_network_notices.py
