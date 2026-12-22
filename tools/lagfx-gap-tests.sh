#!/bin/bash
# Host regression tests of the GAP list of docs/research/backend-lifecycle-correspondence.md (results: docs/research/gap-regression-tests.md). HOST HARNESS ONLY, no device.
# NOT part of any default test list: the "known" files show DEMONSTRATED gaps by design (exit 0 = behaviour as recorded; GAP_STRICT=1 = exit 1 while a gap exists).
# Usage: LAGFX_SRC=<lagfx worktree> LAGFX_BUILD=<meson build dir with libapplegfx-vulkan.a, -Db_sanitize=address,undefined -Db_lundef=false> tools/lagfx-gap-tests.sh <out dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?out dir}; CC=${CC:-cc}
mkdir -p "$OUT"; rc=0
SAN="-fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined"
echo "=== test_pvg_gap_pump (Henge side, GAP-4 read hazard; no library)"
$CC -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter -Wno-unused-result -g -O1 $SAN -Icore -Ihost -Idevices devices/pvg_lite.c tests/test_pvg_gap_pump.c -lpthread -o "$OUT/test_pvg_gap_pump" || { echo "FAILED build"; rc=1; }
[ -x "$OUT/test_pvg_gap_pump" ] && { ASAN_OPTIONS=detect_leaks=0 timeout 60 "$OUT/test_pvg_gap_pump" 2>"$OUT/pump.err" | grep -E "^(RESULT|PASS test|FAIL)"; [ ${PIPESTATUS[0]} = 0 ] || { echo "test_pvg_gap_pump exit nonzero"; rc=1; }; }
if [ -z "${LAGFX_SRC:-}" ] || [ -z "${LAGFX_BUILD:-}" ] || [ ! -f "$LAGFX_BUILD/libapplegfx-vulkan.a" ]; then echo "SKIPPED lagfx part: set LAGFX_SRC and LAGFX_BUILD; NOT RUN"; exit $rc; fi
for t in test_lagfx_gap_checks test_lagfx_gap_known test_lagfx_gap_known_compute; do
  echo "=== $t"
  $CC -std=gnu11 -g -O1 $SAN -D_GNU_SOURCE -DLAGFX_HAVE_VULKAN=1 -DLAGFX_TEST_FIXTURE_DIR="\"$LAGFX_SRC/tests/fixtures\"" -I"$LAGFX_SRC/include" -I"$LAGFX_SRC/src" -I"$LAGFX_SRC/tests" -Itests -Idevices tests/$t.c "$LAGFX_BUILD/libapplegfx-vulkan.a" -lvulkan -lm -lpthread -o "$OUT/$t" || { echo "FAILED build $t"; rc=1; continue; }
  ASAN_OPTIONS=detect_leaks=0 LAGFX_VK_VALIDATION=1 LAGFX_LOG_LEVEL=0 timeout 60 "$OUT/$t" 2>"$OUT/$t.err" | grep -E "^(RESULT|INFO|NOTE|DONE|FAILED|SKIP)"
  r=${PIPESTATUS[0]}
  # test_lagfx_gap_checks exits 1 only on a defect; the known files exit 0 unless GAP_STRICT=1
  [ $r = 0 ] || { echo "$t exit $r"; grep -E "^FAIL|ERROR: " "$OUT/$t.err" | head; rc=1; }
done
exit $rc
