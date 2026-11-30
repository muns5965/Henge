#!/bin/bash
# The shared picture file sized per resolution (tests/test_frame_shm_size.c over host/frame_shm.c). Linux, no VM. Plain, ASan+UBSan, TSan-free (single thread).
# Usage: [CC=cc] tools/frame-shm-size-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
rc=0
for mode in ${MODES:-plain asan}; do
  case $mode in
    plain) F="-O1";;
    asan)  F="-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined";;
  esac
  echo "=== frame shm size $mode"
  $CC -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -g $F tests/test_frame_shm_size.c host/frame_shm.c -o "$OUT/fss_$mode" 2> "$OUT/fss_$mode.build.log" || { echo "FAILED build ($mode)"; head -20 "$OUT/fss_$mode.build.log"; rc=1; continue; }
  TMPDIR="$OUT" timeout 300 "$OUT/fss_$mode" || rc=1
done
[ $rc = 0 ] && echo "frame shm size OK" || echo "frame shm size FAILED"
exit $rc
