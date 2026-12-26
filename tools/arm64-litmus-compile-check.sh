#!/bin/bash
# Early compile check of the ARM64 litmus probe (tools/arm64-litmus/arm64_litmus.c) against the store code extracted from devices/pvg_lagfx.c. Compile only, on the build host: nothing is linked or run.
# Why: a changed signature in the glue (ws_note_write, runs 51074508729 and 51076075790) was found only after both Turnip builds. tools/arm64-litmus-test.sh covers more but SKIPS without Vulkan headers; this script FAILS instead.
# It also proves that it can see the defect: a copy of the probe whose stub has one argument less must NOT compile.
# Usage: LAGFX_SRC=<libapplegfx-vulkan checkout> tools/arm64-litmus-compile-check.sh <scratch dir>      (CC, CPATH as usual)
cd "$(dirname "$0")/.." || exit 1
S=${1:?scratch dir}; mkdir -p "$S" || exit 1; CC=${CC:-clang}; L=${LAGFX_SRC:?libapplegfx-vulkan checkout}; SRC=tools/arm64-litmus/arm64_litmus.c
[ -f "$L/src/memory/task.c" ] || { echo "FAIL no src/memory/task.c in LAGFX_SRC=$L"; exit 1; }
echo '#include <vulkan/vulkan.h>' | $CC -x c -fsyntax-only - 2> /dev/null || { echo "FAIL vulkan/vulkan.h not found (this check does not skip)"; exit 1; }
tools/arm64-litmus/extract-glue.sh "$S/glue_extract.inc" || exit 1
cc1() { $CC -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function -DLITMUS_REAL_GLUE -DLITMUS_REAL_TASK -I"$S" -Icore -I"$L/src" -I"$L/include" -c "$1" -o "$S/probe.o" 2> "$2"; }
cc1 $SRC "$S/ok.log" || { echo "FAIL the probe does not compile with the glue of devices/pvg_lagfx.c:"; head -20 "$S/ok.log"; exit 1; }
sed 's/^\(static void ws_note_write(.*\), const void \*src) {\(.*\) (void)src; }/\1) {\2 }/' $SRC > "$S/mutant.c"
cmp -s $SRC "$S/mutant.c" && { echo "FAIL negative control: the stub line has another shape, update the sed in this script"; exit 1; }
cc1 "$S/mutant.c" "$S/mutant.log" && { echo "FAIL negative control: a stub with a missing argument compiled"; exit 1; }
grep -q "too many arguments" "$S/mutant.log" || { echo "FAIL negative control failed for another reason:"; head -10 "$S/mutant.log"; exit 1; }
echo "OK  litmus probe compiles with the extracted glue; a stub with one argument less is rejected"
