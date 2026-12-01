#!/bin/bash
# host/disk_cow.c + the HvDisk cow path (tests/test_disk_cow.c) in a temporary directory, plain and under ASan/UBSan, then TSan for the thread test. Linux, any compiler.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT"
CC=${CC:-gcc}
W="-std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Icore -Ihost -Idevices"
SRC="tests/test_disk_cow.c host/disk.c"
for san in "" "-fsanitize=address,undefined" "-fsanitize=thread"; do
  tag=$(echo "$san" | tr -c 'a-z' '_')
  $CC $W $san $SRC -lpthread -o "$OUT/t$tag" 2> "$OUT/build$tag.log" || { echo "FAILED build ($san)"; head -30 "$OUT/build$tag.log"; exit 1; }
  "$OUT/t$tag" > "$OUT/run$tag.log" 2>&1; rc=$?
  grep -c '^PASS' "$OUT/run$tag.log" | sed "s/^/passes ($san): /"
  grep -E '^FAIL|ERROR|WARNING: ThreadSanitizer' "$OUT/run$tag.log" | head
  [ $rc -eq 0 ] && tail -1 "$OUT/run$tag.log" | grep -q "DISK-COW OK" || { echo "FAILED run ($san)"; tail -20 "$OUT/run$tag.log"; exit 1; }
done
echo "DISK COW TEST OK"
