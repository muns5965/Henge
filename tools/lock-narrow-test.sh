#!/bin/bash
# Host concurrency test for the HV_LOCK_NARROW frame-pump stage and the device-lock hold/wait statistics (tests/test_lock_narrow.c, the real devices/pvg_lite.c, a real
# recursive mutex, 7 threads). HOST HARNESS ONLY. Plain, ASan+UBSan, and TSan if the toolchain has it. Usage: [CC=cc] [ITERS=20] [TITERS=5] tools/lock-narrow-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}; ITERS=${ITERS:-20}; TITERS=${TITERS:-5}
mkdir -p "$OUT"
INC="-Icore -Ihost -Idevices"
W="-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Wno-unused-variable -Wno-unused-function -g"
rc=0
for mode in plain asan tsan; do
  case $mode in
    plain) F="-O2"; N=$ITERS;;
    asan)  F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined"; N=$ITERS;;
    tsan)  F="-O1 -fsanitize=thread"; N=$TITERS;;
  esac
  echo "=== lock-narrow ($mode, $N iterations)"
  if ! $CC $W $F $INC tests/test_lock_narrow.c devices/pvg_lite.c -lpthread -o "$OUT/test_lock_narrow_$mode" 2> "$OUT/ln_$mode.log"; then
    if [ $mode = tsan ] && ! echo 'int main(void){return 0;}' | $CC -fsanitize=thread -x c - -o "$OUT/tsan_probe" 2>/dev/null; then echo "SKIPPED (no TSan in this toolchain)"; continue; fi
    echo "FAILED build ($mode)"; head -40 "$OUT/ln_$mode.log"; rc=1; continue
  fi
  ASAN_OPTIONS=detect_leaks=0 TSAN_OPTIONS="halt_on_error=1" timeout 900 "$OUT/test_lock_narrow_$mode" "$N" > "$OUT/ln_$mode.out" 2> "$OUT/ln_$mode.err"; r=$?
  grep -E "^(FAIL|PASS test_lock|SUMMARY|test_lock_narrow|g7-lock|INFO host harness (guard|retire|torn))" "$OUT/ln_$mode.out" | cut -c1-400
  [ $r = 0 ] || { echo "lock-narrow ($mode) FAILED (exit $r)"; grep -Ev "^(pvgpix|hengevm:|g7-vbl|hvgamma)" "$OUT/ln_$mode.err" | head -40; rc=1; }
done
exit $rc
