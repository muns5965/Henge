#!/bin/bash
# The runner's input-to-picture latency probe (host/g7_lat.h) on synthetic times (tests/test_g7_lat.c). Nothing runs on a device. Usage: [CC=cc] tools/g7-lat-test.sh [build dir]
set -u
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d)}; CC=${CC:-cc}; mkdir -p "$OUT"
$CC -std=gnu11 -Wall -Wextra -Werror -O1 -g tests/test_g7_lat.c -o "$OUT/test_g7_lat" 2> "$OUT/build.log" || { echo "FAILED  build test_g7_lat"; head -20 "$OUT/build.log"; exit 1; }
"$OUT/test_g7_lat" | tee "$OUT/run.log" | grep -E "FAIL|G7LAT"
grep -q "^G7LAT OK" "$OUT/run.log"
