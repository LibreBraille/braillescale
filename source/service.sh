#!/bin/sh
# Root owns boot registration. --daemon returns before network/service startup;
# the background controller applies the owner's remembered connection choice.
set -eu
APP=/mnt/user/.owner-apps/braillescale
case "${1:-}" in
  start) exec "$APP/bin/controller" --daemon ;;
  stop) exec "$APP/bin/controller" --shutdown ;;
  check) exec "$APP/bin/controller" --self-test ;;
  *) echo 'Use braillescale menu to connect, disconnect, or stop services.' >&2; exit 2 ;;
esac
