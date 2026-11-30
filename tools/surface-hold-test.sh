#!/bin/bash
# host/surface_hold.h (hold the last non-black PVG surface). Usage: [CC=cc] tools/surface-hold-test.sh <build dir>
set -u; cd "$(dirname "$0")/.."; OUT=${1:?build dir}; CC=${CC:-cc}; mkdir -p "$OUT"; rc=0
for f in "-O1" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"; do
  $CC -std=gnu11 -Wall -Wextra -Werror -g $f tests/test_surface_hold.c -o "$OUT/sh_t" && "$OUT/sh_t" | grep -E "FAIL|test_surface_hold" || rc=1
done
exit $rc
