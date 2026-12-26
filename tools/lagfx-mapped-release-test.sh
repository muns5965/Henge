#!/bin/bash
# Host tests of LAGFX_ARM64_MAPPED_RELEASE (docs/research/mapped-release-switch.md): tests/test_lagfx_mapped_release.c on the library's harness (lavapipe) and the existing tests/test_lagfx_immediate_wb_reuse.c (switch OFF = old behaviour),
# plus tests/test_wshadow.c (the write-shadow ring, no library). ASAN+UBSAN, < 60 s. HOST HARNESS ONLY.
# Usage: LAGFX_SRC=<worktree with the release API> LAGFX_BUILD=<meson build dir with libapplegfx-vulkan.a> tools/lagfx-mapped-release-test.sh <out dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?out dir}; CC=${CC:-cc}
mkdir -p "$OUT"; rc=0
SAN="-fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined"
echo "=== wshadow (ring unit)"
$CC -std=gnu11 -Wall -Wextra -Werror -g -O1 $SAN -Idevices tests/test_wshadow.c -o "$OUT/test_wshadow" || { echo "FAILED build"; exit 1; }
ASAN_OPTIONS=detect_leaks=0 timeout 60 "$OUT/test_wshadow" || rc=1
if [ -z "${LAGFX_SRC:-}" ] || [ -z "${LAGFX_BUILD:-}" ] || [ ! -f "$LAGFX_BUILD/libapplegfx-vulkan.a" ]; then echo "SKIPPED lagfx part: set LAGFX_SRC and LAGFX_BUILD; NOT RUN"; exit $rc; fi
for t in test_lagfx_mapped_release test_lagfx_immediate_wb_reuse test_lagfx_write_origin test_lagfx_pay_last_modes test_lagfx_release_races; do
  echo "=== $t"
  $CC -std=gnu11 -g -O1 $SAN -D_GNU_SOURCE -DLAGFX_HAVE_VULKAN=1 -I"$LAGFX_SRC/include" -I"$LAGFX_SRC/src" -I"$LAGFX_SRC/tests" -Idevices tests/$t.c "$LAGFX_BUILD/libapplegfx-vulkan.a" -lvulkan -lm -lpthread -o "$OUT/$t" || { echo "FAILED build $t"; rc=1; continue; }
  ASAN_OPTIONS=detect_leaks=0 LAGFX_VK_VALIDATION=1 LAGFX_LOG_LEVEL=0 timeout 120 "$OUT/$t" 2>"$OUT/$t.err" | grep -E "^(RESULT|ALL PASS|FAILED|FAIL |SKIP|INFO hash|PASS T)"
  r=${PIPESTATUS[0]}; [ $r = 0 ] || { echo "$t exit $r"; grep -E "^FAIL|ERROR: " "$OUT/$t.err" | head; rc=1; }
done
exit $rc
