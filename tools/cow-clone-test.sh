#!/bin/bash
# host/cow_clone.h (verification of a copy-on-write clone folder) + the descriptor-based cow disk, plain and under ASan/UBSan. Linux, temporary directories.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT"
CC=${CC:-gcc}
W="-std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Wno-format-truncation -Icore -Ihost -Idevices"
for san in "" "-fsanitize=address,undefined"; do
  tag=$(echo "$san" | tr -c 'a-z' '_')
  $CC $W $san tests/test_cow_clone.c host/disk.c -lpthread -o "$OUT/t$tag" 2> "$OUT/build$tag.log" || { echo "FAILED build ($san)"; head -30 "$OUT/build$tag.log"; exit 1; }
  "$OUT/t$tag" > "$OUT/run$tag.log" 2>&1; rc=$?
  grep -c '^PASS' "$OUT/run$tag.log" | sed "s/^/passes ($san): /"
  grep -E '^FAIL|ERROR' "$OUT/run$tag.log" | head
  [ $rc -eq 0 ] && tail -1 "$OUT/run$tag.log" | grep -q "COW-CLONE OK" || { echo "FAILED run ($san)"; tail -20 "$OUT/run$tag.log"; exit 1; }
done
echo "COW CLONE TEST OK"
