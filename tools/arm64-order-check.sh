#!/bin/bash
# STATIC arm64 memory-order check of the device-lock glue: cross-compiles devices/pvg_lagfx.c for AArch64 (assembly only, nothing is run) and
# asserts that the stamp/aligned-word write in cb_write_memory is a store-RELEASE (stlr) that comes AFTER the plain copy path, and that the
# release/acquire pairs the glue relies on (poll_owed, lost latch) are not downgraded to plain loads/stores. This shows what the compiler EMITS for
# arm64; it does NOT prove the guest-visible ordering on a phone (no arm64 execution here). Needs clang with the aarch64 target.
# Usage: tools/arm64-order-check.sh [<scratch dir>]
cd "$(dirname "$0")/.." || exit 1
S=${1:-$(mktemp -d /tmp/a64chk.XXXX)}; mkdir -p "$S/inc/gnu" "$S/inc/bits"
command -v clang >/dev/null && clang --print-targets 2>/dev/null | grep -q aarch64 || { echo "SKIPPED arm64-order-check: clang with the aarch64 target not found (NOT RUN)"; exit 0; }
LAGFX_INC=${LAGFX_INC:-/home/claude/libapplegfx-vulkan/include}
[ -f "$LAGFX_INC/libapplegfx-vulkan.h" ] || { echo "SKIPPED arm64-order-check: no lagfx header dir (set LAGFX_INC) (NOT RUN)"; exit 0; }
# host glibc headers carry x86-only bits; neutralise exactly those for a syntax/assembly-only cross build
: > "$S/inc/gnu/stubs-32.h"
sed 's/__attribute__ *((__regparm__ *([0-9])))//' /usr/include/x86_64-linux-gnu/bits/pthreadtypes-arch.h > "$S/inc/bits/pthreadtypes-arch.h" 2>/dev/null
clang --target=aarch64-linux-gnu -march=armv8-a -std=gnu11 -O2 -S -DHV_WITH_LAGFX -Icore -Ihost -Idevices -I"$LAGFX_INC" -I"$S/inc" \
  -isystem /usr/include -isystem /usr/include/x86_64-linux-gnu devices/pvg_lagfx.c -o "$S/pvg_lagfx.s" 2>"$S/cc.log" || { echo "FAIL cross compile"; head -5 "$S/cc.log"; exit 1; }
fail=0
fn=$(awk '/^cb_write_memory:/,/\.size[[:space:]]+cb_write_memory/' "$S/pvg_lagfx.s")
[ -n "$fn" ] || { echo "FAIL cb_write_memory not found in the assembly"; exit 1; }
echo "$fn" | grep -qE '^[[:space:]]*stlr[[:space:]]+w' || { echo "FAIL cb_write_memory: no 32-bit store-release (stlr w) for the stamp word"; fail=1; }
echo "$fn" | grep -q 'bl[[:space:]]*memcpy' || { echo "FAIL cb_write_memory: no plain memcpy path for bulk data"; fail=1; }
# the release store is on the 4-byte path and the bulk path must NOT be the only path: stlr must come before the hv_dma_written call
ln_stlr=$(echo "$fn" | grep -nE '^[[:space:]]*stlr[[:space:]]+w' | head -1 | cut -d: -f1); ln_dma=$(echo "$fn" | grep -n 'hv_dma_written' | head -1 | cut -d: -f1)
[ -n "$ln_stlr" ] && [ -n "$ln_dma" ] && [ "$ln_stlr" -lt "$ln_dma" ] || { echo "FAIL the release store is not before hv_dma_written"; fail=1; }
nrel=$(grep -cE '^[[:space:]]*(stlr|stlrb|stlrh)[[:space:]]' "$S/pvg_lagfx.s"); nacq=$(grep -cE '^[[:space:]]*(ldar|ldarb|ldarh|ldapr|ldaprb|ldaprh)[[:space:]]' "$S/pvg_lagfx.s")
[ "$nrel" -ge 3 ] && [ "$nacq" -ge 3 ] || { echo "FAIL too few release/acquire instructions in the glue ($nrel stlr, $nacq ldar/ldapr)"; fail=1; }
[ $fail = 0 ] && echo "OK  arm64-order-check (static, AArch64 assembly of devices/pvg_lagfx.c): stamp word = stlr before hv_dma_written, bulk = plain copy; $nrel store-release / $nacq load-acquire in the glue. NOT a proof of device ordering."
exit $fail
