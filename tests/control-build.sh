#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
cc=${CC:-gcc}
flags='-std=gnu11 -O2 -Wall -Wextra -Werror -Isource'
$cc $flags tests/test_control.c source/control.c source/json.c source/policy.c -o tests/control-tests
tests/control-tests
$cc $flags tests/test_policy.c source/policy.c source/json.c source/control.c -o tests/policy-tests
tests/policy-tests
$cc $flags source/controller.c source/control.c source/json.c source/policy.c -o tests/controller-host
python3 tests/test_controller.py
