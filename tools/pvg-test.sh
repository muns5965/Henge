#!/bin/bash
# B1-a: the protocol half of the graphics device (devices/pvg_lite.c, compiled unchanged) driven by tests/test_pvg.c through its register windows and guest rings, with a
# flat-RAM machine and a RECORDING stand-in for the Metal side. Any Linux, any CPU (nothing of the engine is linked). Plain and ASan + UBSan. Says nothing about drawing.
# Usage: [CC=cc] tools/pvg-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}
mkdir -p "$OUT"
INC="-Icore -Ihost -Idevices"
W="-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -g"
rc=0
for mode in plain asan; do
  case $mode in
    plain) F="-O1";;
    # alignment is not checked: the guest's rings are 4-byte aligned by the driver, and arm64 (the only place the engine runs) allows unaligned access anyway
    asan)  F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined";;
  esac
  echo "=== B1-a ($mode)"
  $CC $W $F $INC devices/pvg_lite.c tests/test_pvg.c -lpthread -o "$OUT/test_pvg_$mode" 2> "$OUT/pvg_$mode.log" || { echo "FAILED  build ($mode)"; head -40 "$OUT/pvg_$mode.log"; rc=1; continue; }
  # the device has no destroy function and the test makes many: leak checking is off (it would only count those)
  ASAN_OPTIONS=detect_leaks=0 timeout 120 "$OUT/test_pvg_$mode" all > "$OUT/pvg_$mode.out" 2> "$OUT/pvg_$mode.err"; r=$?
  grep -E "^(FAIL|PASS test_pvg|\[FINDING\])" "$OUT/pvg_$mode.out"
  echo "$(grep -c '^PASS' "$OUT/pvg_$mode.out") checks passed, $(grep -c '^FAIL' "$OUT/pvg_$mode.out") failed ($mode)"
  [ $r = 0 ] || { echo "test_pvg ($mode) FAILED (exit $r)"; tail -15 "$OUT/pvg_$mode.err"; rc=1; }
done
# 4K: one 3840x2160 RGhA frame through hv_pvg_lite_live_surface_bgra (needs 96 MiB of test RAM: its own build, plain only; not part of "all")
echo "=== B1-a 4K live surface (plain, RSZ 96 MiB)"
if $CC $W -O1 -DRSZ='(96u<<20)' $INC devices/pvg_lite.c tests/test_pvg.c -lpthread -o "$OUT/test_pvg_4k" 2> "$OUT/pvg_4k.log"; then
  timeout 120 "$OUT/test_pvg_4k" live4k > "$OUT/pvg_4k.out" 2> "$OUT/pvg_4k.err"; r4=$?
  grep -E "^(FAIL|PASS test_pvg|INFO live RGhA 3840)" "$OUT/pvg_4k.out"
  [ $r4 = 0 ] || { echo "4K live surface FAILED (exit $r4)"; rc=1; }
else echo "FAILED  build (4k)"; head -40 "$OUT/pvg_4k.log"; rc=1; fi
# g7-vbl-diag: the GIC's watch counters, through the real devices/gicv3.c (bare machine, any Linux)
for mode in plain asan; do
  case $mode in plain) F="-O1";; asan) F="-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined";; esac
  echo "=== gicwatch ($mode)"
  $CC $W $F $INC devices/gicv3.c tests/test_gicwatch.c -lpthread -o "$OUT/test_gicwatch_$mode" 2> "$OUT/gicwatch_$mode.log" || { echo "FAILED  build ($mode)"; head -40 "$OUT/gicwatch_$mode.log"; rc=1; continue; }
  ASAN_OPTIONS=detect_leaks=0 timeout 60 "$OUT/test_gicwatch_$mode" || rc=1
done
exit $rc
