#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p bin
if [ "${1:-host}" = target ]; then
    : "${BREAD_TARGET_LIBS:?Set BREAD_TARGET_LIBS to compatible ARM hard-float libc}"
    arm-linux-gnueabihf-gcc -std=gnu11 -O2 -Wall -Wextra -Werror -I../source \
        -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard -fno-tree-vectorize -no-pie -nodefaultlibs \
        bs_stat.c -L"$BREAD_TARGET_LIBS" -Wl,-l:libc.so.6 -lgcc -o bin/bs-stat
else
    ${CC:-gcc} -std=gnu11 -O2 -Wall -Wextra -Werror -I../source bs_stat.c -o bin/bs-stat-host
    python3 test_stat.py
fi
