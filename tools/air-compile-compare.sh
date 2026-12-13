#!/bin/bash
# Compiles the MIT-headed stage-3 reference shaders (ios/RefTest/App/Shaders/s3_*.metal.txt) with the Apple Metal toolchain of THIS macOS machine and records everything needed to compare the
# result with another translator: tool versions, per-shader status (a failed compile is a RESULT, never a job failure), the AIR (.air), a text form of it (.ll), a metallib and sha256 of each.
# Used by .github/workflows/air-compile-compare.yml (job 1); docs/research/air-compile-compare-ci.md.
#
# Usage: tools/air-compile-compare.sh <shader-dir> <fixture-manifest.json> <out-dir>
#   <shader-dir>  ios/RefTest/App/Shaders
#   <manifest>    the Apple fixture's stage3/manifest.json: its "compiles" array carries source_sha256 of each source the Apple run compiled; a source whose sha256 differs is NOT compiled
#   <out-dir>     receives <variant>.<macos|ios>.metallib / .air / .ll, status.tsv, tool-versions.txt, air-fastmath.txt, artifacts.sha256 and the logs
# Options mirrored from the Apple harness (App/Stage3/S3Harness.swift library()): fastMathEnabled=false -> -fno-fast-math, languageVersion 3.0 -> -std=metal3.0, preprocessor macro S3F_PRIMID=1 for the
# second s3_fbf compile (variant s3_fbf_primid). The iphoneos variant adds -mios-version-min (IOS_MIN, default 17.0). Never exits non-zero because of a shader.
# The five stock shaders of the same directory carry another licence header and are neither compiled nor copied (only s3_* files are read).
set -u
SRC=${1:?shader dir}; MAN=${2:?fixture manifest}; OUT=${3:?output dir}
IOS_MIN=${IOS_MIN:-17.0}
mkdir -p "$OUT/src" "$OUT/air" "$OUT/ll" "$OUT/logs" || exit 0
TV="$OUT/tool-versions.txt"; ST="$OUT/status.tsv"; FM="$OUT/air-fastmath.txt"
: > "$TV"; : > "$FM"
printf 'variant\tsdk\tsource_sha256\texpected_sha256\tsha_ok\tdefines\tcompile_rc\tll_rc\tlink_rc\tair_sha256\tll_sha256\tmetallib_sha256\tnote\n' > "$ST"

rec() { { echo "\$ $*"; "$@" 2>&1; echo "[exit $?]"; echo; } >> "$TV"; }
sha() { shasum -a 256 "$1" 2>/dev/null | cut -d' ' -f1; }
firsterr() { grep -m1 -E 'error|fatal|Error' "$1" 2>/dev/null | cut -c1-300 | tr '\t|' '  '; }

{ echo "== run: $(date -u +%Y-%m-%dT%H:%M:%SZ)  host: $(uname -a)"; echo; } >> "$TV"
rec sw_vers
rec xcode-select -p
rec xcodebuild -version
rec xcrun --sdk macosx --show-sdk-version
rec xcrun --sdk macosx --show-sdk-path
rec xcrun --sdk macosx --find metal
rec xcrun --sdk macosx metal --version
rec xcrun --sdk macosx --find metallib
rec xcrun --sdk macosx metallib --version
if ! xcrun --sdk macosx metal --version >/dev/null 2>&1; then
  { echo "== the Metal compiler did not answer; trying the Metal toolchain component download once (needs network)"; } >> "$TV"
  rec xcodebuild -downloadComponent MetalToolchain
  rec xcrun --sdk macosx metal --version
fi
HAVE_IOS=0
if xcrun --sdk iphoneos --show-sdk-version >/dev/null 2>&1; then HAVE_IOS=1; fi
{ echo "== iphoneos SDK installed: $HAVE_IOS"; } >> "$TV"
if [ "$HAVE_IOS" = 1 ]; then
  rec xcrun --sdk iphoneos --show-sdk-version
  rec xcrun --sdk iphoneos --show-sdk-path
  rec xcrun --sdk iphoneos --find metal
  rec xcrun --sdk iphoneos metal --version
fi
for t in metal metallib; do p=$(xcrun --sdk macosx --find $t 2>/dev/null); [ -n "$p" ] && { echo "sha256 of $t binary: $(sha "$p")  $p" >> "$TV"; }; done
rec xcrun --sdk macosx --find llvm-dis
rec xcrun --sdk macosx --find metal-objdump

# the MIT-headed sources only: s3_<name>.metal.txt; each is copied to <name>.metal after the licence header and the sha256 check
VARIANTS="s3_fill:s3_fill: s3_cover:s3_cover: s3_blend:s3_blend: s3_sample:s3_sample: s3_fbf:s3_fbf: s3_fbf_primid:s3_fbf:-DS3F_PRIMID=1"
for f in "$SRC"/*.metal.txt; do b=$(basename "$f" .metal.txt); case "$b" in s3_*) ;; *) echo "not compiled, not copied (other licence header): $b.metal.txt" | tee -a "$TV" ;; esac; done

declare -a SDKS=("macos:macosx:")
[ "$HAVE_IOS" = 1 ] && SDKS+=("ios:iphoneos:-mios-version-min=$IOS_MIN")

for ent in $VARIANTS; do
  v=${ent%%:*}; rest=${ent#*:}; base=${rest%%:*}; defs=${rest#*:}
  f="$SRC/$base.metal.txt"
  if [ ! -f "$f" ]; then printf '%s\t-\t-\t-\tmissing\t%s\t-\t-\t-\t-\t-\t-\tsource not found\n' "$v" "$defs" >> "$ST"; continue; fi
  ssha=$(sha "$f"); exp=$(grep -o "\"name\":\"$base\",\"source_sha256\":\"[0-9a-f]*\"" "$MAN" | head -1 | sed 's/.*"source_sha256":"\([0-9a-f]*\)"/\1/')
  lic=$(head -1 "$f" | grep -c 'SPDX-License-Identifier: MIT')
  if [ "$lic" != 1 ]; then printf '%s\t-\t%s\t%s\tlicence\t%s\t-\t-\t-\t-\t-\t-\tfirst line is not the MIT SPDX header: not compiled\n' "$v" "$ssha" "$exp" "$defs" >> "$ST"; continue; fi
  if [ -z "$exp" ] || [ "$ssha" != "$exp" ]; then printf '%s\t-\t%s\t%s\tMISMATCH\t%s\t-\t-\t-\t-\t-\t-\tsource sha256 differs from the Apple fixture manifest: not compiled (a comparison would be invalid)\n' "$v" "$ssha" "${exp:--}" "$defs" >> "$ST"; echo "SOURCE SHA MISMATCH $base: $ssha vs manifest ${exp:--}"; continue; fi
  cp "$f" "$OUT/src/$base.metal"
  for sd in "${SDKS[@]}"; do
    tag=${sd%%:*}; r2=${sd#*:}; sdk=${r2%%:*}; minflag=${r2#*:}
    # shellcheck disable=SC2086
    FL="-std=metal3.0 -fno-fast-math $minflag $defs"
    air="$OUT/air/$v.$tag.air"; ll="$OUT/ll/$v.$tag.ll"; lib="$OUT/$v.$tag.metallib"; lg="$OUT/logs/$v.$tag"
    echo "== $v [$tag] xcrun -sdk $sdk metal -c $FL"
    xcrun -sdk "$sdk" metal -c $FL -o "$air" "$OUT/src/$base.metal" > "$lg.compile.log" 2>&1; crc=$?
    cat "$lg.compile.log"
    lrc="-"; lsha="-"; link="-"; asha="-"; msha="-"; note=""
    if [ "$crc" = 0 ] && [ -f "$air" ]; then
      asha=$(sha "$air")
      xcrun -sdk "$sdk" metal -S -emit-llvm $FL -o "$ll" "$OUT/src/$base.metal" > "$lg.ll.log" 2>&1; lrc=$?
      if [ "$lrc" != 0 ] || [ ! -s "$ll" ]; then   # fall back to disassembling the object when a disassembler of the toolchain answers
        D=$(xcrun --sdk "$sdk" --find llvm-dis 2>/dev/null); [ -z "$D" ] && D=$(command -v llvm-dis 2>/dev/null)
        if [ -n "$D" ]; then "$D" -o "$ll" "$air" >> "$lg.ll.log" 2>&1; lrc="dis:$?"; fi
      fi
      [ -s "$ll" ] && lsha=$(sha "$ll")
      xcrun -sdk "$sdk" metallib "$air" -o "$lib" > "$lg.link.log" 2>&1; link=$?
      cat "$lg.link.log"
      [ -f "$lib" ] && msha=$(sha "$lib")
    else
      note=$(firsterr "$lg.compile.log"); [ -z "$note" ] && note="compile failed rc=$crc (no error line)"
      echo "RESULT $v [$tag]: COMPILE FAILED rc=$crc: $note"
    fi
    printf '%s\t%s\t%s\t%s\tok\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$v" "$tag" "$ssha" "$exp" "${defs:--}" "$crc" "$lrc" "$link" "$asha" "$lsha" "$msha" "$note" >> "$ST"
    # fast-math check of the text AIR: flags on floating-point instructions, fast_* intrinsics, the module's own compile-option metadata
    if [ -s "$ll" ]; then
      n_flag=$(grep -E '(fadd|fsub|fmul|fdiv|frem|fneg|fcmp|fpext|fptrunc|call) ' "$ll" | grep -cE ' (fast|nnan|ninf|nsz|arcp|afn|reassoc) ')
      n_contract=$(grep -E '(fadd|fsub|fmul|fdiv|call) ' "$ll" | grep -cE ' contract ')
      n_fastfn=$(grep -c '@air\.fast_' "$ll")
      n_fmuladd=$(grep -c 'llvm\.fmuladd' "$ll")
      meta=$(grep -E 'air\.compile\.fast_math|fast_math' "$ll" | tr '\n' ' ' | cut -c1-300)
      verdict=no; [ "$n_flag" != 0 ] || [ "$n_fastfn" != 0 ] && verdict=YES
      case "$meta" in *fast_math_enable*) verdict=YES ;; esac
      printf '%s.%s\tfast-math flags on fp instructions: %s\tfast_* intrinsics: %s\tcontract flags: %s\tfmuladd: %s\tmodule metadata: %s\tFAST-MATH-IN-AIR: %s\n' "$v" "$tag" "$n_flag" "$n_fastfn" "$n_contract" "$n_fmuladd" "${meta:-none}" "$verdict" >> "$FM"
    else
      printf '%s.%s\tno text AIR available\tFAST-MATH-IN-AIR: unknown\n' "$v" "$tag" >> "$FM"
    fi
  done
done

# PROBE (clearly not the Apple source): when s3_fbf did not compile for an SDK, compile a copy without the fragment functions that read a [[color(n)]] input, so the remaining functions (integer
# [[color(n)]] OUTPUTS, flat integer stage-in, vertex_id / instance_id) still produce a metallib for the translator comparison. The reason of the failure stays in status.tsv under s3_fbf.
for sd in "${SDKS[@]}"; do
  tag=${sd%%:*}; r2=${sd#*:}; sdk=${r2%%:*}; minflag=${r2#*:}
  if [ -f "$SRC/s3_fbf.metal.txt" ] && [ ! -f "$OUT/s3_fbf.$tag.metallib" ] && [ -f "$OUT/src/s3_fbf.metal" ]; then
    grep -v -E '^fragment .*\[\[color\(' "$OUT/src/s3_fbf.metal" > "$OUT/src/probe_s3_fbf.metal"
    FL="-std=metal3.0 -fno-fast-math $minflag"
    echo "== probe_s3_fbf [$tag] (NOT the Apple source: fragment functions with [[color(n)]] inputs removed)"
    xcrun -sdk "$sdk" metal -c $FL -o "$OUT/air/probe_s3_fbf.$tag.air" "$OUT/src/probe_s3_fbf.metal" > "$OUT/logs/probe_s3_fbf.$tag.compile.log" 2>&1; crc=$?
    cat "$OUT/logs/probe_s3_fbf.$tag.compile.log"; link="-"; asha="-"; msha="-"; note="PROBE: s3_fbf without the [[color(n)]] input functions"
    if [ "$crc" = 0 ]; then asha=$(sha "$OUT/air/probe_s3_fbf.$tag.air"); xcrun -sdk "$sdk" metallib "$OUT/air/probe_s3_fbf.$tag.air" -o "$OUT/probe_s3_fbf.$tag.metallib" > "$OUT/logs/probe_s3_fbf.$tag.link.log" 2>&1; link=$?; [ -f "$OUT/probe_s3_fbf.$tag.metallib" ] && msha=$(sha "$OUT/probe_s3_fbf.$tag.metallib")
    else note="PROBE also failed: $(firsterr "$OUT/logs/probe_s3_fbf.$tag.compile.log")"; fi
    printf 'probe_s3_fbf\t%s\t%s\t%s\tprobe\t-\t%s\t-\t%s\t%s\t-\t%s\t%s\n' "$tag" "$(sha "$OUT/src/probe_s3_fbf.metal")" "-" "$crc" "$link" "$asha" "$msha" "$note" >> "$ST"
  fi
done

( cd "$OUT" && for f in *.metallib air/*.air ll/*.ll; do [ -f "$f" ] && echo "$(sha "$f")  $f"; done ) > "$OUT/artifacts.sha256" 2>/dev/null
echo; echo "==== tool-versions.txt ===="; cat "$TV"
echo "==== status.tsv ===="; cat "$ST"
echo "==== air-fastmath.txt ===="; cat "$FM"
echo "==== artifacts.sha256 ===="; cat "$OUT/artifacts.sha256"
echo "==== files in the output directory ===="; ls -l "$OUT"
exit 0
