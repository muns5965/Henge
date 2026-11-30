#!/bin/bash
# F3: host/scanout_hook.h (optional scan-out filter, NULL by default): no filter / identity / non-identity synthetic table, padded stride, 3840x2160. Linux, no VM.
# Usage: [CC=cc] tools/scanout-hook-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}; rm -rf "$OUT"; mkdir -p "$OUT"; rc=0
for mode in plain asan; do
  case $mode in plain) F="-O2";; asan) F="-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined";; esac
  $CC -std=gnu11 -Wall -Wextra -Werror -g $F tests/test_scanout_hook.c -o "$OUT/tsh_$mode" 2> "$OUT/tsh_$mode.log" || { echo "FAILED build ($mode)"; head -20 "$OUT/tsh_$mode.log"; rc=1; continue; }
  "$OUT/tsh_$mode" | grep -E "FAIL|INFO|^PASS test_scanout_hook|3840" || rc=1
  "$OUT/tsh_$mode" > /dev/null || rc=1
done
[ $rc = 0 ] && echo "scanout hook OK"
exit $rc
