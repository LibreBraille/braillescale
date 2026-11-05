#!/bin/sh
set -eu
cd "$(dirname "$0")"
mode=${1:-host}
case "$mode" in host|test|target) ;; *) echo 'Usage: sh build.sh [host|test|target]' >&2; exit 2;; esac
mkdir -p bin
cc=${CC:-gcc}
flags='-std=gnu11 -O2 -Wall -Wextra -Werror'
if [ "$mode" = target ]; then
    : "${BREAD_TARGET_LIBS:?Set BREAD_TARGET_LIBS to compatible ARM hard-float libc/libdl}"
    arm_flags='-mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard -fno-tree-vectorize'
    arm-linux-gnueabihf-gcc $flags -no-pie -nodefaultlibs $arm_flags -Isource -Ishared/shell $(pkg-config --cflags dbus-1) \
        source/main.c source/ui.c source/platform.c source/control.c source/json.c shared/shell/input.c \
        -L"$BREAD_TARGET_LIBS" -Wl,-l:libc.so.6 -Wl,-l:libdl.so.2 -lgcc -o bin/braillescale
    arm-linux-gnueabihf-gcc $flags -no-pie -nodefaultlibs $arm_flags -Isource source/controller.c source/control.c source/json.c source/policy.c \
        -L"$BREAD_TARGET_LIBS" -Wl,-l:libc.so.6 -lgcc -o bin/controller
    sh samba/build_stat.sh target
    exit
fi
$cc $flags -Isource source/ui.c tests/test_ui.c -o bin/test-ui
bin/test-ui
$cc $flags -Isource -Ishared/shell $(pkg-config --cflags dbus-1) tests/test_resume.c $(pkg-config --libs dbus-1) -ldl -o bin/test-resume
bin/test-resume
$cc $flags -Isource -Ishared/shell $(pkg-config --cflags dbus-1) source/main.c source/ui.c source/platform.c source/control.c source/json.c shared/shell/input.c -ldl -o bin/braillescale-host
sh tests/control-build.sh
sh samba/build_stat.sh host
python3 tests/test_package.py
python3 tests/test_network_notices.py
