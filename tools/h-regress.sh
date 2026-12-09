#!/bin/bash
# Formal host regression on EXPORTED trees (never on the live worktrees other agents edit).
#   tools/h-regress.sh export     export HEAD of both repos to $H / $L (git archive) and record the SHAs
#   tools/h-regress.sh [run]      run everything below on $H / $L, write $OUT/summary.md, exit 1 on any FAIL / new failure
# Steps: (0) vulkan validation layer detector  (1) CI pin + patch-pair checks  (2) henge: make test-xhci-keys test-input-inject, tests/test_jit_host.sh
#   test_jit_chain / test_jit_counters, tests/test_jitstats.c + test_emitfail.c (tools/jitstats-test.sh plain+asan), tools/lagfx-lock-test.sh (plain/asan/tsan)
#   (3) lagfx: meson test (current export) and the SAME on the clean baseline $BASE_SHA (cached by SHA), compared BY TEST NAME (tools/h-regress/compare.py).
# Env (defaults): HENGE_GIT LAGFX_GIT (live repos, only read by `export`), H=/tmp/h-henge L=/tmp/h-lagfx BASE_SHA=c2747a9 BASE=/tmp/h-base BB=/tmp/h-base-build
#   LB=/tmp/h-lagfx-build OUT=/tmp/h-regress-out NICE=10 JOBS=2 TEST_TIMEOUT_MULT=1 FORCE_BASE=0 SKIP_LAGFX_MESON=0 SKIP_BASE=0 ONLY=<regex of step names>
# A step that cannot run reports SKIPPED/NOT RUN with the reason, never PASS. "0 messages" from the validation layer is meaningless unless step vkval says ACTIVE.
set -u
HENGE_GIT=${HENGE_GIT:-/home/claude/muns5965/henge}; LAGFX_GIT=${LAGFX_GIT:-/home/claude/muns5965/libapplegfx-vulkan}
H=${H:-/tmp/h-henge}; L=${L:-/tmp/h-lagfx}; BASE_SHA=${BASE_SHA:-c2747a9}; BASE=${BASE:-/tmp/h-base}; BB=${BB:-/tmp/h-base-build}
LB=${LB:-/tmp/h-lagfx-build}; OUT=${OUT:-/tmp/h-regress-out}; NICE=${NICE:-10}; JOBS=${JOBS:-2}; MULT=${TEST_TIMEOUT_MULT:-1}
FORCE_BASE=${FORCE_BASE:-0}; SKIP_LAGFX_MESON=${SKIP_LAGFX_MESON:-0}; SKIP_BASE=${SKIP_BASE:-0}; ONLY=${ONLY:-.}
TOOLS=$(cd "$(dirname "$0")" && pwd)
N="nice -n $NICE"
case "${1:-run}" in
  export)
    rm -rf "$H" "$L"; mkdir -p "$H" "$L"
    git -C "$HENGE_GIT" archive HEAD | tar -x -C "$H"; git -C "$HENGE_GIT" rev-parse HEAD > "$H/.h-export-sha"
    git -C "$LAGFX_GIT" archive HEAD | tar -x -C "$L"; git -C "$LAGFX_GIT" rev-parse HEAD > "$L/.h-export-sha"
    echo "exported henge $(cat "$H/.h-export-sha") -> $H ; lagfx $(cat "$L/.h-export-sha") -> $L"; exit 0;;
  run) ;;
  *) echo "usage: $0 export|run"; exit 2;;
esac
mkdir -p "$OUT"; : > "$OUT/results.tsv"
export VK_DRIVER_FILES=${VK_DRIVER_FILES:-/opt/lavapipe/lvp_icd.json}
rc=0
rec() { # name status detail
  printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$OUT/results.tsv"; printf '%-34s %-9s %s\n' "$1" "$2" "$3"
  case $2 in FAIL|NEWFAIL) rc=1;; esac; }
want() { echo "$1" | grep -Eq "$ONLY"; }
runstep() { # name cmd...   (log to $OUT/<name>.log; PASS iff exit 0)
  local n=$1; shift; want "$n" || return 0
  local t0=$SECONDS; "$@" > "$OUT/$n.log" 2>&1; local r=$?
  if [ $r = 0 ]; then rec "$n" PASS "$((SECONDS-t0))s: $(grep -hE '[0-9]+ checks, [0-9]+ fail|ALL PASS|^PASS test_|[0-9]+ checks|[0-9]+ PASS|SKIPPED' "$OUT/$n.log" | tr '\n' ';' | cut -c1-160)"
  else rec "$n" FAIL "exit $r, $((SECONDS-t0))s, see $OUT/$n.log: $(grep -hE 'FAIL|error|Error' "$OUT/$n.log" | head -1 | cut -c1-120)"; fi; }
[ -f "$H/.h-export-sha" ] && HS=$(cat "$H/.h-export-sha") || HS=unknown
[ -f "$L/.h-export-sha" ] && LS=$(cat "$L/.h-export-sha") || LS=unknown
echo "henge export $HS ($H); lagfx export $LS ($L); baseline $BASE_SHA"

# (0) validation layer
if want vkval; then
  "$TOOLS/h-regress/vkval-detect.sh" "$OUT/vkval" > "$OUT/vkval.log" 2>&1; r=$?
  case $r in 0) rec vkval ACTIVE "VK_LAYER_KHRONOS_validation really delivers messages (lavapipe)";;
    2) rec vkval ABSENT "validation layer ABSENT: lagfx tests with LAGFX_VK_VALIDATION=1 prove NOTHING";; 3) rec vkval SILENT "layer listed but silent";; *) rec vkval NODEVICE "no usable Vulkan device";; esac
fi
# (1) CI pin: android-g7lagfx.yml LAGFX_SHA must equal the exported lagfx HEAD
if want ci-pin; then
  PIN=$(sed -n 's/^  LAGFX_SHA: //p' "$H/.github/workflows/android-g7lagfx.yml" | head -1)
  if [ "$LS" = unknown ]; then rec ci-pin SKIPPED "no $L/.h-export-sha (run: $0 export)"
  elif [ "$PIN" = "$LS" ]; then rec ci-pin PASS "LAGFX_SHA=$PIN == lagfx export HEAD"
  else rec ci-pin FAIL "LAGFX_SHA=$PIN != lagfx export HEAD $LS"; fi
  other=$(grep -l '^  LAGFX_SHA:' "$H"/.github/workflows/*.yml | grep -v android-g7lagfx.yml | xargs -r grep -H '^  LAGFX_SHA:' | tr '\n' ' '); [ -n "$other" ] && echo "  note: other workflows pin their own SHA: $other"
fi
# (1b) the patch pair applies on the base commits (scratch clones, 3-way am)
if want patch-pair; then
  P1=${PATCH_HENGE:-/tmp/henge-capture-window-v12.patch}; P2=${PATCH_LAGFX:-/tmp/lagfx-exec-key-reserve-v7.patch}
  if [ ! -f "$P1" ] || [ ! -f "$P2" ]; then rec patch-pair SKIPPED "patch file(s) missing: $P1 $P2"
  else
    S=$(mktemp -d /tmp/h-am.XXXX); ok=1; msg=""
    for spec in "henge:$HENGE_GIT:${HENGE_BASE:-18982c9}:$P1:$H" "lagfx:$LAGFX_GIT:${LAGFX_BASE:-e61b466}:$P2:$L"; do
      IFS=: read nm repo base patch exp <<<"$spec"
      git clone -q --no-checkout "$repo" "$S/$nm" 2>/dev/null && git -C "$S/$nm" checkout -q "$base" 2>/dev/null && git -C "$S/$nm" -c user.name=t -c user.email=t@t am --3way "$patch" > "$S/$nm.log" 2>&1 || { ok=0; msg="$msg $nm:am-failed"; continue; }
      t=$(git -C "$S/$nm" rev-parse 'HEAD^{tree}'); live=$(git -C "$repo" rev-parse "$(cat "$exp/.h-export-sha" 2>/dev/null || echo HEAD)^{tree}" 2>/dev/null)
      msg="$msg $nm:applied(HEAD $(git -C "$S/$nm" rev-parse --short HEAD), tree $([ "$t" = "$live" ] && echo ==export-tree || echo DIFFERS-from-export-tree))"
    done
    [ $ok = 1 ] && rec patch-pair PASS "$msg" || rec patch-pair FAIL "$msg"; rm -rf "$S"
  fi
fi
# (2) henge host tests
HB="$OUT/hb"; mkdir -p "$HB"
cd "$H" || { echo "no $H (run: $0 export)"; exit 2; }
runstep make-xhci-keys   $N make B="$HB" test-xhci-keys
runstep make-input-inject $N make B="$HB" test-input-inject
runstep make-dns-tcp     $N make B="$HB" test-dns-tcp
for t in test_jit_chain test_jit_counters; do runstep "jit-host-${t#test_jit_}" env B="$OUT/jit-host" CC=${JITCC:-clang} $N sh tests/test_jit_host.sh "$t"; done
runstep jitstats-emitfail $N tools/jitstats-test.sh "$OUT/jitstats"
runstep android-compile "$TOOLS/h-regress/android-compile.sh" "$H" "$OUT/android"   # javac vs android.jar API34 (2 variants), JNI C stub check, arm64-glibc engine+clone runner link; NOT an APK build
# (3) lagfx meson: current vs baseline by test name
mesontest() { # srcdir builddir outjson
  local s=$1 b=$2 o=$3
  [ -f "$b/build.ninja" ] || $N meson setup "$b" "$s" > "$OUT/meson-setup-$(basename "$b").log" 2>&1 || return 3
  $N ninja -C "$b" -j"$JOBS" > "$OUT/ninja-$(basename "$b").log" 2>&1 || return 4
  (cd "$s" && $N meson test -C "$b" --no-rebuild --num-processes "$JOBS" -t "$MULT" --print-errorlogs > "$OUT/meson-test-$(basename "$b").log" 2>&1); local r=$?
  cp "$b/meson-logs/testlog.json" "$o" 2>/dev/null; return 0; }
if [ "$SKIP_LAGFX_MESON" != 1 ] && want lagfx-meson; then
  t0=$SECONDS; mesontest "$L" "$LB" "$OUT/testlog-current.json"; r=$?
  if [ $r != 0 ] || [ ! -s "$OUT/testlog-current.json" ]; then rec lagfx-meson FAIL "build/setup failed (rc $r), see $OUT/ninja-$(basename "$LB").log"
  else
    BC="$OUT/../h-base-results-$BASE_SHA.json"
    if [ "$SKIP_BASE" != 1 ] && { [ "$FORCE_BASE" = 1 ] || [ ! -s "$BC" ]; }; then
      [ -d "$BASE/src" ] || { mkdir -p "$BASE"; git -C "$LAGFX_GIT" archive "$BASE_SHA" | tar -x -C "$BASE"; }
      mesontest "$BASE" "$BB" "$BC" || echo "baseline build failed"
    fi
    if [ -s "$BC" ]; then
      python3 -I "$TOOLS/h-regress/compare.py" "$OUT/testlog-current.json" "$BC" > "$OUT/lagfx-compare.md"; cr=$?
      s=$(sed -n 's/^| current | \([0-9]*\) | \(.*\) |$/\1 tests \2/p' "$OUT/lagfx-compare.md")
      if [ $cr != 0 ]; then # a new failure is re-run ALONE (1 process, 3x timeout): passing alone = load-dependent flake, still reported
        flaky=0; nf=0; while IFS= read -r tn; do nf=$((nf+1)); (cd "$L" && $N meson test -C "$LB" --no-rebuild --num-processes 1 -t 3 "${tn#libapplegfx-vulkan:}" > "$OUT/rerun-$nf.log" 2>&1) && flaky=$((flaky+1)); done < <(sed -n '/^### NEW FAILURES/,/^$/p' "$OUT/lagfx-compare.md" | sed -n 's/^- `\(.*\)`: .*/\1/p')
        [ "$nf" -gt 0 ] && [ "$flaky" = "$nf" ] && { cr=0; s="$s [$nf new failure(s) PASS when re-run alone = load-dependent, see compare.md]"; }; fi
      [ $cr = 0 ] && rec lagfx-meson PASS "$s; vs $BASE_SHA: no new failures ($((SECONDS-t0))s)" || rec lagfx-meson NEWFAIL "$s; NEW FAILURES vs $BASE_SHA, see $OUT/lagfx-compare.md"
    else rec lagfx-meson PARTIAL "current ran, NO baseline results ($BASE_SHA not run)"; fi
  fi
fi
# lock test needs the built static library from step (3)
runstep lagfx-lock       env LAGFX_SRC="$L" LAGFX_BUILD="$LB" $N tools/lagfx-lock-test.sh "$OUT/lock"
if want lagfx-lock; then # the lock test prints SKIPPED with exit 0 when the library is missing: do not report that as PASS
  grep -q "SKIPPED" "$OUT/lagfx-lock.log" 2>/dev/null && sed -i '/^lagfx-lock\t/s/\tPASS\t/\tPARTIAL\t/' "$OUT/results.tsv" && echo "  (lagfx-lock contains SKIPPED parts -> PARTIAL; see log)"; fi
{ echo "# h-regress summary (henge $HS, lagfx $LS, baseline $BASE_SHA)"; echo; echo "| step | status | detail |"; echo "|---|---|---|"
  awk -F'\t' '{printf "| %s | %s | %s |\n",$1,$2,$3}' "$OUT/results.tsv"; [ -f "$OUT/lagfx-compare.md" ] && { echo; echo "## lagfx meson by test name"; cat "$OUT/lagfx-compare.md"; }; } > "$OUT/summary.md"
echo "summary: $OUT/summary.md   rc=$rc"; exit $rc
