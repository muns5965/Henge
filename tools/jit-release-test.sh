#!/bin/bash
# hv_jit_release (host/jit_region.c, audit D65) on a Linux host: the memfd split region is filled, released (aligned inward, unaligned ends kept), read through both views, rewritten, and its shared-memory figure falls. Nothing is run on a device; no generated code is executed.
# Usage: [CC=cc] tools/jit-release-test.sh [build dir]
set -u
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d)}; CC=${CC:-cc}; mkdir -p "$OUT"
$CC -std=gnu11 -Wall -Wextra -Werror -O1 -g tests/test_jit_release.c host/jit_region.c -o "$OUT/test_jit_release" -lpthread 2> "$OUT/build.log" || { echo "FAILED  build test_jit_release"; head -20 "$OUT/build.log"; exit 1; }
"$OUT/test_jit_release" | tee "$OUT/run.log" | grep -E "FAIL|JITREL|shmem"
grep -q "^JITREL OK" "$OUT/run.log"
