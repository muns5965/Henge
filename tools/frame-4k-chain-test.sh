#!/bin/bash
# One 3840x2160 picture through display_buf -> shared file -> g7_frame.bin, and a 3 s publisher/reader contention run at 4K (tests/test_4k_chain.c). Linux, no VM.
# Usage: [CC=cc] tools/frame-4k-chain-test.sh <build dir>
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
  echo "=== 4K chain $mode"
  $CC -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -g $F tests/test_4k_chain.c host/display_buf.c host/frame_shm.c -lpthread -o "$OUT/c4k_$mode" 2> "$OUT/c4k_$mode.build.log" || { echo "FAILED build ($mode)"; head -20 "$OUT/c4k_$mode.build.log"; rc=1; continue; }
  D=$(mktemp -d "$OUT/c4k_${mode}_XXXXXX")
  timeout 300 "$OUT/c4k_$mode" "$D" || rc=1
  rm -rf "$D"
done
[ $rc = 0 ] && echo "4K chain OK" || echo "4K chain FAILED"
exit $rc
