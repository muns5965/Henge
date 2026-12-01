#!/bin/bash
# host/cow_clone.h (verification of a copy-on-write clone folder) + the descriptor-based cow disk, plain and under ASan/UBSan. Linux, temporary directories.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT"
CC=${CC:-gcc}
# the real cow_tool program (the one the app ships) is run by the test through COW_TOOL
COW_WARN=-Wno-format-truncation bash tools/cow-tool-build.sh "$OUT/tool" > "$OUT/tool-build.log" 2>&1 || { echo "FAILED build (cow_tool)"; cat "$OUT/tool-build.log"; exit 1; }
export COW_TOOL="$PWD/$OUT/tool/cow_tool"; case "$OUT" in /*) export COW_TOOL="$OUT/tool/cow_tool";; esac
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
