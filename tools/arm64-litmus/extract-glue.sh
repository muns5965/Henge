#!/bin/bash
# Cuts lagfx_ptr(), the write-back diff helpers (HV_WBD_CHUNK, pvg_wb_diff, wb_diff_copy) and cb_write_memory() (and LAGFX_RAM_BASE) out of devices/pvg_lagfx.c, unchanged, into <out.inc> so tools/arm64-litmus/arm64_litmus.c executes the REAL glue stores.
# Fails (exit 1) if the shape it relies on is gone (the release store, the memcpy path, hv_dma_written after them), so a change in the glue cannot be silently skipped.
# Usage: tools/arm64-litmus/extract-glue.sh <out.inc>
cd "$(dirname "$0")/../.." || exit 1
OUT=${1:?out.inc}; SRC=devices/pvg_lagfx.c
{
  echo "/* GENERATED from $SRC by tools/arm64-litmus/extract-glue.sh ($(git rev-parse --short HEAD 2>/dev/null || echo nogit)); text unchanged */"
  grep -m1 '^#define LAGFX_RAM_BASE' "$SRC"
  awk '/^static void \*lagfx_ptr\(/{p=1} p{print} p&&/^}/{exit}' "$SRC"
  # the write-back page-diff helpers cb_write_memory calls (G7_LAGFX_WB_DIFF, default OFF): HV_WBD_CHUNK, s_wb_diff, pvg_wb_diff(), wb_diff_copy(), unchanged
  awk '/^#define HV_WBD_CHUNK/{p=1} p{print} p&&/^static void wb_diff_copy\(/{q=1} q&&/^}/{exit}' "$SRC"
  awk '/^static bool cb_write_memory\(/{p=1} p{print} p&&/^}/{exit}' "$SRC"
} > "$OUT"
grep -q 'static void \*lagfx_ptr' "$OUT" && grep -q 'static bool cb_write_memory' "$OUT" || { echo "FAIL extract: function not found in $SRC"; exit 1; }
grep -q 'define HV_WBD_CHUNK' "$OUT" && grep -q 'static int pvg_wb_diff' "$OUT" && grep -q 'static void wb_diff_copy' "$OUT" || { echo "FAIL extract: the write-back diff helpers (HV_WBD_CHUNK, pvg_wb_diff, wb_diff_copy) are not in $SRC any more"; exit 1; }
grep -q '__atomic_store_n((uint32_t \*)dst, v, __ATOMIC_RELEASE)' "$OUT" || { echo "FAIL extract: the release stamp store is not in cb_write_memory any more"; exit 1; }
grep -q 'memcpy(dst, srcbuf, length)' "$OUT" && grep -q 'hv_dma_written(g->m, used, length)' "$OUT" || { echo "FAIL extract: memcpy path or hv_dma_written not found"; exit 1; }
echo "OK  extracted $(wc -l < "$OUT") lines to $OUT"
