#!/bin/bash
# hv_pvg_lite_complete stamp contract (monotonic, wrap-aware): tests/test_stamp_complete.c against the REAL devices/pvg_lite.c. Host (Linux) only, no Metal. Usage: tools/stamp-complete-test.sh <build dir>
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT"
for san in "" "-fsanitize=address,undefined"; do
  ${CC:-gcc} -std=gnu11 -D_GNU_SOURCE -O1 -Wall $san -Icore -Ihost -Idevices -I. tests/test_stamp_complete.c devices/pvg_lite.c -lpthread -lm -o "$OUT/t" 2>"$OUT/build.log" || { echo "FAILED build ($san)"; head "$OUT/build.log"; exit 1; }
  ASAN_OPTIONS=detect_leaks=0 "$OUT/t" 2>&1 | tail -1 | tee "$OUT/run.log"; grep -q " 0 failed" "$OUT/run.log" || { echo "FAILED ($san)"; exit 1; }
done
