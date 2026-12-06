#!/bin/bash
# One vectored host I/O per request vs the per-segment path (tests/test_disk_vec.c): randomized equivalence with EINTR / short-transfer injection, virtio-blk handle(), cow ordering,
# and the syscall count per request. Linux, any compiler; plain, then ASan/UBSan, then TSan is not needed (no threads here).
# Usage: [CC=cc] tools/disk-vec-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; rm -rf "$OUT"; mkdir -p "$OUT"
CC=${CC:-gcc}
W="-std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Icore -Ihost -Idevices"
for san in "" "-fsanitize=address,undefined"; do
  tag=$(echo "$san" | tr -c 'a-z' '_')
  $CC $W $san tests/test_disk_vec.c host/disk.c -lpthread -o "$OUT/t$tag" 2> "$OUT/build$tag.log" || { echo "FAILED build ($san)"; head -30 "$OUT/build$tag.log"; exit 1; }
  "$OUT/t$tag" > "$OUT/run$tag.log" 2>&1; rc=$?
  echo "passes ($san): $(grep -c '^PASS' "$OUT/run$tag.log")  failures: $(grep -c '^FAIL' "$OUT/run$tag.log")"
  grep -E '^FAIL|ERROR' "$OUT/run$tag.log" | head
  grep MEASURED "$OUT/run$tag.log" | head -4
  [ $rc -eq 0 ] && tail -1 "$OUT/run$tag.log" | grep -q "DISK-VEC OK" || { echo "FAILED run ($san)"; tail -20 "$OUT/run$tag.log"; exit 1; }
done
echo "DISK VEC TEST OK"
