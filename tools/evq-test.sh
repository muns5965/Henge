#!/bin/sh
# core/hv_evq.h host test: plain, ASan+UBSan, TSan. Linux, no VM, no network. Usage: tools/evq-test.sh <outdir>
set -e
OUT=${1:-/tmp/evq-test}; mkdir -p "$OUT"; CC=${CC:-cc}
for mode in plain asan tsan; do
  case $mode in plain) F="-O1";; asan) F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer";; tsan) F="-O1 -g -fsanitize=thread";; esac
  $CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra $F -Icore tests/test_hv_evq.c -o "$OUT/evq_$mode" -lpthread
  echo "== $mode"; "$OUT/evq_$mode"
done
