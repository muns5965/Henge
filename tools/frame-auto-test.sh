#!/bin/bash
# D45: the continuous-presentation policy (host/frame_auto.h) through a fake guest, the real display_buf + shared file + g7_frame.bin writer and a fake consumer (tests/test_frame_auto.c). Linux, no VM. Plain and ASan+UBSan.
# Usage: [CC=cc] tools/frame-auto-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}; mkdir -p "$OUT"; rc=0
for mode in plain asan; do
  case $mode in plain) F="-O1";; asan) F="-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined";; esac
  $CC -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -g $F tests/test_frame_auto.c host/display_buf.c host/frame_shm.c -lpthread -o "$OUT/tfa_$mode" 2> "$OUT/tfa_$mode.build.log" || { echo "FAILED build ($mode)"; head -20 "$OUT/tfa_$mode.build.log"; rc=1; continue; }
  P=$(mktemp -d "$OUT/priv.XXXX"); ASAN_OPTIONS=detect_leaks=0 timeout 60 "$OUT/tfa_$mode" "$P" > "$OUT/tfa_$mode.out" 2>&1 || { echo "FAILED run ($mode)"; grep -a FAIL "$OUT/tfa_$mode.out" | head; rc=1; }
  echo "$mode: $(grep -c '^PASS' "$OUT/tfa_$mode.out") passed, $(grep -c '^FAIL' "$OUT/tfa_$mode.out") failed"
  rm -rf "$P"
done
exit $rc
