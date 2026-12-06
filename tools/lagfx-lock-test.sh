#!/bin/bash
# Host concurrency test for stage 2 of the device-lock narrowing: the REAL glue devices/pvg_lagfx.c (lagfx_mu, tick trylock, write-back order, stop, GPU lost) on the REAL libapplegfx-vulkan
# (linked from its static library) with a MOCK GPU (tests/test_lagfx_lock.c). HOST HARNESS ONLY. Plain, ASan+UBSan, TSan (the library is not instrumented in any of them).
# Needs a build of the library: LAGFX_SRC=<libapplegfx-vulkan worktree> LAGFX_BUILD=<its meson build dir with libapplegfx-vulkan.a>.
# Usage: [CC=cc] [ITERS=2] [TITERS=1] LAGFX_SRC=... LAGFX_BUILD=... tools/lagfx-lock-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}; ITERS=${ITERS:-2}; TITERS=${TITERS:-1}
if [ -z "${LAGFX_SRC:-}" ] || [ -z "${LAGFX_BUILD:-}" ] || [ ! -f "$LAGFX_BUILD/libapplegfx-vulkan.a" ]; then
  echo "SKIPPED lagfx-lock: set LAGFX_SRC and LAGFX_BUILD (a meson build of libapplegfx-vulkan with libapplegfx-vulkan.a); NOT RUN"; exit 0
fi
mkdir -p "$OUT"
INC="-Icore -Ihost -Idevices -I$LAGFX_SRC/include -I$LAGFX_SRC/src"
DEFS="-D_GNU_SOURCE -DLAGFX_HAVE_VULKAN=1 -DHV_WITH_LAGFX=1"
W="-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Wno-unused-variable -Wno-unused-function -Wno-missing-field-initializers -g"
rc=0
for mode in plain asan tsan; do
  case $mode in
    plain) F="-O2"; N=$ITERS;;
    asan)  F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined"; N=$ITERS;;
    tsan)  F="-O1 -fsanitize=thread"; N=$TITERS;;
  esac
  echo "=== lagfx-lock ($mode, $N iterations)"
  if ! $CC $W $F $DEFS $INC tests/test_lagfx_lock.c "$LAGFX_BUILD/libapplegfx-vulkan.a" -lvulkan -lm -lpthread -o "$OUT/test_lagfx_lock_$mode" 2> "$OUT/ll_$mode.log"; then
    if [ $mode = tsan ] && ! echo 'int main(void){return 0;}' | $CC -fsanitize=thread -x c - -o "$OUT/tsan_probe" 2>/dev/null; then echo "SKIPPED (no TSan in this toolchain)"; continue; fi
    echo "FAILED build ($mode)"; head -40 "$OUT/ll_$mode.log"; rc=1; continue
  fi
  ASAN_OPTIONS=detect_leaks=0 TSAN_OPTIONS="halt_on_error=1" LAGFX_LOG_LEVEL=0 timeout 900 "$OUT/test_lagfx_lock_$mode" "$N" > "$OUT/ll_$mode.out" 2> "$OUT/ll_$mode.err"; r=$?
  grep -E "^(FAIL|PASS test_lagfx|INFO|SKIPPED|test_lagfx_lock|  g7-lagfx-mu)" "$OUT/ll_$mode.out" | cut -c1-600
  [ $r = 0 ] || { echo "lagfx-lock ($mode) FAILED (exit $r)"; grep -Ev "^(hengevm:|lagfx)" "$OUT/ll_$mode.err" | head -40; rc=1; }
done
exit $rc
