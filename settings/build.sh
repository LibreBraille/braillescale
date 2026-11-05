#!/bin/sh
set -eu
cd "$(dirname "$0")"
: "${BREAD_TARGET_LIBS:?Set compatible ARM hard-float libc/libdl directory}"
: "${BREAD_SETTINGS_VENDOR_SHA256:?Set SHA256 of the exact compatible SystemSettings executable}"
[ "${#BREAD_SETTINGS_VENDOR_SHA256}" = 64 ] || { echo 'Expected 64 hex SHA256 characters' >&2; exit 2; }
case "$BREAD_SETTINGS_VENDOR_SHA256" in *[!a-fA-F0-9]*) echo 'Expected hex SHA256' >&2; exit 2;; esac
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -Wall -Wextra -Werror -fPIC -shared -funwind-tables \
    -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard -fno-tree-vectorize -nodefaultlibs \
    hook.c marker.c -L"$BREAD_TARGET_LIBS" -Wl,-l:libdl.so.2 -Wl,-l:libc.so.6 -lgcc \
    -Wl,-z,relro,-z,now -o libbraillescale-settings.so
hook_hash=$(sha256sum libbraillescale-settings.so | cut -d' ' -f1)
sed -e "s/@VENDOR_SHA256@/$BREAD_SETTINGS_VENDOR_SHA256/g" -e "s/@HOOK_SHA256@/$hook_hash/g" launch.sh.in > launch.sh
sh -n launch.sh
