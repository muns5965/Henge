#!/bin/bash
# host/surface_hold.h (hold the last non-black PVG surface) and host/display_policy.h (which picture is shown). Usage: [CC=cc] tools/surface-hold-test.sh <build dir>
set -u; cd "$(dirname "$0")/.."; OUT=${1:?build dir}; CC=${CC:-cc}; mkdir -p "$OUT"; rc=0
for f in "-O1" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"; do
  for t in surface_hold display_policy; do
    $CC -std=gnu11 -Wall -Wextra -Werror -g $f tests/test_$t.c -o "$OUT/$t.t" || { rc=1; continue; }
    "$OUT/$t.t" > "$OUT/$t.log"; r=$?; grep -E "FAIL|PASS" "$OUT/$t.log"
    [ $r -eq 0 ] && grep -q "^PASS test_$t" "$OUT/$t.log" && ! grep -q "^FAIL" "$OUT/$t.log" || rc=1
  done
done
exit $rc
