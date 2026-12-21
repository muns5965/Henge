#!/bin/bash
# Host INTEGRATION test of the display cause register in the REAL production path: devices/pvg_lite.c (-DHV_WITH_LAGFX, p->lagfx set via hv_pvg_lite_create with HV_PVG_LAGFX=1) on top of the production glue
# devices/pvg_lagfx.c and the REAL libapplegfx-vulkan on REAL Vulkan (Mesa lavapipe on a host without a GPU). +0x1014 is read through the library's own MMIO read after the 60 Hz ticks and after a swap:
# default (LAGFX_VBL_EXP unset) => cause bit 1; upstream (hv_pvg_lite_set_vbl_exp(5)) => 0, while page +0x100 still gets bit 3 and the GIC is pended. See tests/test_pvg_lagfx_vbl.c for what is real and what is synthetic.
# HOST HARNESS ONLY: says nothing about the phone.
# Needs a build of the library: LAGFX_SRC=<libapplegfx-vulkan worktree> LAGFX_BUILD=<its meson build dir with libapplegfx-vulkan.a>.
# Usage: [CC=cc] [MODES="plain asan"] LAGFX_SRC=... LAGFX_BUILD=... tools/lagfx-vbl-test.sh <build dir>
# A run that could not run prints "SKIPPED ... NOT RUN" (and exits 0, like tools/lagfx-real-test.sh): read the output, a skipped phase is not a pass.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-cc}; MODES=${MODES:-"plain asan"}
if [ -z "${LAGFX_SRC:-}" ] || [ -z "${LAGFX_BUILD:-}" ] || [ ! -f "$LAGFX_BUILD/libapplegfx-vulkan.a" ]; then
  echo "SKIPPED lagfx-vbl: set LAGFX_SRC and LAGFX_BUILD (a meson build of libapplegfx-vulkan with libapplegfx-vulkan.a); REAL-LIBRARY VBL TEST NOT RUN"; exit 0
fi
if ! pkg-config --exists vulkan 2>/dev/null && [ ! -e /usr/lib/x86_64-linux-gnu/libvulkan.so ] && [ ! -e /usr/lib/aarch64-linux-gnu/libvulkan.so ]; then
  echo "SKIPPED lagfx-vbl: no Vulkan loader (libvulkan) found; REAL-LIBRARY VBL TEST NOT RUN"; exit 0
fi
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
    plain) F="-O1";;
    asan)  F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined";;
    *) echo "unknown mode $mode"; rc=1; continue;;
  esac
  echo "=== lagfx-vbl ($mode)"
  if ! $CC $W $F $DEFS $INC tests/test_pvg_lagfx_vbl.c "$LAGFX_BUILD/libapplegfx-vulkan.a" -lvulkan -lm -lpthread -ldl -o "$OUT/test_pvg_lagfx_vbl_$mode" 2> "$OUT/lv_$mode.log"; then
    echo "FAILED build ($mode)"; head -40 "$OUT/lv_$mode.log"; rc=1; continue
  fi
  ASAN_OPTIONS=detect_leaks=0 LAGFX_LOG_LEVEL=0 timeout 300 "$OUT/test_pvg_lagfx_vbl_$mode" > "$OUT/lv_$mode.out" 2> "$OUT/lv_$mode.err"; r=$?
  grep -E "^(FAIL|PASS|INFO|SKIPPED|test_pvg_lagfx_vbl)" "$OUT/lv_$mode.out" | cut -c1-400
  if [ $r = 77 ]; then echo "SKIPPED lagfx-vbl ($mode): the library has no Vulkan device; REAL-LIBRARY VBL TEST NOT RUN"; continue; fi
  ran=1
  [ $r = 0 ] || { echo "lagfx-vbl ($mode) FAILED (exit $r)"; tail -20 "$OUT/lv_$mode.err"; rc=1; }
done
[ $ran = 1 ] || echo "SKIPPED lagfx-vbl: NO mode ran; REAL-LIBRARY VBL TEST NOT RUN"
exit $rc
