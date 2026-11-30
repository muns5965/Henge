#!/bin/bash
# libapplegfx-vulkan host tests for GPU synchronisation / shutdown / async pipeline build (lavapipe, any Linux x86_64 or arm64 runner). Nothing here runs on a device and nothing says
# anything about Adreno / Turnip: it checks that the library's own bounded waits, device-lost handling, shutdown paths and async-build bookkeeping behave on a CPU Vulkan driver.
# Usage: LAGFX_DIR=<checkout of libapplegfx-vulkan at the pinned SHA> [LAGFX_LOOPS=5] tools/lagfx-host-tests.sh <build dir prefix>
#   plain build: each test binary once (exit 0 required; exit 77 = SKIP counts as a FAILURE: a silent skip would make the gate meaningless)
#   asan / tsan builds: scripts/sanitizer-shutdown-loop.sh (present from the lagfx commit that added it) repeats the shutdown / hang / lost / async-build scenarios LAGFX_LOOPS times each.
set -u
LAGFX_DIR=${LAGFX_DIR:?checkout of libapplegfx-vulkan}; PFX=${1:?build dir prefix}; LOOPS=${LAGFX_LOOPS:-5}
ICD=${VK_ICD_FILENAMES:-$(ls /usr/share/vulkan/icd.d/lvp_icd*.json 2>/dev/null | head -1)}
[ -n "$ICD" ] || { echo "FAILED: no lavapipe ICD (mesa-vulkan-drivers) on this runner"; exit 1; }
export VK_ICD_FILENAMES=$ICD
BINS="sync-guard-unit pipeline-async-unit arm64-pipe-async-unit arm64-pipe-async-bound-unit"
rc=0
build() {   # <name> <meson sanitizer args...>
  local name=$1; shift
  meson setup "$PFX-$name" "$LAGFX_DIR" "$@" > "$PFX-$name.setup.log" 2>&1 || { echo "FAILED meson setup ($name)"; tail -20 "$PFX-$name.setup.log"; return 1; }
  grep -q "Vulkan found" "$PFX-$name"/meson-logs/meson-log.txt || { echo "FAILED ($name): meson did not find Vulkan, the Vulkan tests would not even be registered"; return 1; }
  ninja -C "$PFX-$name" $(for b in $BINS; do echo tests/$b; done) > "$PFX-$name.build.log" 2>&1 || { echo "FAILED build ($name)"; tail -30 "$PFX-$name.build.log"; return 1; }
}
echo "=== plain"
if build plain --buildtype=debug; then
  for b in $BINS; do
    timeout 300 "$PFX-plain/tests/$b" > "$PFX-plain.$b.log" 2>&1; r=$?
    if [ $r = 0 ] && ! grep -qa "^SKIP" "$PFX-plain.$b.log"; then echo "ok    $b"; else echo "FAILED $b (exit $r)"; grep -a "^FAIL\|^SKIP\|Assertion" "$PFX-plain.$b.log" | head -5; tail -5 "$PFX-plain.$b.log"; rc=1; fi
  done
else rc=1; fi
if [ -x "$LAGFX_DIR/scripts/sanitizer-shutdown-loop.sh" ]; then
  for k in asan tsan; do
    echo "=== $k x$LOOPS"
    if [ $k = asan ]; then SAN=address; else SAN=thread; fi
    if build $k -Db_sanitize=$SAN -Db_lundef=false --buildtype=debug; then
      out=$("$LAGFX_DIR/scripts/sanitizer-shutdown-loop.sh" $k "$PFX-$k" "$LOOPS" 2>&1); echo "$out"
      echo "$out" | grep -q "^$k .* runs=" || { echo "FAILED ($k): the loop printed no result lines"; rc=1; }
      echo "$out" | grep "^$k " | grep -vq "nonzero=0 reports_with_lagfx_frames=0" && { echo "FAILED ($k): a scenario had nonzero exits or reports with lagfx frames"; rc=1; }
    else rc=1; fi
  done
else
  echo "NOTE: $LAGFX_DIR/scripts/sanitizer-shutdown-loop.sh not present at this pinned SHA: sanitizer loops skipped (plain run only)"
fi
exit $rc
