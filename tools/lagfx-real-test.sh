#!/bin/bash
# Host concurrency test, REAL libapplegfx-vulkan drain on REAL Vulkan (Mesa lavapipe on a host without a GPU): the production glue devices/pvg_lagfx.c under lagfx_mu in both own_lock modes with
# real ring commands, real submit + fence wait + write-back + stamp, an injected GPU completion delay (interposed in the test executable only), DEVICE_LOST, stop under load, lock-order observation.
# See tests/test_lagfx_real.c for what is real and what is synthetic. HOST HARNESS ONLY: says nothing about the phone.
# Needs a build of the library: LAGFX_SRC=<libapplegfx-vulkan worktree> LAGFX_BUILD=<its meson build dir with libapplegfx-vulkan.a>.
# Usage: [CC=cc] [ITERS=1] [TITERS=1] [PHASE=<name substring>] [MODES="plain asan tsan"] LAGFX_SRC=... LAGFX_BUILD=... tools/lagfx-real-test.sh <build dir>
# A run that could not run prints "SKIPPED ... NOT RUN" (and exits 0, like tools/lagfx-lock-test.sh): read the output, a skipped phase is not a pass.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}; ITERS=${ITERS:-1}; TITERS=${TITERS:-1}; PHASE=${PHASE:-}; MODES=${MODES:-"plain asan tsan"}
if [ -z "${LAGFX_SRC:-}" ] || [ -z "${LAGFX_BUILD:-}" ] || [ ! -f "$LAGFX_BUILD/libapplegfx-vulkan.a" ]; then
  echo "SKIPPED lagfx-real: set LAGFX_SRC and LAGFX_BUILD (a meson build of libapplegfx-vulkan with libapplegfx-vulkan.a); REAL-VULKAN DRAIN TEST NOT RUN"; exit 0
fi
if ! pkg-config --exists vulkan 2>/dev/null && [ ! -e /usr/lib/x86_64-linux-gnu/libvulkan.so ] && [ ! -e /usr/lib/aarch64-linux-gnu/libvulkan.so ]; then
  echo "SKIPPED lagfx-real: no Vulkan loader (libvulkan) found; REAL-VULKAN DRAIN TEST NOT RUN"; exit 0
fi
# the host device must be lavapipe: other ICDs (a missing GPU's) would be picked or fail first
if [ -z "${VK_ICD_FILENAMES:-}" ] && [ -z "${VK_DRIVER_FILES:-}" ]; then
  for f in /usr/share/vulkan/icd.d/lvp_icd.json /usr/share/vulkan/icd.d/lvp_icd.*.json; do [ -f "$f" ] && { export VK_ICD_FILENAMES="$f"; break; }; done
fi
mkdir -p "$OUT"
INC="-Icore -Ihost -Idevices -I$LAGFX_SRC/include -I$LAGFX_SRC/src"
DEFS="-D_GNU_SOURCE -DLAGFX_HAVE_VULKAN=1 -DHV_WITH_LAGFX=1"
W="-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Wno-unused-variable -Wno-unused-function -Wno-missing-field-initializers -g"
rc=0; ran=0
for mode in $MODES; do
  case $mode in
    plain) F="-O2"; N=$ITERS;;
    asan)  F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined"; N=$ITERS;;
    tsan)  F="-O1 -fsanitize=thread"; N=$TITERS;;
  esac
  echo "=== lagfx-real ($mode, $N iterations)"
  if ! $CC $W $F $DEFS $INC tests/test_lagfx_real.c "$LAGFX_BUILD/libapplegfx-vulkan.a" -lvulkan -lm -lpthread -ldl -o "$OUT/test_lagfx_real_$mode" 2> "$OUT/lr_$mode.log"; then
    if [ $mode = tsan ] && ! echo 'int main(void){return 0;}' | $CC -fsanitize=thread -x c - -o "$OUT/tsan_probe" 2>/dev/null; then echo "SKIPPED (no TSan in this toolchain): lagfx-real ($mode) NOT RUN"; continue; fi
    echo "FAILED build ($mode)"; head -40 "$OUT/lr_$mode.log"; rc=1; continue
  fi
  ASAN_OPTIONS=detect_leaks=0 TSAN_OPTIONS="halt_on_error=1 suppressions=$PWD/tools/lagfx-real-tsan.supp" LAGFX_LOG_LEVEL=0 timeout 1700 "$OUT/test_lagfx_real_$mode" "$N" $PHASE > "$OUT/lr_$mode.out" 2> "$OUT/lr_$mode.err"; r=$?
  grep -E "^(FAIL|PASS test_lagfx|INFO|SKIPPED|test_lagfx_real|  )" "$OUT/lr_$mode.out" | cut -c1-700
  if [ $mode = tsan ]; then echo "NOTE (tsan): a pass here is PASS WITH ONE KNOWN LOCK-ORDER SUPPRESSION (deadlock:lagfx_arm64_cq_pending, tools/lagfx-real-tsan.supp; analysis in docs/research/device-lock-narrowing-design.md 10.6), not a clean TSan run"; fi
  if [ $r = 77 ]; then echo "SKIPPED lagfx-real ($mode): the test reported no Vulkan device; REAL-VULKAN DRAIN TEST NOT RUN"; continue; fi
  ran=1
  [ $r = 0 ] || { echo "lagfx-real ($mode) FAILED (exit $r)"; grep -Ev "^(hengevm:|lagfx|g7-)" "$OUT/lr_$mode.err" | head -40; rc=1; }
done
[ $ran = 1 ] || echo "SKIPPED lagfx-real: NO mode ran; REAL-VULKAN DRAIN TEST NOT RUN"
exit $rc
