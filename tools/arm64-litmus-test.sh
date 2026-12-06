#!/bin/bash
# Host test of the ARM64 litmus probe (tools/arm64-litmus/arm64_litmus.c): builds it here (x86), runs a SHORT configuration, checks the summary format, and cross-compiles it for AArch64 (assembly only,
# nothing is run) to check that the release store is stlr, the acquire load ldar/ldapr and the relaxed negative controls have neither. Nothing here runs on ARM64: see docs/arm64-litmus.md for the levels.
# Needs: clang (aarch64 target for the assembly check), Vulkan headers (vulkan/vulkan.h). Optional: libapplegfx-vulkan source (LAGFX_SRC, default /home/claude/libapplegfx-vulkan) for the REAL src/memory/task.c.
# Usage: tools/arm64-litmus-test.sh <scratch dir>
cd "$(dirname "$0")/.." || exit 1
S=${1:?scratch dir}; mkdir -p "$S" || exit 1
CC=${CC:-clang}; LAGFX_SRC=${LAGFX_SRC:-/home/claude/libapplegfx-vulkan}
SRC=tools/arm64-litmus/arm64_litmus.c; fail=0; bad() { echo "FAIL $*"; fail=1; }
command -v "$CC" >/dev/null || { echo "SKIPPED arm64-litmus-test: no C compiler ($CC) (NOT RUN)"; exit 0; }
echo '#include <vulkan/vulkan.h>' | $CC -x c -fsyntax-only - 2>/dev/null || { echo "SKIPPED arm64-litmus-test: vulkan/vulkan.h not found (NOT RUN)"; exit 0; }
tools/arm64-litmus/extract-glue.sh "$S/glue_extract.inc" || { echo "FAIL extract of the real glue"; exit 1; }
DEFS="-DLITMUS_REAL_GLUE"; EXTRA=""; TASKMODE="REIMPLEMENTED"
if [ -f "$LAGFX_SRC/src/memory/task.c" ] && [ -f "$LAGFX_SRC/include/libapplegfx-vulkan.h" ]; then DEFS="$DEFS -DLITMUS_REAL_TASK"; EXTRA="$LAGFX_SRC/src/memory/task.c"; TASKMODE=REAL
else echo "SKIPPED (partly): no libapplegfx-vulkan source at LAGFX_SRC=$LAGFX_SRC: the alias test uses the RE-IMPLEMENTED helper, NOT src/memory/task.c"; fi
W="-std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function"
$CC $W $DEFS -I"$S" -Icore -I"$LAGFX_SRC/src" -I"$LAGFX_SRC/include" $SRC $EXTRA -o "$S/litmus" -lpthread -ldl 2> "$S/build.log" || { echo "FAIL host build"; head -20 "$S/build.log"; exit 1; }
$CC $W -I"$S" $SRC -o "$S/litmus_reimpl" -lpthread -ldl 2>> "$S/build.log" || { echo "FAIL host build of the fallback (no real glue) variant"; head -20 "$S/build.log"; exit 1; }
echo "OK  host build (store code REAL, alias code $TASKMODE; fallback variant builds too)"
timeout 300 "$S/litmus" --secs 1 --gpu-iters 200 --gpu-secs 4 --big-size 1048576 > "$S/run.out" 2>&1; rc=$?
[ $rc = 0 ] || { bad "the probe exited $rc on the host (a must-pass test showed a violation or it crashed)"; grep -E "VIOLATION|ERROR" "$S/run.out" | head; }
J=$(grep '^LITMUS_JSON ' "$S/run.out" | tail -1 | sed 's/^LITMUS_JSON //'); [ -n "$J" ] || { bad "no LITMUS_JSON line"; }
if [ -n "$J" ]; then
  if command -v python3 >/dev/null; then
    echo "$J" | python3 -I -c '
import json,sys
d=json.loads(sys.stdin.read()); t={x["name"]:x for x in d["tests"]}
need=["schema","arch","is_arm64","glue","alias","levels","detects_reordering","overall","counts","tests","gpu"]
m=[k for k in need if k not in d]
assert not m, "missing keys %s"%m
for n in ["mp-release-acquire","mp-relaxed","glue-pattern-4KiB","glue-pattern-64KiB","glue-pattern-big","sb-seqcst-fence","lb-acquire-release","stamp-monotonic-wrap-threaded","selftest-bulk-detects-stamp-before-data"]:
    assert n in t, "missing test "+n
for x in d["tests"]:
    assert x["status"] in ("PASS","VIOLATION","EXPECTED-FAIL-SEEN","NOT-OBSERVED","SKIPPED","ERROR"), x
    if x["kind"]=="must-pass": assert x["status"] in ("PASS","SKIPPED","ERROR"), x
assert d["glue"]=="real"
if not d["is_arm64"]: assert d["detects_reordering"]=="not-applicable-x86"
print("OK  JSON summary: %d tests, overall %s, gpu %s, detects_reordering=%s"%(len(d["tests"]),d["overall"],d["gpu"]["status"],d["detects_reordering"]))
' || bad "summary format check"
  else grep -q '"tests":\[' <<<"$J" && echo "OK  JSON line present (python3 missing: only a shallow check)" || bad "JSON line malformed"; fi
fi
grep -q "THIS IS NOT AN ARM64 RUN" "$S/run.out" || bad "the x86 banner is missing"
grep -q "selftest-gpu-verifier-detects-missing-gpu-write" "$S/run.out" || echo "NOTE: the GPU self-test did not run (GPU part skipped)"
if grep -q "GPU part SKIPPED" "$S/run.out"; then echo "SKIPPED (LOUD): GPU part did not run on this host (no Vulkan): GPU visibility NOT TESTED here"; else echo "OK  GPU part ran: $(grep 'GPU in use' "$S/run.out" | head -1 | sed 's/^ *//')"; fi
"$S/litmus_reimpl" --secs 1 --no-gpu > "$S/run2.out" 2>&1 || bad "fallback (re-implemented) variant failed"; grep -q '"glue":"reimplemented"' "$S/run2.out" || bad "fallback variant does not say it is re-implemented"
# ---- AArch64 assembly (L1): nothing is run
if ! { command -v clang >/dev/null && clang --print-targets 2>/dev/null | grep -q aarch64; }; then echo "SKIPPED arm64 assembly check: clang with the aarch64 target not found (NOT RUN)"; [ $fail = 0 ] && exit 0 || exit 1; fi
mkdir -p "$S/inc/gnu" "$S/inc/bits"; : > "$S/inc/gnu/stubs-32.h"
sed 's/__attribute__ *((__regparm__ *([0-9])))//' /usr/include/x86_64-linux-gnu/bits/pthreadtypes-arch.h > "$S/inc/bits/pthreadtypes-arch.h" 2>/dev/null
clang --target=aarch64-linux-gnu -march=armv8-a -std=gnu11 -O2 -S -DLITMUS_REAL_GLUE -I"$S" -Icore -I"$S/inc" -isystem /usr/include -isystem /usr/include/x86_64-linux-gnu $SRC -o "$S/litmus.s" 2> "$S/cc.log" || { echo "FAIL aarch64 cross compile"; head -5 "$S/cc.log"; exit 1; }
fn() { awk -v n="$1" 'index($0,n":")==1{p=1} p{print} p&&/\.size/&&index($0,n","){exit}' "$S/litmus.s"; }
ST='^[[:space:]]*stlr[[:space:]]+w'; LD='^[[:space:]]*(ldar|ldapr)[[:space:]]+w'; DM='^[[:space:]]*(stlr|stlrb|stlrh|ldar|ldarb|ldarh|ldapr|ldaprb|ldaprh|dmb|stlxr|ldaxr|casal|swpal|ldaddal)[[:space:]]'
has() { grep -qE "$2" <<<"$1"; }
for f in mp_w_rel mp_r_acq mp_w_rlx mp_r_rlx glue_publish glue_poll glue_publish_rlx glue_poll_rlx sb_t0_sc lb_t0_ar lb_t1_ar; do [ -n "$(fn $f)" ] || bad "function $f not found in the AArch64 assembly"; done
has "$(fn mp_w_rel)" "$ST" || bad "mp_w_rel has no stlr w (release store)"
has "$(fn mp_r_acq)" "$LD" || bad "mp_r_acq has no ldar/ldapr w (acquire load)"
for f in mp_w_rlx mp_r_rlx glue_publish_rlx glue_poll_rlx; do has "$(fn $f)" "$DM" && bad "$f (relaxed negative control) contains a release/acquire/barrier instruction"; done
has "$(fn glue_poll)" "$LD" || bad "glue_poll has no ldar/ldapr w"
has "$(fn sb_t0_sc)" '^[[:space:]]*dmb[[:space:]]+ish' || bad "sb_t0_sc has no dmb ish"
has "$(fn lb_t0_ar)" "$LD" && has "$(fn lb_t0_ar)" "$ST" || bad "lb_t0_ar lacks ldar/stlr"
# the real glue path: bulk = plain copy call, the 4-byte stamp = stlr w, and hv_dma_written AFTER each stlr; either inside cb_write_memory (not inlined) or inlined into glue_publish
G=$(fn cb_write_memory); [ -n "$G" ] || G=$(fn glue_publish)
has "$G" "$ST" || bad "glue store path (cb_write_memory / inlined in glue_publish): no stlr w"
grep -qE 'bl[[:space:]]+memcpy' <<<"$G" || bad "glue store path: no memcpy call for the bulk data"
l1=$(grep -nE "$ST" <<<"$G" | head -1 | cut -d: -f1); l2=$(grep -n 'hv_dma_written' <<<"$G" | tail -1 | cut -d: -f1)
[ -n "$l1" ] && [ -n "$l2" ] && [ "$l1" -lt "$l2" ] || bad "glue store path: hv_dma_written is not after the stlr"
[ $fail = 0 ] && echo "OK  AArch64 assembly (static, not executed): release stores are stlr w, acquire loads ldar/ldapr, the relaxed controls have no stlr/ldar/ldapr/dmb, the glue stamp is stlr before hv_dma_written"
exit $fail
