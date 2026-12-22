#!/bin/bash
# Host reproduction of the IMMEDIATE mapped-surface write-back (LAGFX_ARM64_MAPPED_WRITEBACK=1) against reused guest pages (docs/research/immediate-writeback-audit.md).
# Test source: tests/test_lagfx_immediate_wb_reuse.c (includes the library's own harness tests/arm64-mapped-unit.c: fake guest RAM + fake mapper table + lavapipe). HOST HARNESS ONLY.
# Needs the library source at the pinned SHA and a build of it: LAGFX_SRC=<worktree> LAGFX_BUILD=<meson build dir with libapplegfx-vulkan.a> (e.g. meson setup <dir> -Dtests=false
# -Db_sanitize=address,undefined -Db_lundef=false; ninja -C <dir> libapplegfx-vulkan.a, ~40 s on 2 cores). Runs in ~5 s.  Usage: LAGFX_SRC=... LAGFX_BUILD=... tools/lagfx-immediate-wb-test.sh <out dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?out dir}; CC=${CC:-cc}
if [ -z "${LAGFX_SRC:-}" ] || [ -z "${LAGFX_BUILD:-}" ] || [ ! -f "$LAGFX_BUILD/libapplegfx-vulkan.a" ]; then
  echo "SKIPPED lagfx-immediate-wb: set LAGFX_SRC and LAGFX_BUILD; NOT RUN"; exit 0
fi
mkdir -p "$OUT"
$CC -std=gnu11 -g -O1 -fsanitize=address,undefined -fno-sanitize=alignment -D_GNU_SOURCE -DLAGFX_HAVE_VULKAN=1 -I"$LAGFX_SRC/include" -I"$LAGFX_SRC/src" -I"$LAGFX_SRC/tests" \
   tests/test_lagfx_immediate_wb_reuse.c "$LAGFX_BUILD/libapplegfx-vulkan.a" -lvulkan -lm -lpthread -o "$OUT/test_lagfx_immediate_wb_reuse" || { echo "FAILED build"; exit 1; }
ASAN_OPTIONS=detect_leaks=0 LAGFX_VK_VALIDATION=1 LAGFX_LOG_LEVEL=0 timeout 120 "$OUT/test_lagfx_immediate_wb_reuse" 2>"$OUT/immediate_wb.err" | grep -E "^(RESULT|ALL PASS|FAILED|SKIP)"
rc=${PIPESTATUS[0]}; [ $rc = 0 ] || { echo "exit $rc"; grep -E "^FAIL" "$OUT/immediate_wb.err" | head; }
exit $rc
